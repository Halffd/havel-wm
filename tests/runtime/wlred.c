// Minimal native-Wayland red probe: maps a solid-red xdg-shell toplevel
// through wl_shm and stays alive until killed.
//
// The alt-tab thumbnail check needs a window whose captured pixels are
// unmistakable (all red). Shelling out to a terminal emulator for that
// made the check depend on fontconfig/EGL startup, which lost the race
// under load and skipped the check entirely (observed repeatedly on
// this box). No config, no fonts, no GL: maps in milliseconds.
//
// Colour argument: "red" (default) or "magenta". The present-windows
// overview probe uses magenta: the compositor's performance metrics
// overlay draws a red FPS graph in the top-left corner, which would
// otherwise be mistaken for the probe window.
//
// Second argument: "follow". The client then follows the compositor's
// size requests (a well-behaved xdg-shell client commits a buffer of
// the size the compositor asks for). The present-windows overview
// shrinks the windows into their grid cells, so a client that ignored
// the request would keep its old size and overflow the cell. Without
// "follow" the probe keeps its own size: the switcher thumbnail check
// needs a small window that does not cover the desktop.
//
// Named arguments: "--app-id=<id>" and "--title=<title>" set the identity
// the compositor sees. The window-rules probe needs a window of its own
// app id and title (the rules match on them).
//
// Build (see the harness): wayland-scanner generates the xdg-shell
// protocol from wayland-protocols, then
//   cc -o wlred wlred.c xdg-shell-protocol.c -lwayland-client
#define _GNU_SOURCE
#include <wayland-client.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "xdg-shell-client-protocol.h"

static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm_base;
static struct wl_surface *surface;
static struct wl_display *display;
// The size the compositor asked for in the last xdg_toplevel.configure.
static int32_t want_w = 0, want_h = 0;
// The size of the buffer the client committed.
static int have_w = 0, have_h = 0;
static struct wl_buffer *have_buf = NULL;
static uint32_t color = 0x00FF0000u;  // XRGB8888 red
// Follow the compositor's size requests.
static int follow_size = 0;

static void wm_base_ping(void *d, struct xdg_wm_base *b, uint32_t serial) {
    (void)d;
    xdg_wm_base_pong(b, serial);
}
static const struct xdg_wm_base_listener wm_base_listener = { .ping = wm_base_ping };

static void reg_global(void *d, struct wl_registry *r, uint32_t name,
                       const char *iface, uint32_t ver) {
    (void)d; (void)ver;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
        wm_base = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
        xdg_wm_base_add_listener(wm_base, &wm_base_listener, NULL);
    }
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name) {
    (void)d; (void)r; (void)name;
}
static const struct wl_registry_listener reg_listener = {
    .global = reg_global, .global_remove = reg_remove,
};

// Set by the configure handler: the surface must be committed once
// (bufferless) and only after the compositor's configure may a buffer
// be attached and committed.
static int configured = 0;

static void xs_configure(void *d, struct xdg_surface *s, uint32_t serial) {
    (void)d;
    xdg_surface_ack_configure(s, serial);
    configured = 1;
}
static const struct xdg_surface_listener xs_listener = { .configure = xs_configure };

// The compositor's size request: the client commits a buffer of that
// size (width/height 0 means "keep your own size").
static void tl_configure(void *d, struct xdg_toplevel *t, int32_t width,
                         int32_t height, struct wl_array *states) {
    (void)d; (void)t; (void)states;
    want_w = width;
    want_h = height;
}
static const struct xdg_toplevel_listener tl_listener = { .configure = tl_configure };

// A solid buffer of the given size.
static struct wl_buffer *make_buffer(int w, int h) {
    if (w <= 0 || h <= 0) return NULL;
    int fd = memfd_create("wlred", MFD_CLOEXEC);
    if (fd < 0) { perror("wlred: memfd_create"); return NULL; }
    size_t stride = (size_t)w * 4, size = stride * (size_t)h;
    if (ftruncate(fd, (off_t)size) != 0) { perror("wlred: ftruncate"); close(fd); return NULL; }
    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) { perror("wlred: mmap"); close(fd); return NULL; }
    uint32_t *px = data;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) px[i] = color;

    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, w, h,
                                                      (int32_t)stride,
                                                      WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    munmap(data, size);
    close(fd);
    return buf;
}

// Commit a buffer of the given size (the compositor asked for it).
static int commit_size(int w, int h) {
    struct wl_buffer *buf = make_buffer(w, h);
    if (!buf) return -1;
    wl_surface_attach(surface, buf, 0, 0);
    wl_surface_damage_buffer(surface, 0, 0, w, h);
    wl_surface_commit(surface);
    wl_display_flush(display);
    if (have_buf) wl_buffer_destroy(have_buf);
    have_buf = buf;
    have_w = w;
    have_h = h;
    return 0;
}

int main(int argc, char **argv) {
    const int W = 320, H = 200;
    const char *app_id = "wlred";
    const char *title = "wlred-thumb-test";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "magenta") == 0) {
            color = 0x00FF00FFu;
        } else if (strcmp(argv[i], "follow") == 0) {
            follow_size = 1;
        } else if (strncmp(argv[i], "--app-id=", 9) == 0) {
            app_id = argv[i] + 9;
        } else if (strncmp(argv[i], "--title=", 8) == 0) {
            title = argv[i] + 8;
        }
    }
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) { fprintf(stderr, "wlred: no wayland display\n"); return 1; }
    display = dpy;

    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_listener, NULL);
    wl_display_roundtrip(dpy);
    if (!compositor || !shm || !wm_base) {
        fprintf(stderr, "wlred: missing globals (compositor=%p shm=%p wm_base=%p)\n",
                (void *)compositor, (void *)shm, (void *)wm_base);
        return 1;
    }

    surface = wl_compositor_create_surface(compositor);
    struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm_base, surface);
    xdg_surface_add_listener(xs, &xs_listener, NULL);
    struct xdg_toplevel *tl = xdg_surface_get_toplevel(xs);
    xdg_toplevel_add_listener(tl, &tl_listener, NULL);
    xdg_toplevel_set_title(tl, title);
    xdg_toplevel_set_app_id(tl, app_id);

    // Correct xdg-shell handshake: the FIRST commit must carry no
    // buffer (it triggers the compositor's configure), then ack it and
    // attach. Attaching before the configure is a protocol violation -
    // wlroots kills the client with "xdg_surface has never been
    // configured" (error 3, observed: the probe window appeared and
    // vanished 2ms later).
    wl_surface_commit(surface);
    while (!configured && wl_display_dispatch(dpy) >= 0) { }
    if (!configured) { fprintf(stderr, "wlred: no configure\n"); return 1; }

    // The compositor asked for a size: follow it when the client is in
    // follow mode. A width/height of 0 means the client picks (keep the
    // probe's own size).
    if (follow_size && want_w > 0 && want_h > 0) {
        if (commit_size(want_w, want_h) != 0) return 1;
    } else {
        if (commit_size(W, H) != 0) return 1;
    }

    // Block in the event loop until the compositor goes away or the
    // harness kills us. No post-dispatch exit: an idle client that
    // returns releases its surface and the harness loses the probe
    // window mid-capture. A resize request is answered right away: the
    // overview shrinks the window into its grid cell and the client has
    // to follow, or the window overflows the cell.
    while (wl_display_dispatch(dpy) >= 0) {
        if (follow_size && want_w > 0 && want_h > 0 &&
            (want_w != have_w || want_h != have_h)) {
            if (commit_size(want_w, want_h) != 0) break;
        }
    }
    return 0;
}
