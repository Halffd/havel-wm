// Minimal zwlr_data_control_manager_v1 client for verifying clipboard
// plumbing in the runtime harness.
//
// Usage: wlclip set <text> [runtime-ms]   # offer a selection, hold, exit
//        wlclip recv [runtime-ms]         # read the selection, print it
//
// This is the same protocol clipboard managers (copyq, cliphist,
// wl-paste holders) speak. It exists because that path was dead in the
// compositor: the seat's request_set_selection had no listener, so a
// data-control set_selection was dropped and the clipboard looked empty
// to every client.
//
// Build: wayland-scanner private-code/client-header over
// wlr-data-control-unstable-v1.xml, then
//   cc -o wlclip wlclip.c wlr-data-control-unstable-v1-protocol.c \
//      $(pkg-config --cflags --libs wayland-client)
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>

#include <wayland-client.h>
#include "wlr-data-control-unstable-v1-client-protocol.h"

static struct zwlr_data_control_manager_v1* manager = NULL;
static struct wl_seat* seat = NULL;

static uint32_t offered_format = 0;
static char* received = NULL;
static size_t received_len = 0, received_cap = 0;

static void drain_fd(int fd, int budget_ms) {
    char buf[4096];
    // The source's send writes asynchronously: closing the write end too
    // early (or a single blocking read before any writer attached) looks
    // like "no data" and masks a working compositor (copyq reads the same
    // selection fine). Poll non-blocking with a deadline instead.
    fcntl(fd, F_SETFL, O_NONBLOCK);
    int waited = 0;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n > 0) {
            size_t need = received_len + (size_t)n + 1;
            if (need > received_cap) {
                received_cap = need * 2;
                received = realloc(received, received_cap);
            }
            memcpy(received + received_len, buf, (size_t)n);
            received_len += (size_t)n;
            received[received_len] = 0;
            waited = 0;   # data flowing: keep reading to EOF
            continue;
        }
        if (n == 0 && waited > 0) {
            // EOF after data: writer finished cleanly.
            if (received_len) break;
        }
        if (waited >= budget_ms) break;
        usleep(20000);
        waited += 20;
    }
    close(fd);
}

// ---------------------------------------------------------------------------
// Receive side: device -> offer -> receive through a pipe
// ---------------------------------------------------------------------------
static void recv_offer(void* d, struct zwlr_data_control_offer_v1* offer,
                       const char* mime) {
    (void)d; (void)offer;
    if (!strncmp(mime, "text/plain", 10)) offered_format = 1;
}

static const struct zwlr_data_control_offer_v1_listener recv_offer_listener = {
    .offer = recv_offer,
};

static void recv_data_offer(void* d, struct zwlr_data_control_device_v1* dev,
                            struct zwlr_data_control_offer_v1* offer) {
    (void)d; (void)dev;
    zwlr_data_control_offer_v1_add_listener(
        offer, &recv_offer_listener, NULL);
}

// The compositor advertised a selection: pull it through a pipe. This is
// the point of the probe - a set_selection the compositor dropped never
// reaches this handler at all.
static void recv_selection(void* d, struct zwlr_data_control_device_v1* dev,
                           struct zwlr_data_control_offer_v1* offer) {
    (void)d; (void)dev;
    fprintf(stderr, "wlclip: selection advertised\n");
    if (!offer) return;
    int pfd[2];
    if (pipe(pfd) != 0) return;
    zwlr_data_control_offer_v1_receive(offer, "text/plain", pfd[1]);
    close(pfd[1]);
    drain_fd(pfd[0], 1500);
}

static void recv_finished(void* d, struct zwlr_data_control_device_v1* dev) {
    (void)d; (void)dev;
}

static void recv_primary(void* d, struct zwlr_data_control_device_v1* dev,
                         struct zwlr_data_control_offer_v1* offer) {
    (void)d; (void)dev; (void)offer;
}

static const struct zwlr_data_control_device_v1_listener recv_device_listener = {
    .data_offer = recv_data_offer,
    .selection = recv_selection,
    .finished = recv_finished,
    .primary_selection = recv_primary,
};

// ---------------------------------------------------------------------------
// Offer side: create a source, hand it to the device
// ---------------------------------------------------------------------------
static void src_send(void* d, struct zwlr_data_control_source_v1* src,
                     const char* mime, int fd) {
    (void)src; (void)mime;
    const char* text = (const char*)d;
    (void)!write(fd, text, strlen(text));
    close(fd);
}

static void src_cancelled(void* d, struct zwlr_data_control_source_v1* src) {
    (void)d;
    // Another client took the selection: drop ours.
    zwlr_data_control_source_v1_destroy(src);
}

static const struct zwlr_data_control_source_v1_listener source_listener = {
    .send = src_send, .cancelled = src_cancelled,
};

static void offer_selection(void* d, struct zwlr_data_control_device_v1* dev,
                            struct zwlr_data_control_offer_v1* offer) {
    (void)d; (void)dev; (void)offer;
    // Only relevant when this client is also reading; informative only.
}

static void offer_finished(void* d, struct zwlr_data_control_device_v1* dev) {
    (void)d; (void)dev;
}

static void offer_primary(void* d, struct zwlr_data_control_device_v1* dev,
                          struct zwlr_data_control_offer_v1* offer) {
    (void)d; (void)dev; (void)offer;
}

static const struct zwlr_data_control_device_v1_listener device_listener = {
    .data_offer = recv_data_offer,
    .selection = offer_selection,
    .finished = offer_finished,
    .primary_selection = offer_primary,
};

// ---------------------------------------------------------------------------
// Modes
// ---------------------------------------------------------------------------
static struct wl_display* g_dpy = NULL;

static void pump(int runtime_ms) {
    for (int waited = 0; waited < runtime_ms; waited += 50) {
        wl_display_flush(g_dpy);
        struct pollfd pfd = {.fd = wl_display_get_fd(g_dpy), .events = POLLIN};
        poll(&pfd, 1, 20);
        if (pfd.revents & POLLIN) wl_display_dispatch(g_dpy);
    }
}

static int do_set(const char* text, int runtime_ms) {
    struct zwlr_data_control_device_v1* dev =
        zwlr_data_control_manager_v1_get_data_device(manager, seat);
    zwlr_data_control_device_v1_add_listener(
        dev, &device_listener, NULL);

    struct zwlr_data_control_source_v1* src =
        zwlr_data_control_manager_v1_create_data_source(manager);
    zwlr_data_control_source_v1_offer(src, "text/plain");
    zwlr_data_control_source_v1_offer(src, "text/plain;charset=utf-8");
    zwlr_data_control_source_v1_offer(src, "UTF8_STRING");
    zwlr_data_control_source_v1_add_listener(src, &source_listener, (void*)text);

    zwlr_data_control_device_v1_set_selection(dev, src);
    pump(runtime_ms);
    zwlr_data_control_device_v1_destroy(dev);
    // The offer echoed back proves the compositor accepted the source.
    return offered_format ? 0 : 1;
}

static int do_recv(int runtime_ms) {
    struct zwlr_data_control_device_v1* dev =
        zwlr_data_control_manager_v1_get_data_device(manager, seat);
    zwlr_data_control_device_v1_add_listener(
        dev, &recv_device_listener, NULL);
    for (int waited = 0; waited < runtime_ms && !offered_format; waited += 50) {
        wl_display_flush(g_dpy);
        struct pollfd pfd = {.fd = wl_display_get_fd(g_dpy), .events = POLLIN};
        poll(&pfd, 1, 20);
        if (pfd.revents & POLLIN) wl_display_dispatch(g_dpy);
    }
    if (offered_format) {
        // MIME list is in: one more pass lets the selection event (and
        // its receive round trip) land without waiting out the timeout.
        pump(500);
    }
    if (received_len) printf("%s", received);
    else printf("(empty)");
    printf("\n");
    return received_len ? 0 : 1;
}

// ---------------------------------------------------------------------------
static void reg_global(void* data, struct wl_registry* r, uint32_t name,
                       const char* iface, uint32_t ver) {
    (void)data; (void)ver;
    if (!strcmp(iface, wl_seat_interface.name)) {
        seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
    } else if (!strcmp(iface, zwlr_data_control_manager_v1_interface.name)) {
        manager = wl_registry_bind(
            r, name, &zwlr_data_control_manager_v1_interface, 1);
    }
}

static void reg_global_remove(void* d, struct wl_registry* r, uint32_t n) {
    (void)d; (void)r; (void)n;
}

static const struct wl_registry_listener reg_listener = {
    .global = reg_global, .global_remove = reg_global_remove,
};

int main(int argc, char* argv[]) {
    if (argc < 2) {
        fprintf(stderr,
                "usage: wlclip set <text> [runtime-ms] | recv [runtime-ms]\n");
        return 2;
    }
    struct wl_display* dpy = wl_display_connect(getenv("WAYLAND_DISPLAY"));
    if (!dpy) { fprintf(stderr, "wlclip: no display\n"); return 1; }
    g_dpy = dpy;
    struct wl_registry* reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_listener, NULL);
    wl_display_roundtrip(dpy);
    wl_display_roundtrip(dpy);
    if (!manager || !seat) {
        fprintf(stderr, "wlclip: no data_control manager or seat\n");
        return 1;
    }
    if (!strcmp(argv[1], "set") && argc >= 3) {
        return do_set(argv[2], argc > 3 ? atoi(argv[3]) : 1000);
    }
    if (!strcmp(argv[1], "recv")) {
        return do_recv(argc > 2 ? atoi(argv[2]) : 1000);
    }
    fprintf(stderr, "wlclip: bad arguments\n");
    return 2;
}