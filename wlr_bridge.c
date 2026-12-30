// Enable unstable wlroots features (layer-shell, etc.)
// Note: WLR_USE_UNSTABLE is defined in CMakeLists.txt

#include <wm/wlr_bridge.h>
#include <Logger.h>
#include <wm/render_c.h>
#include <core/LoadingScreen.h>

#include <stdbool.h>
#include <stdint.h>
#include <drm_fourcc.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>

// Helper: Get monotonic time in milliseconds
static uint64_t get_monotonic_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}
#include <sys/vt.h>
#include <sys/ioctl.h>
#include <fcntl.h>

#include <linux/input-event-codes.h>

#include <wayland-server-core.h>

#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_damage_ring.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_input_method_v2.h>
#include <wlr/types/wlr_text_input_v3.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_tablet_v2.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_export_dmabuf_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <pixman.h>
#include <wlr/types/wlr_color_management_v1.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/util/log.h>
#include <wlr/xwayland.h>

#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>

// Gamma control v1 protocol
#include <wlr/types/wlr_gamma_control_v1.h>

// Session/VT switching
#include <wlr/backend/session.h>

#include <wm/scene/SceneGraph.hpp>

#define HAVEL_WORKSPACE_COUNT 10

// Environment overrides for the spawned Xwayland process on NVIDIA drivers.
// wlroots starts Xwayland from an idle source, so overrides are set before
// wlr_xwayland_create() and restored from an idle source added right after it.
struct havel_xwayland_env {
    char *old_no_glamor;
    char *old_egl_vendor;
};

static void restore_xwayland_env(void *data) {
    struct havel_xwayland_env *env = data;
    if (env->old_no_glamor) {
        setenv("XWAYLAND_NO_GLAMOR", env->old_no_glamor, 1);
        free(env->old_no_glamor);
    } else {
        unsetenv("XWAYLAND_NO_GLAMOR");
    }
    if (env->old_egl_vendor) {
        setenv("__EGL_VENDOR_LIBRARY_FILENAMES", env->old_egl_vendor, 1);
        free(env->old_egl_vendor);
    } else {
        unsetenv("__EGL_VENDOR_LIBRARY_FILENAMES");
    }
    free(env);
}

// ============================================================================
// C++ → C Callback Storage
// ============================================================================

// Global running server pointer (for quit functionality)
struct havel_wlr_server *g_running_server = NULL;

// C → C++ Callback Storage (extern for C++ access)
cpp_view_set_position_fn g_view_set_position = NULL;
cpp_view_set_size_fn g_view_set_size = NULL;
cpp_view_focus_fn g_view_focus = NULL;
cpp_view_raise_fn g_view_raise = NULL;
cpp_view_get_geometry_fn g_view_get_geometry = NULL;
cpp_view_close_fn g_view_close = NULL;
cpp_view_set_fullscreen_fn g_view_set_fullscreen = NULL;
cpp_view_minimize_fn g_view_minimize = NULL;
cpp_workspace_arrange_fn g_workspace_arrange = NULL;
cpp_workspace_set_active_fn g_workspace_set_active = NULL;
cpp_server_quit_fn g_server_quit = NULL;
cpp_server_spawn_fn g_server_spawn = NULL;

void havel_cpp_register_view_callbacks(
    cpp_view_set_position_fn set_position,
    cpp_view_set_size_fn set_size,
    cpp_view_focus_fn focus,
    cpp_view_raise_fn raise,
    cpp_view_get_geometry_fn get_geometry,
    cpp_view_close_fn close,
    cpp_view_set_fullscreen_fn set_fullscreen,
    cpp_view_minimize_fn minimize
) {
    g_view_set_position = set_position;
    g_view_set_size = set_size;
    g_view_focus = focus;
    g_view_raise = raise;
    g_view_get_geometry = get_geometry;
    g_view_close = close;
    g_view_set_fullscreen = set_fullscreen;
    g_view_minimize = minimize;
}

void havel_cpp_register_workspace_callbacks(
    cpp_workspace_arrange_fn arrange,
    cpp_workspace_set_active_fn set_active
) {
    g_workspace_arrange = arrange;
    g_workspace_set_active = set_active;
}

void havel_cpp_register_server_callbacks(
    cpp_server_quit_fn quit,
    cpp_server_spawn_fn spawn
) {
    g_server_quit = quit;
    g_server_spawn = spawn;
}

void havel_wlr_quit(void) {
    if (g_server_quit) {
        g_server_quit();
    }
}

// Forward declarations
struct havel_output;
struct havel_keyboard;
struct havel_xdg_view;
struct havel_xwayland_view;

// Event handlers defined later in this file, referenced from
// havel_wlr_create's signal wiring.
static void server_new_output(struct wl_listener *listener, void *data);
static void session_active(struct wl_listener *listener, void *data);
static void server_new_input(struct wl_listener *listener, void *data);
static void server_new_virtual_keyboard(struct wl_listener *listener, void *data);
static void server_new_virtual_pointer(struct wl_listener *listener, void *data);
static void server_new_capture_session(struct wl_listener *listener, void *data);
static void server_new_layer_surface(struct wl_listener *listener, void *data);
static void server_new_toplevel_decoration(struct wl_listener *listener, void *data);
static void handle_pointer_constraint(struct wl_listener *listener, void *data);
static void seat_request_set_selection(struct wl_listener *listener, void *data);
static void seat_request_set_primary_selection(struct wl_listener *listener, void *data);

// Global server pointer for overlay access
static struct havel_wlr_server *server = NULL;

struct havel_wlr_server {
    struct wl_display *display;
    struct wlr_backend *backend;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;

    struct wlr_compositor *compositor;
    struct wlr_output_layout *output_layout;
    struct wlr_scene *scene;
    // Full-output background rect: wlroots 0.20 has no scene background
    // color API (that arrived in 0.21), so the wallpaper plugin's color
    // is rendered as the scene's bottom-most rect, created here BEFORE
    // the workspace trees so it stays first child.
    struct wlr_scene_rect *bg_rect;
    // Wallpaper image: a tree created BETWEEN bg_rect and the workspace
    // trees, so the image renders above the solid background colour and
    // below every window. Updated via havel_wlr_set_wallpaper.
    struct wlr_scene_tree *wallpaper_tree;
    struct wlr_scene_buffer *wallpaper_buffer;
    uint32_t *wallpaper_pixels;   // last-set image, ARGB8888 (owned copy)
    int wallpaper_w, wallpaper_h;

    struct wlr_xdg_shell *xdg_shell;
    struct wl_listener new_xdg_toplevel;
    struct wl_listener new_xdg_surface;
    struct wlr_xdg_decoration_manager_v1 *xdg_decoration_manager;
    struct wl_listener new_toplevel_decoration;

    // Overlay scene layer (for Alt-Tab, Overview, etc.)
    struct wlr_scene_tree *overlay_layer;

    // Positions scene outputs from the output layout (set at scene
    // creation; each scene output is registered with it below).
    struct wlr_scene_output_layout *scene_output_layout;

    struct wlr_xwayland *xwayland;
    struct wl_listener new_xwayland_surface;
    bool xwayland_seat_set;  // seat wired after creation (xwayland is
                             // created before the seat in init)

    // Layer-shell v1 (for waybar, notifications, etc.)
    struct wlr_layer_shell_v1 *layer_shell;
    struct wl_listener new_layer_surface;

    // Foreign toplevel management v1 (for taskbars, window switchers)
    struct wlr_foreign_toplevel_manager_v1 *foreign_toplevel_manager;

    // Pointer constraints v1 (for games)
    struct wlr_pointer_constraints_v1 *pointer_constraints;
    struct wl_listener pointer_constraint;

    // Relative pointer v1 (for games)
    struct wlr_relative_pointer_manager_v1 *relative_pointer_manager;

    // Idle inhibit v1 (prevent screensaver)
    struct wlr_idle_inhibit_manager_v1 *idle_inhibit_manager;

    // Idle notify v1 (screensaver support)
    struct wlr_idle_notifier_v1 *idle_notifier;

    // Virtual pointer v1 (remote desktop)
    struct wlr_virtual_pointer_manager_v1 *virtual_pointer_manager;
    struct wl_listener new_virtual_pointer;

    // Virtual keyboard v1 (input injection for tests/remote control)
    struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_manager;

    // Data control v1 (clipboard management)
    struct wlr_data_control_manager_v1 *data_control_manager;

    // Input method v2 (IME)
    struct wlr_input_method_manager_v2 *input_method_manager;

    // Text input v3 (text input)
    struct wlr_text_input_manager_v3 *text_input_manager;

    // Cursor shape v1 (cursor customization)
    struct wlr_cursor_shape_manager_v1 *cursor_shape_manager;

    // Linux DMA-BUF v1 (buffer sharing)
    struct wlr_linux_dmabuf_v1 *linux_dmabuf;

    // Presentation time (frame timing)
    struct wlr_presentation *presentation;

    struct wlr_tablet_manager_v2 *tablet_manager;

    // Fractional scale v1 (high DPI)
    struct wlr_fractional_scale_manager_v1 *fractional_scale_manager;

    // Export DMA-BUF v1 (screen capture)
    struct wlr_export_dmabuf_manager_v1 *export_dmabuf_manager;

    // Color management v1 (color calibration)
    struct wlr_color_manager_v1 *color_manager;

    // Extended foreign toplevel list v1
    struct wlr_ext_foreign_toplevel_list_v1 *ext_foreign_toplevel_list;

    struct wlr_seat *seat;
    struct wlr_cursor *cursor;
    struct wlr_xcursor_manager *cursor_mgr;

    struct wl_listener new_output;
    struct wl_listener session_active;
    struct wl_listener new_input;
    struct wl_listener new_virtual_keyboard;
    struct wl_listener new_capture_session;  // ext-image-copy-capture
    // Clipboard: a data-control client asks the seat to install its
    // source. Without a handler the selection is silently dropped.
    struct wl_listener request_set_selection;
    struct wl_listener request_set_primary_selection;

    // ext-image-copy-capture v1 (panel/portal capture path; replaces the
    // deprecated wlr-screencopy-v1 for output capture).
    struct wlr_ext_output_image_capture_source_manager_v1 *ext_output_capture_source_manager;
    struct wlr_ext_image_copy_capture_manager_v1 *ext_image_copy_capture_manager;

    struct wl_listener cursor_motion;
    struct wl_listener cursor_motion_absolute;
    struct wl_listener cursor_button;
    struct wl_listener cursor_axis;
    struct wl_listener cursor_frame;
    // Cursor image sources: the seat tells us a client wants a cursor
    // surface, the shape manager gives named shapes.
    struct wl_listener request_set_cursor;
    struct wl_listener request_set_shape;
    // Force software cursors on every output (wlr_output_lock_software_cursors).
    // Balanced: lock once when turning on, unlock once when off.
    bool software_cursor_forced;

    // Force scene rendering on every output. wlroots' attach-render lock
    // disables direct scan-out while enabled; outputs created later inherit
    // this state. This is independent from the software-cursor lock.
    bool compositing_enabled;

    uint32_t active_workspace;
    struct wl_list outputs; // havel_output::link
    struct wl_list layer_surfaces; // havel_layer_surface::link (for usable-area recompute)

    // Global workspace trees (shared across all outputs)
    struct wlr_scene_tree *workspaces[HAVEL_WORKSPACE_COUNT];

    // Gamma control v1 manager
    struct wlr_gamma_control_manager_v1 *gamma_control_manager;

    // Session for VT switching
    struct wlr_session *session;

    // Interactive move/resize state
    struct {
        struct havel_xdg_view *view;
        double start_x, start_y;      // Cursor position at grab start
        int view_start_x, view_start_y; // View position at grab start
        int view_start_w, view_start_h; // View size at grab start (for resize)
        enum {
            INTERACTIVE_NONE = 0,
            INTERACTIVE_MOVE,
            INTERACTIVE_RESIZE,
        } mode;
        uint32_t edges;  // Resize edges
    } grab;

    // C++ server handle - owns WM policy/state
    struct havel_cpp_server *cpp_server;
    
    // Performance metrics
    uint64_t frame_count;      // Total frames rendered
    float current_fps;         // Current FPS (updated every second)
    uint64_t startup_time;     // Monotonic time at startup (for uptime calculation)
};

struct havel_output {
    struct wlr_output *output;
    struct wlr_scene_output *scene_output;
    struct wl_listener frame;
    struct wl_listener needs_frame;
    struct wl_listener destroy;
    // No damage listener: wlroots' scene output tracks backend damage.

    struct havel_wlr_server *server;
    bool is_primary;
    bool cursor_mode_logged;   // one-shot hardware/software cursor report
    bool cursor_software_locked;
    // True while this output holds wlroots' attach-render lock, which
    // forces the scene compositor to render instead of direct scan-out.
    bool composition_locked;
    struct wl_list link;

    // True once an enable commit succeeded. Native DRM boots with the
    // session not yet VT-active: atomic modeset commits fail EPERM
    // (the X server on the previous VT still holds DRM master) until
    // seatd activates the session and switches VT - outputs are retried
    // on the session's active signal (see session_active_cb).
    bool enable_ok;
    
    // Per-output workspace tracking
    uint32_t active_workspace;  // This output's active workspace

    // Gamma control v1 manager
    struct wlr_gamma_control_manager_v1 *gamma_control_manager;

    // Gamma/temperature/brightness/zoom state
    float gamma;
    int temperature;
    float brightness;
    float zoom;  // Per-monitor zoom level
    float zoom_center_x;  // Last zoom centre (output-local), -1 = unset
    float zoom_center_y;
    bool zoom_pos_override;  // scene output position moved for zoom; must be
                             // restored to the layout position on zoom-out
    float committed_scale;   // last scale handed to a commit; a change needs
                             // a full-damage repaint (partial damage across
                             // a scale change stacks mixed-scale patches)

    // Gamma LUT buffers (allocated once per output)
    uint16_t *gamma_ramp_red;
    uint16_t *gamma_ramp_green;
    uint16_t *gamma_ramp_blue;
    size_t gamma_ramp_size;
};

struct havel_keyboard {
    struct wlr_keyboard *keyboard;
    struct wl_listener modifiers;
    struct wl_listener key;
    struct wl_listener destroy;

    struct havel_wlr_server *server;
    
    // XKB state for keysym lookup (international keyboard support)
    struct xkb_state *xkb_state;
    struct xkb_keymap *keymap;
};

// View-kind tag: MUST be the first member of every C view wrapper struct.
// The cpp_impl_view_* callbacks receive an untyped nativeHandle and read
// this tag before casting, so XWayland views stop being reinterpreted as
// XDG views (wild-pointer deref on focus/close/fullscreen/minimize).
enum havel_view_kind {
    HAVEL_VIEW_XDG = 0x58444756,      // "XDGV"
    HAVEL_VIEW_XWAYLAND = 0x58574C56, // "XWLV"
};

struct havel_xdg_decoration {
    struct wlr_xdg_toplevel_decoration_v1 *decoration;
    struct wl_listener request_mode;
    struct wl_listener destroy;
    struct wl_listener commit;
    bool commit_linked;
};

struct havel_xdg_view {
    enum havel_view_kind kind;  // must stay first: tag read before cast
    struct wlr_xdg_surface *xdg_surface;
    struct wlr_scene_tree *scene_tree;
    struct havel_wlr_server *server;

    // NO workspace_id - C++ owns this
    // NO mapped flag - C++ owns this
    // NO geometry - C++ owns this

    // Only wlroots handles and C++ opaque pointer
    void *cpp_view;  // Opaque pointer to C++ View object
    void *scene_graph_view;  // Scene graph View (SceneView*)
    bool destroyed;  // Guard: cleanup runs exactly once (toplevel destroy
                     // fires before xdg_surface destroy on client teardown)

    struct wl_listener map;
    struct wl_listener unmap;
    struct wl_listener destroy;          // xdg_surface->events.destroy
    struct wl_listener toplevel_destroy; // toplevel->events.destroy (fires first)
    struct wl_listener surface_commit;  // Initial configure + committed geometry
    bool initial_configure_sent;
    struct wl_listener set_app_id;      // Called when app_id is set
    struct wl_listener set_title;       // Called when title is set
    struct wl_listener request_move;    // Window move request
    struct wl_listener request_resize;  // Window resize request
    struct wl_listener request_minimize; // Minimize request
    struct wl_listener request_maximize; // Maximize request
    struct wl_listener request_fullscreen; // Fullscreen request
    float opacity;                          // per-view opacity (1.0 = opaque)
};

struct havel_xwayland_view {
    enum havel_view_kind kind;  // must stay first: tag read before cast
    struct wlr_xwayland_surface *xsurface;
    struct wlr_scene_tree *scene_tree;
    struct havel_wlr_server *server;

    // NO workspace_id - C++ owns this
    // NO geometry - C++ owns this

    void *cpp_view;  // Opaque pointer to C++ View object
    void *scene_graph_view;  // Scene graph View (SceneView*)

    struct wl_listener destroy;
    // An X window's wl_surface is NOT valid at new-surface time - it
    // arrives with the associate event and leaves with dissociate
    // ("struct wlr_surface is valid once the associate event is
    // emitted" - wlr/xwayland.h). Creating the scene surface before
    // association passes NULL and segfaults the compositor (observed
    // live: SIGSEGV in wlr_scene_surface_create from
    // server_new_xwayland_surface the moment an X client mapped).
    struct wl_listener associate;
    struct wl_listener dissociate;
    struct wl_listener surface_commit;
    bool surface_commit_linked;
    bool scene_surface_created;

    // Cascade spawn: X clients (xred) silently request (40,40) with
    // their OWN configure event, which wlroots honors by updating
    // wlr_xwayland_surface->position at map commit. Without a late
    // override hook, the compositor's cascade position gets clobbered
    // by every such configure (observed live: all five windows landed
    // at (40,40) despite the clue in the log showing stacking spawn
    // #0..4 at (40,40),(80,80),(120,120),(160,160),(200,200)).
    // The cascade offset is stored here; the configure handler re-
    // applies it after honoring the client-side resize.
    int pending_cascade_x;  // -1 while unset (no cascade)
    int pending_cascade_y;
    struct wl_listener request_configure;  // xsurface->events.request_configure
    struct wl_listener set_title;          // xsurface->events.set_title
    struct wl_listener set_class;          // xsurface->events.set_class
    struct wl_listener set_role;           // xsurface->events.set_role
    struct wl_listener request_fullscreen; // xsurface->events.request_fullscreen
    struct wl_listener request_maximize;   // xsurface->events.request_maximize
    struct wl_listener request_activate;   // xsurface->events.request_activate
    float opacity;                          // per-view opacity (1.0 = opaque)
};

// Forward function declarations
static void xdg_view_set_position(struct havel_xdg_view *view, int x, int y);
static void xwayland_view_set_position(struct havel_xwayland_view *view, int x, int y);
static void view_apply_opacity(struct wlr_scene_tree *tree, float opacity);

// ============================================================================
// Callback Implementations (C++ → C)
// ============================================================================

static void cpp_impl_view_set_position(void* view, int x, int y) {
    if (!view) return;

    // Dispatch on the view-kind tag: scene_tree sits at the same offset in
    // both structs, but position logic differs (xdg_view_set_position is
    // XDG-specific; XWayland positions via xsurface).
    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;
        if (xdg_view->scene_tree) {
            xdg_view_set_position(xdg_view, x, y);
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;
        // Cascade spawn means this position wins over any client
        // configure that lands later (see xwayland_view_handle_configure).
        xwl->pending_cascade_x = x;
        xwl->pending_cascade_y = y;
        wlr_xwayland_surface_configure(xwl->xsurface, x, y,
                                       xwl->xsurface->width, xwl->xsurface->height);
        if (xwl->scene_tree) {
            wlr_scene_node_set_position(&xwl->scene_tree->node, x, y);
        }
    }
}

static void cpp_impl_view_set_size(void* view, int w, int h) {
    if (!view) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;
        if (xdg_view->xdg_surface && xdg_view->xdg_surface->toplevel) {
            struct wlr_xdg_surface *surface = xdg_view->xdg_surface;
            LOG_DEBUG("[XDG] resize request: view=%p want=%dx%d current=%dx%d "
                     "pending=%dx%d committed=%dx%d",
                    (void*)view, w, h,
                    surface->toplevel->current.width, surface->toplevel->current.height,
                    surface->toplevel->pending.width,
                    surface->toplevel->pending.height,
                    surface->current.geometry.width, surface->current.geometry.height);
            wlr_xdg_toplevel_set_size(xdg_view->xdg_surface->toplevel, w, h);
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;
        if (xwl->xsurface) {
            int x = xwl->pending_cascade_x >= 0 ? xwl->pending_cascade_x : xwl->xsurface->x;
            int y = xwl->pending_cascade_y >= 0 ? xwl->pending_cascade_y : xwl->xsurface->y;
            wlr_xwayland_surface_configure(xwl->xsurface, x, y, w, h);
        }
    }
}

// The view's real on-screen geometry. The C++ View carries the logical
// geometry (the size the client asked for), but the window sits where the
// compositor placed it: the scene node's position plus the size the
// client committed.
void havel_wlr_get_view_geometry(void* c_view, int* x, int* y, int* w, int* h) {
    if (!c_view) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)c_view;
        if (xdg_view->scene_tree) {
            if (x) *x = xdg_view->scene_tree->node.x;
            if (y) *y = xdg_view->scene_tree->node.y;
        }
        if (xdg_view->xdg_surface) {
            // The size the client draws: the committed buffer. The
            // configured size (toplevel->current) is only what the
            // compositor asked for - a client may keep its own size, and
            // the window geometry the client reports (current.geometry)
            // is often not set at all. The buffer size is what the
            // window covers on the screen, so it is also what the
            // decorations have to match.
            int32_t cw = 0;
            int32_t ch = 0;
            struct wlr_surface *surface = xdg_view->xdg_surface->surface;
            if (surface) {
                cw = surface->current.buffer_width;
                ch = surface->current.buffer_height;
            }
            if (cw <= 0 || ch <= 0) {
                cw = xdg_view->xdg_surface->toplevel
                    ? xdg_view->xdg_surface->toplevel->current.width : 0;
                ch = xdg_view->xdg_surface->toplevel
                    ? xdg_view->xdg_surface->toplevel->current.height : 0;
            }
            if (w) *w = cw;
            if (h) *h = ch;
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)c_view;
        if (xwl->scene_tree) {
            if (x) *x = xwl->scene_tree->node.x;
            if (y) *y = xwl->scene_tree->node.y;
        }
        if (xwl->xsurface) {
            if (w) *w = xwl->xsurface->width;
            if (h) *h = xwl->xsurface->height;
        }
    }
}

// ============================================================================
// Server-side decorations
//
// The decoration plugin draws the title bar, the border and the shadow of a
// window into a subtree of the window's own scene node. The subtree sits
// below the client surface, so the decorations never cover the client's
// content, and it stacks with the window: a window above covers the
// decorations of the window below, exactly like the window itself.
// ============================================================================

// The decoration subtree of a view: created on demand and kept until the
// plugin destroys it (the view's scene node takes it down with the view).
struct havel_deco_tree {
    struct wlr_scene_tree *tree;
    void *view;  // the C++ View the decorations belong to
    struct wl_listener destroy;
    struct wl_list link;
};

static struct wl_list g_deco_trees;

static void deco_tree_handle_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_deco_tree *deco = wl_container_of(listener, deco, destroy);
    // The node is going away: leave its destroy signal before wlroots
    // asserts that no listener is left on it.
    wl_list_remove(&deco->destroy.link);
    wl_list_remove(&deco->link);
    free(deco);
}

// The decoration subtree of a view, created on first use. The plugin asks
// again after it destroyed the old one (a geometry or style change
// redraws the decorations), so the tree is looked up by the view first.
void* havel_wlr_create_view_deco_tree(void* c_view) {
    if (!c_view) return NULL;

    struct wlr_scene_tree *view_tree = NULL;
    void *cpp_view = NULL;
    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)c_view;
        view_tree = xdg_view->scene_tree;
        cpp_view = xdg_view->cpp_view;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)c_view;
        view_tree = xwl->scene_tree;
        cpp_view = xwl->cpp_view;
    }
    if (!view_tree || !cpp_view) return NULL;

    struct havel_deco_tree *deco;
    wl_list_for_each(deco, &g_deco_trees, link) {
        if (deco->view == cpp_view) {
            return (void*)deco->tree;
        }
    }

    struct wlr_scene_tree *tree = wlr_scene_tree_create(view_tree);
    if (!tree) return NULL;
    // Below the client surface: the shadow and the border belong behind
    // the window content.
    wlr_scene_node_lower_to_bottom(&tree->node);

    deco = calloc(1, sizeof(*deco));
    if (!deco) {
        wlr_scene_node_destroy(&tree->node);
        return NULL;
    }
    deco->tree = tree;
    deco->view = cpp_view;
    deco->destroy.notify = deco_tree_handle_destroy;
    wl_signal_add(&tree->node.events.destroy, &deco->destroy);
    wl_list_insert(&g_deco_trees, &deco->link);
    return (void*)tree;
}

// The view whose decoration is under the point. The hit test runs over
// the scene graph, so a title bar that another window covers does not
// match: the window above owns the point.
void* havel_wlr_view_at_decoration(double lx, double ly) {
    struct havel_wlr_server *server = g_running_server;
    if (!server) return NULL;


    double sx = 0.0, sy = 0.0;
    struct wlr_scene_node *node =
        wlr_scene_node_at(&server->scene->tree.node, lx, ly, &sx, &sy);
    if (!node) return NULL;

    for (struct wlr_scene_node *n = node; n; n = n->parent ? &n->parent->node : NULL) {
        struct havel_deco_tree *deco;
        wl_list_for_each(deco, &g_deco_trees, link) {
            if (&deco->tree->node == n) {
                return deco->view;
            }
        }
    }
    return NULL;
}

// The view under the point, client content included (not just the
// decoration). Same scene hit test; the top-most buffer node is a scene
// surface whose wlr_surface carries the view backpointer the map path
// stored (xdg_surface->data / xsurface->data). Returns the opaque C++
// view handle (Window::nativeHandle() side), or NULL.
void* havel_wlr_window_at(double lx, double ly) {
    struct havel_wlr_server *server = g_running_server;
    if (!server) return NULL;

    double sx = 0.0, sy = 0.0;
    struct wlr_scene_node *node =
        wlr_scene_node_at(&server->scene->tree.node, lx, ly, &sx, &sy);
    if (!node || node->type != WLR_SCENE_NODE_BUFFER) return NULL;

    struct wlr_scene_buffer *buf = wlr_scene_buffer_from_node(node);
    struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(buf);
    if (!ss || !ss->surface) return NULL;

    struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(ss->surface);
    if (xdg && xdg->data) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)xdg->data;
        return xdg_view->cpp_view;
    }
    struct wlr_xwayland_surface *xs = wlr_xwayland_surface_try_from_wlr_surface(ss->surface);
    if (xs && xs->data) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)xs->data;
        return xwl->cpp_view;
    }
    return NULL;
}

static void cpp_impl_view_focus(void* view) {
    LOG_INFO("[C] cpp_impl_view_focus: %p", view);
    if (!view) return;

    // View-kind tag is the first member of BOTH wrapper structs (see
    // havel_view_kind), so it can be read before knowing which struct
    // this is. XWayland views used to be reinterpreted as XDG views
    // here — wild pointer deref on focus of any X11 window.
    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    struct wlr_surface *surface = NULL;
    struct havel_wlr_server *view_server = NULL;

    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;
        if (xdg_view->xdg_surface) {
            surface = xdg_view->xdg_surface->surface;
            view_server = xdg_view->server;
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;
        if (xwl->xsurface) {
            // Keyboard enter alone does not activate the X window. Match
            // the pointer-focus path so IPC/script focus also routes keys.
            wlr_xwayland_surface_activate(xwl->xsurface, true);
            surface = xwl->xsurface->surface;
            view_server = xwl->server;
        }
    }

    if (surface && view_server) {
        struct wlr_seat *seat = view_server->seat;
        struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
        LOG_INFO("[C] Calling wlr_seat_keyboard_notify_enter");
        if (keyboard) {
            wlr_seat_keyboard_notify_enter(seat, surface,
                keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
            LOG_INFO("[C] wlr_seat_keyboard_notify_enter complete");
        } else {
            LOG_WARN("[C] No keyboard available");
        }
    } else {
        LOG_WARN("[C] Could not resolve surface for focus");
    }
}

static void cpp_impl_view_raise(void* view) {
    LOG_INFO("[C] cpp_impl_view_raise: %p", view);
    if (!view) return;

    // scene_tree sits at the same offset in both wrapper structs (after the
    // kind tag + surface pointer), but resolve through the right struct for
    // clarity and future-proofing.
    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    struct wlr_scene_tree *scene_tree = NULL;

    if (kind == HAVEL_VIEW_XDG) {
        scene_tree = ((struct havel_xdg_view*)view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        scene_tree = ((struct havel_xwayland_view*)view)->scene_tree;
    }

    if (!scene_tree) {
        LOG_WARN("[C] Invalid view or scene_tree");
        return;
    }
    LOG_INFO("[C] Calling wlr_scene_node_raise_to_top");
    wlr_scene_node_raise_to_top(&scene_tree->node);
    LOG_INFO("[C] wlr_scene_node_raise_to_top complete");
}

static void cpp_impl_view_get_geometry(void* view, int* x, int* y, int* w, int* h) {
    if (!view) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    if (x) *x = 0;
    if (y) *y = 0;
    if (w) *w = 0;
    if (h) *h = 0;

    struct wlr_scene_tree *scene_tree = NULL;

    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;

        // Get position from scene node (single source of truth)
        scene_tree = xdg_view->scene_tree;

        // Get size from XDG surface geometry
        if (xdg_view->xdg_surface && xdg_view->xdg_surface->surface) {
            struct wlr_box geo = xdg_view->xdg_surface->current.geometry;
            if (w) *w = geo.width;
            if (h) *h = geo.height;
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;

        scene_tree = xwl->scene_tree;

        // XWayland surface has no xdg geometry; use the surface's current size
        if (xwl->xsurface) {
            if (w) *w = xwl->xsurface->width;
            if (h) *h = xwl->xsurface->height;
        }
    }

    if (scene_tree) {
        if (x) *x = scene_tree->node.x;
        if (y) *y = scene_tree->node.y;
    }
}

static void cpp_impl_view_close(void* view) {
    if (!view) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;
        if (xdg_view->xdg_surface && xdg_view->xdg_surface->toplevel) {
            wlr_xdg_toplevel_send_close(xdg_view->xdg_surface->toplevel);
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;
        if (xwl->xsurface) {
            wlr_xwayland_surface_close(xwl->xsurface);
        }
    }
}

static void cpp_impl_view_set_fullscreen(void* view, bool fullscreen) {
    if (!view) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *xdg_view = (struct havel_xdg_view*)view;
        if (xdg_view->xdg_surface && xdg_view->xdg_surface->toplevel) {
            wlr_xdg_toplevel_set_fullscreen(xdg_view->xdg_surface->toplevel, fullscreen);
        }
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *xwl = (struct havel_xwayland_view*)view;
        if (xwl->xsurface) {
            wlr_xwayland_surface_set_fullscreen(xwl->xsurface, fullscreen);
        }
    }
}

static void cpp_impl_view_minimize(void* view) {
    if (!view) return;

    // Hide the scene node to minimize (doesn't unmap, just hides).
    // scene_tree is at the same offset in both wrapper structs.
    enum havel_view_kind kind = *(enum havel_view_kind*)view;
    struct wlr_scene_tree *scene_tree = NULL;

    if (kind == HAVEL_VIEW_XDG) {
        scene_tree = ((struct havel_xdg_view*)view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        scene_tree = ((struct havel_xwayland_view*)view)->scene_tree;
    }

    if (scene_tree) {
        wlr_scene_node_set_enabled(&scene_tree->node, false);
    }
}

static void cpp_impl_workspace_arrange(uint32_t workspace_id) {
    // Triggered from C++ when layout needs to be recalculated
    // The actual arrangement logic is now in C++
    (void)workspace_id;
}

// Workspace animation state
static struct {
    uint32_t from_workspace;
    uint32_t to_workspace;
    uint64_t start_time;
    uint32_t duration_ms;
    bool animating;
} g_workspace_anim = {0};

// Switch workspace on ALL outputs (global/workspace switching)
static void workspace_set_active_global(uint32_t workspace_id) {
    if (!g_running_server || workspace_id >= HAVEL_WORKSPACE_COUNT) return;
    
    uint32_t old_workspace = g_running_server->active_workspace;
    
    // Start workspace switch animation
    g_workspace_anim.from_workspace = old_workspace;
    g_workspace_anim.to_workspace = workspace_id;
    g_workspace_anim.start_time = get_monotonic_time_ms();
    g_workspace_anim.duration_ms = 250;  // 250ms crossfade
    g_workspace_anim.animating = (old_workspace != workspace_id);
    
    // Enable both workspaces during animation
    if (g_workspace_anim.animating) {
        wlr_scene_node_set_enabled(&g_running_server->workspaces[old_workspace]->node, true);
        wlr_scene_node_set_enabled(&g_running_server->workspaces[workspace_id]->node, true);
        
        // Set old workspace to fade out (will be updated in frame handler)
        LOG_INFO("[WORKSPACE] Starting workspace switch animation %u -> %u", 
                 old_workspace, workspace_id);
    } else {
        // No animation needed
        for (uint32_t i = 0; i < HAVEL_WORKSPACE_COUNT; i++) {
            wlr_scene_node_set_enabled(&g_running_server->workspaces[i]->node, false);
        }
        wlr_scene_node_set_enabled(&g_running_server->workspaces[workspace_id]->node, true);
    }
    
    g_running_server->active_workspace = workspace_id;
    
    // Update all outputs to match global workspace
    struct havel_output *output;
    wl_list_for_each(output, &g_running_server->outputs, link) {
        output->active_workspace = workspace_id;
    }
    
    LOG_INFO("[WORKSPACE] Global workspace switched to %u", workspace_id);
}

// Switch workspace on a SPECIFIC output (per-monitor workspace switching)
static void workspace_set_active_output(struct havel_output *havel_out, uint32_t workspace_id) {
    if (!havel_out || !g_running_server || workspace_id >= HAVEL_WORKSPACE_COUNT) return;
    
    // Update this output's active workspace
    havel_out->active_workspace = workspace_id;
    
    // For per-monitor workspaces, we would need per-output workspace trees
    // For now, update global workspace if this is the primary output
    if (havel_out->is_primary) {
        workspace_set_active_global(workspace_id);
    }
    
    LOG_INFO("[WORKSPACE] Output %s switched to workspace %u", 
             havel_out->output->name, workspace_id);
}

static void cpp_impl_workspace_set_active(uint32_t workspace_id) {
    // Update C layer workspace state (global switching)
    workspace_set_active_global(workspace_id);
}

static void cpp_impl_server_quit(void) {
    // This is called from C++ layer when quit is requested
    // We need to terminate the wl_display event loop
    // The display pointer is stored in the server struct
    // For now, we'll use a global pointer (initialized in havel_wlr_run)
    extern struct havel_wlr_server *g_running_server;
    if (g_running_server && g_running_server->display) {
        wl_display_terminate(g_running_server->display);
    }
}

static void cpp_impl_server_spawn(const char* command) {
    if (!command) return;
    
    // Parse command into argv (simple space-splitting, no shell)
    // Note: This is a simple parser; for complex commands with quotes/escaping,
    // the caller should use the IPC JSON argv array format instead.
    char* cmd_copy = strdup(command);
    if (!cmd_copy) {
        LOG_ERROR("[Spawn] strdup failed");
        return;
    }
    
    char* argv[64];
    int argc = 0;
    char* token = strtok(cmd_copy, " \t\n");
    while (token && argc < 63) {
        argv[argc++] = token;
        token = strtok(NULL, " \t\n");
    }
    argv[argc] = NULL;
    
    if (argc == 0) {
        free(cmd_copy);
        return;
    }
    
    pid_t pid = fork();
    if (pid < 0) {
        LOG_ERROR("[Spawn] Fork failed for command: %s", command);
        free(cmd_copy);
        return;
    }
    if (pid == 0) {
        // Child process - execute command directly, no shell
        execvp(argv[0], argv);
        _exit(127);  // exec failed
    }
    // Parent process
    LOG_INFO("[Spawn] Launched: %s (PID: %d)", command, pid);
    free(cmd_copy);
}

// ============================================================================
// XDG View Handlers
// ============================================================================

// XDG surface commit listener - first configure plus committed geometry.
static void xdg_surface_handle_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_xdg_view *view = wl_container_of(listener, view, surface_commit);
    if (!view || !view->xdg_surface) return;

    if (!view->initial_configure_sent) {
        view->initial_configure_sent = true;
        if (view->xdg_surface->toplevel) {
            LOG_INFO("[XDG] First commit received, sending configure");
            wlr_xdg_toplevel_set_size(view->xdg_surface->toplevel, 800, 600);
            wlr_xdg_toplevel_set_activated(view->xdg_surface->toplevel, true);
        }
    }

    if (!view->cpp_view || !view->scene_tree || !view->xdg_surface->surface) return;
    struct wlr_surface *surface = view->xdg_surface->surface;
    int w = surface->current.buffer_width;
    int h = surface->current.buffer_height;
    if ((w <= 0 || h <= 0) && view->xdg_surface->toplevel) {
        w = view->xdg_surface->toplevel->current.width;
        h = view->xdg_surface->toplevel->current.height;
    }
    if (w > 0 && h > 0) {
        havel_cpp_on_view_geometry(view->server->cpp_server, view->cpp_view,
                                   view->scene_tree->node.x, view->scene_tree->node.y, w, h);
    }
}

static void xdg_view_set_position(struct havel_xdg_view *view, int x, int y) {
    if (!view || !view->scene_tree) return;
    // Geometry stored in C++ View now, not in C struct
    wlr_scene_node_set_position(&view->scene_tree->node, x, y);
}

static void xwayland_view_set_position(struct havel_xwayland_view *view, int x, int y) {
    if (!view || !view->scene_tree || !view->xsurface) return;
    // Client-initiated placements: xwayland honors the (x,y) request ->
    // compositor forwards it to the client (waiting for the configure
    // event handler to ack the final position).
    wlr_xwayland_surface_configure(view->xsurface, x, y,
                                   view->xsurface->width, view->xsurface->height);
    wlr_scene_node_set_position(&view->scene_tree->node, x, y);
}

static void xdg_view_handle_map(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, map);

    // Safety check: view might be in inconsistent state
    if (!view || !view->xdg_surface || !view->scene_tree || !view->cpp_view) {
        LOG_WARN("[XDG] MAP: Invalid view or null pointers");
        return;
    }

    LOG_INFO("[XDG] MAP: %p (xdg_surface=%p, scene_tree=%p, cpp_view=%p)",
             (void*)view, (void*)view->xdg_surface, (void*)view->scene_tree, view->cpp_view);

    // Hide loading screen on first window map
    loading_screen_hide();

    // Notify C++ layer - C++ owns mapped state
    havel_cpp_on_view_mapped(view->server->cpp_server, view->cpp_view);

    // Apply a maximize request that arrived before initialization:
    // clients (firefox) set toplevel state, then commit, so the request
    // signal fired while scheduling a configure would have asserted
    // (see xdg_handle_request_maximize). At map the surface is
    // initialized and the configure is legal. Same for fullscreen
    // (browsers with --kiosk / --start-fullscreen).
    if (view->xdg_surface->toplevel) {
        struct wlr_xdg_toplevel *toplevel = view->xdg_surface->toplevel;
        if (toplevel->requested.maximized) {
            LOG_INFO("[XDG] Applying deferred maximize for %p", (void*)view);
            wlr_xdg_toplevel_set_maximized(toplevel, true);
            if (!wl_list_empty(&view->server->outputs)) {
                struct havel_output *output =
                    wl_container_of(view->server->outputs.next, output, link);
                if (output && output->output) {
                    wlr_xdg_toplevel_set_size(toplevel,
                                              output->output->width, output->output->height);
                }
            }
        }
        if (toplevel->requested.fullscreen) {
            LOG_INFO("[XDG] Applying deferred fullscreen for %p", (void*)view);
            wlr_xdg_toplevel_set_fullscreen(toplevel, true);
        }
    }

    // Force node to top and enabled
    wlr_scene_node_raise_to_top(&view->scene_tree->node);
    wlr_scene_node_set_enabled(&view->scene_tree->node, true);

    // Position window in center of output (using output layout coordinates)
    // Get first output from list
    struct havel_output *havel_out = NULL;
    if (!wl_list_empty(&view->server->outputs)) {
        struct wl_list *next = view->server->outputs.next;
        havel_out = wl_container_of(next, havel_out, link);
    }
    struct wlr_output *wlr_out = havel_out ? havel_out->output : NULL;

    if (wlr_out && wlr_out->width > 0 && wlr_out->height > 0) {
        // Get surface size
        struct wlr_box geo = view->xdg_surface->current.geometry;
        int win_w = geo.width > 0 ? geo.width : 800;
        int win_h = geo.height > 0 ? geo.height : 600;

        // Get output position in layout (for multi-monitor support)
        struct wlr_box output_box;
        wlr_output_layout_get_box(view->server->output_layout, wlr_out, &output_box);

        // Center window in output using output_box dimensions (accounts for scale)
        int x = output_box.x + (output_box.width - win_w) / 2;
        int y = output_box.y + (output_box.height - win_h) / 2;
        wlr_scene_node_set_position(&view->scene_tree->node, x, y);
        LOG_INFO("[XDG] Positioned window at (%d, %d) size (%dx%d) on output %s",
                 x, y, win_w, win_h, wlr_out->name);
    }
    
    // Set keyboard focus to this surface
    struct wlr_seat *seat = view->server->seat;
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
    if (keyboard && view->xdg_surface->surface) {
        LOG_INFO("[XDG] Setting keyboard focus to surface %p", (void*)view->xdg_surface->surface);
        wlr_seat_keyboard_notify_enter(seat, view->xdg_surface->surface,
            keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
    }
    
    LOG_INFO("[DEBUG] Node raised, positioned, keyboard focus set");
}

static void xdg_view_handle_unmap(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, unmap);

    if (!view || !view->cpp_view) return;

    // Notify C++ layer - C++ owns mapped state
    havel_cpp_on_view_unmapped(view->server->cpp_server, view->cpp_view);
}

static void xdg_handle_app_id(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, set_app_id);

    if (!view || !view->cpp_view || !view->xdg_surface->toplevel) return;

    const char *app_id = view->xdg_surface->toplevel->app_id;
    LOG_INFO("[XDG] App ID set: %s", app_id ? app_id : "(null)");

    // Propagate into the C++ layer (View + core Window projection).
    // This used to be a log-only stub: window rules, app-id matched
    // IPC queries and the shell projection all saw an empty app id.
    if (app_id && view->server && view->server->cpp_server) {
        havel_cpp_on_view_app_id_changed(view->server->cpp_server, view->cpp_view, app_id);
    }
}

static void xdg_handle_title(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, set_title);

    if (!view || !view->cpp_view || !view->xdg_surface->toplevel) return;

    const char *title = view->xdg_surface->toplevel->title;
    LOG_INFO("[XDG] Title set: %s", title ? title : "(null)");

    // Propagate into the C++ layer (View + core Window + IPC broadcast)
    if (title && view->server && view->server->cpp_server) {
        havel_cpp_on_view_title_changed(view->server->cpp_server, view->cpp_view, title);
    }
}

// NEW: Window move request handler - THIS IS WHY WINDOWS CAN NOW MOVE!
static void xdg_handle_request_move(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, request_move);
    struct havel_wlr_server *server = view->server;
    
    if (!server->seat || !server->cursor) return;
    
    LOG_INFO("[XDG] Move request for view %p", (void*)view);
    
    // Start interactive move using the same grab system as Meta+click
    server->grab.view = view;
    server->grab.mode = INTERACTIVE_MOVE;
    server->grab.start_x = server->cursor->x;
    server->grab.start_y = server->cursor->y;
    server->grab.view_start_x = view->scene_tree->node.x;
    server->grab.view_start_y = view->scene_tree->node.y;
}

// NEW: Window resize request handler
static void xdg_handle_request_resize(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, request_resize);
    struct havel_wlr_server *server = view->server;
    struct wlr_xdg_toplevel_resize_event *event = data;
    
    if (!server->seat || !server->cursor) return;
    
    LOG_INFO("[XDG] Resize request for view %p (edges: %d)", (void*)view, event->edges);
    
    // Start interactive resize using the same grab system as Meta+click
    server->grab.view = view;
    server->grab.mode = INTERACTIVE_RESIZE;
    server->grab.start_x = server->cursor->x;
    server->grab.start_y = server->cursor->y;
    // Get current size from xdg surface geometry
    struct wlr_box geo = view->xdg_surface->current.geometry;
    server->grab.view_start_w = geo.width > 0 ? geo.width : 800;
    server->grab.view_start_h = geo.height > 0 ? geo.height : 600;
    
    // wlroots 0.20: Interactive resize handled by our custom grab system
    // wlr_cursor_start_interactive() doesn't exist in wlroots 0.20
}

// NEW: Maximize request handler
static void xdg_handle_request_maximize(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, request_maximize);

    if (!view || !view->xdg_surface->toplevel) return;

    // Maximize requests can arrive before the surface's first commit -
    // clients set toplevel state, THEN commit (firefox does exactly
    // this). Scheduling a configure on an uninitialized surface
    // asserts in wlroots and kills the compositor (observed live).
    // wlroots records the request in toplevel->requested; the map
    // handler applies it once the surface is initialized.
    if (!view->xdg_surface->initialized) {
        LOG_INFO("[XDG] Maximize request for %p before initialization - "
                 "will apply on map", (void*)view);
        return;
    }

    LOG_INFO("[XDG] Maximize request for view %p", (void*)view);

    // Toggle maximized state and resize window
    struct wlr_xdg_toplevel *toplevel = view->xdg_surface->toplevel;
    bool maximized = toplevel->current.maximized;

    if (!maximized) {
        // Maximize: set to output size
        wlr_xdg_toplevel_set_maximized(toplevel, true);
        // Get output size
        struct havel_output *output = NULL;
        if (!wl_list_empty(&view->server->outputs)) {
            struct wl_list *next = view->server->outputs.next;
            output = wl_container_of(next, output, link);
        }
        if (output && output->output) {
            wlr_xdg_toplevel_set_size(toplevel, output->output->width, output->output->height);
        }
    } else {
        // Restore: clear maximized state, size will be restored by client
        wlr_xdg_toplevel_set_maximized(toplevel, false);
    }
}

// NEW: Minimize request handler
static void xdg_handle_request_minimize(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, request_minimize);

    if (!view || !view->xdg_surface->toplevel) return;

    LOG_INFO("[XDG] Minimize request for view %p", (void*)view);

    // Hide the scene node to minimize
    if (view->scene_tree) {
        wlr_scene_node_set_enabled(&view->scene_tree->node, false);
    }
    
    // Notify C++ layer
    if (view->cpp_view) {
        havel_cpp_on_view_unmapped(view->server->cpp_server, view->cpp_view);
    }
}

// NEW: Fullscreen request handler
static void xdg_handle_request_fullscreen(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, request_fullscreen);

    if (!view || !view->xdg_surface->toplevel) return;

    // Same pre-initialization hazard as request_maximize: clients can
    // request fullscreen before their first commit (browsers with
    // --kiosk / --start-fullscreen do exactly this) and
    // wlr_xdg_toplevel_set_fullscreen schedules a configure that
    // asserts on an uninitialized surface. wlroots records the request
    // in toplevel->requested; the map handler applies it.
    if (!view->xdg_surface->initialized) {
        LOG_INFO("[XDG] Fullscreen request for %p before initialization - "
                 "will apply on map", (void*)view);
        return;
    }

    LOG_INFO("[XDG] Fullscreen request for view %p", (void*)view);

    // Toggle fullscreen state
    struct wlr_xdg_toplevel *toplevel = view->xdg_surface->toplevel;
    bool fullscreen = toplevel->current.fullscreen;
    wlr_xdg_toplevel_set_fullscreen(toplevel, !fullscreen);
}

static void xdg_view_cleanup(struct havel_xdg_view *view) {
    if (view->destroyed) return;
    view->destroyed = true;

    LOG_INFO("[XDG] DESTROY: %p (cpp_view=%p)", (void*)view, view->cpp_view);

    // CRITICAL: Save server pointer BEFORE any cleanup (needed for C++ notification)
    struct havel_wlr_server *server = view->server;
    void *cpp_view = view->cpp_view;

    // CRITICAL: Clear cpp_view pointer FIRST to prevent C++ from accessing freed memory
    view->cpp_view = NULL;

    // Remove toplevel-event listeners. On client teardown the toplevel
    // destroy signal fires BEFORE xdg_surface destroy (and wlroots
    // asserts in destroy_xdg_toplevel that request_* listeners are
    // gone) - removing them here covers both orderings via the
    // destroyed-flag guard.
    wl_list_remove(&view->set_app_id.link);
    wl_list_remove(&view->set_title.link);
    wl_list_remove(&view->request_move.link);
    wl_list_remove(&view->request_resize.link);
    wl_list_remove(&view->request_minimize.link);
    wl_list_remove(&view->request_maximize.link);
    wl_list_remove(&view->request_fullscreen.link);
    wl_list_remove(&view->toplevel_destroy.link);

    // Remove remaining listeners
    wl_list_remove(&view->map.link);
    wl_list_remove(&view->unmap.link);
    wl_list_remove(&view->destroy.link);

    // surface_commit may have already been removed by the commit handler
    if (view->surface_commit.notify != NULL) {
        wl_list_remove(&view->surface_commit.link);
    }

    // Notify C++ layer - C++ destroys its View object
    // DO NOT access view-> members after this point!
    if (cpp_view && server) {
        havel_cpp_on_view_destroyed(server->cpp_server, cpp_view);
    }

    // Destroy scene graph view (C owns this, not C++)
    if (view->scene_graph_view) {
        scene_view_destroy((SceneView*)view->scene_graph_view);
        view->scene_graph_view = NULL;
        LOG_INFO("[Scene] Scene graph view destroyed");
    }

    // Scene node is destroyed automatically by wlr_scene_xdg_surface_create
    // Do NOT manually destroy it

    LOG_INFO("[XDG] View freed");
    free(view);
}

// Toplevel destroy: fires first on client teardown, before wlroots
// asserts that request_* listeners are detached.
static void xdg_view_handle_toplevel_destroy(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, toplevel_destroy);
    (void)data;
    xdg_view_cleanup(view);
}

// xdg_surface destroy: fires on other teardown paths (e.g. wl_surface
// role change). Idempotent via the destroyed flag.
static void xdg_view_handle_destroy(struct wl_listener *listener, void *data) {
    struct havel_xdg_view *view = wl_container_of(listener, view, destroy);
    (void)data;
    xdg_view_cleanup(view);
}

static void xdg_decoration_apply_mode(struct havel_xdg_decoration *holder) {
    // set_mode schedules an xdg configure and asserts before the first
    // client commit has initialized the surface (observed with foot).
    if (!holder->decoration->toplevel->base->initialized) return;
    if (holder->commit_linked) {
        wl_list_remove(&holder->commit.link);
        holder->commit_linked = false;
    }
    wlr_xdg_toplevel_decoration_v1_set_mode(holder->decoration,
        WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

static void xdg_decoration_initial_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_xdg_decoration *holder = wl_container_of(listener, holder, commit);
    xdg_decoration_apply_mode(holder);
}

static void xdg_decoration_request_mode(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_xdg_decoration *holder = wl_container_of(listener, holder, request_mode);
    xdg_decoration_apply_mode(holder);
}

static void xdg_decoration_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_xdg_decoration *holder = wl_container_of(listener, holder, destroy);
    wl_list_remove(&holder->request_mode.link);
    wl_list_remove(&holder->destroy.link);
    if (holder->commit_linked) wl_list_remove(&holder->commit.link);
    free(holder);
}

static void server_new_toplevel_decoration(struct wl_listener *listener, void *data) {
    (void)listener;
    struct wlr_xdg_toplevel_decoration_v1 *decoration = data;
    struct havel_xdg_decoration *holder = calloc(1, sizeof(*holder));
    if (!holder) {
        LOG_WARN("[Decoration] allocation failed; decoration request cannot be tracked");
        return;
    }
    holder->decoration = decoration;
    holder->request_mode.notify = xdg_decoration_request_mode;
    wl_signal_add(&decoration->events.request_mode, &holder->request_mode);
    holder->destroy.notify = xdg_decoration_destroy;
    wl_signal_add(&decoration->events.destroy, &holder->destroy);
    if (!decoration->toplevel->base->initialized) {
        holder->commit.notify = xdg_decoration_initial_commit;
        wl_signal_add(&decoration->toplevel->base->surface->events.commit,
                      &holder->commit);
        holder->commit_linked = true;
    }
    xdg_decoration_apply_mode(holder);
}

static void server_new_xdg_toplevel(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel *toplevel = data;
    struct wlr_xdg_surface *xdg_surface = toplevel->base;

    LOG_INFO("[XDG] New toplevel: %p (surface=%p)", (void*)toplevel, (void*)xdg_surface);

    if (xdg_surface->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL) {
        LOG_WARN("[XDG] Toplevel has wrong role: %d", xdg_surface->role);
        return;
    }

    struct havel_xdg_view *view = calloc(1, sizeof(*view));
    view->kind = HAVEL_VIEW_XDG;
    view->opacity = 1.0f;
    view->server = server;
    view->xdg_surface = xdg_surface;
    xdg_surface->data = view;
    // NO workspace_id in C - C++ owns this
    // NO mapped in C - C++ owns this

    // Use global workspace tree for this workspace
    struct wlr_scene_tree *parent = &server->scene->tree;  // Default to root
    if (server->active_workspace < HAVEL_WORKSPACE_COUNT) {
        parent = server->workspaces[server->active_workspace];
    }
    LOG_INFO("[XDG] Using parent=%p (workspace %d tree)", (void*)parent, server->active_workspace);

    // CRITICAL: Add listeners BEFORE creating scene surface
    // This ensures we don't miss the map event
    LOG_INFO("[XDG] Adding map listener to surface %p", (void*)xdg_surface->surface);
    view->map.notify = xdg_view_handle_map;
    wl_signal_add(&xdg_surface->surface->events.map, &view->map);

    LOG_INFO("[XDG] Adding unmap listener");
    view->unmap.notify = xdg_view_handle_unmap;
    wl_signal_add(&xdg_surface->surface->events.unmap, &view->unmap);

    LOG_INFO("[XDG] Adding destroy listener");
    view->destroy.notify = xdg_view_handle_destroy;
    wl_signal_add(&xdg_surface->events.destroy, &view->destroy);

    LOG_INFO("[XDG] Adding toplevel destroy listener (fires before surface destroy)");
    view->toplevel_destroy.notify = xdg_view_handle_toplevel_destroy;
    wl_signal_add(&xdg_surface->toplevel->events.destroy, &view->toplevel_destroy);

    // Add commit listener - will send configure after first client commit
    LOG_INFO("[XDG] Adding commit listener (will send configure after first commit)");
    view->surface_commit.notify = xdg_surface_handle_commit;
    wl_signal_add(&xdg_surface->surface->events.commit, &view->surface_commit);

    // Add app_id and title listeners - these fire when client sets window metadata
    LOG_INFO("[XDG] Adding set_app_id listener");
    view->set_app_id.notify = xdg_handle_app_id;
    wl_signal_add(&toplevel->events.set_app_id, &view->set_app_id);

    LOG_INFO("[XDG] Adding set_title listener");
    view->set_title.notify = xdg_handle_title;
    wl_signal_add(&toplevel->events.set_title, &view->set_title);
    
    // Add move/resize request listeners - THIS IS WHY WINDOWS CAN'T MOVE!
    LOG_INFO("[XDG] Adding move request listener");
    view->request_move.notify = xdg_handle_request_move;
    wl_signal_add(&toplevel->events.request_move, &view->request_move);
    
    LOG_INFO("[XDG] Adding resize request listener");
    view->request_resize.notify = xdg_handle_request_resize;
    wl_signal_add(&toplevel->events.request_resize, &view->request_resize);
    
    LOG_INFO("[XDG] Adding minimize request listener");
    view->request_minimize.notify = xdg_handle_request_minimize;
    wl_signal_add(&toplevel->events.request_minimize, &view->request_minimize);
    
    LOG_INFO("[XDG] Adding maximize request listener");
    view->request_maximize.notify = xdg_handle_request_maximize;
    wl_signal_add(&toplevel->events.request_maximize, &view->request_maximize);
    
    LOG_INFO("[XDG] Adding fullscreen request listener");
    view->request_fullscreen.notify = xdg_handle_request_fullscreen;
    wl_signal_add(&toplevel->events.request_fullscreen, &view->request_fullscreen);

    // NOW create scene surface attached to workspace tree (SINGLE CALL)
    LOG_INFO("[XDG] Calling wlr_scene_xdg_surface_create (parent=%p)...", (void*)parent);
    view->scene_tree = wlr_scene_xdg_surface_create(parent, xdg_surface);
    if (!view->scene_tree) {
        LOG_ERROR("[XDG] wlr_scene_xdg_surface_create returned NULL!");
        return;
    }
    LOG_INFO("[XDG] scene_tree created: %p, node.enabled=%d", 
             (void*)view->scene_tree, view->scene_tree->node.enabled);

    // DO NOT call wlr_xdg_toplevel_set_size here!
    // surface->initialized is false at this point - will crash!
    // Size/activation must be set AFTER first commit (handled by commit listener).

    // Get window metadata from XDG toplevel
    const char* appId = NULL;
    const char* title = NULL;
    if (xdg_surface->toplevel) {
        appId = xdg_surface->toplevel->app_id ? xdg_surface->toplevel->app_id : "";
        title = xdg_surface->toplevel->title ? xdg_surface->toplevel->title : "";
    }

    // Notify C++ layer - it creates the View object and owns all state
    // A Wayland surface has no X11 class or role: the app id and the
    // title carry its identity.
    view->cpp_view = havel_cpp_on_xdg_surface_new(server->cpp_server, view, server->active_workspace, appId, title, "", "");

    // Create scene graph view
    view->scene_graph_view = NULL;
    if (server->cpp_server) {
        Scene* scene_graph = (Scene*)havel_cpp_get_scene_graph((struct havel_cpp_server*)server->cpp_server);
        if (scene_graph) {
            // Get active workspace from scene graph
            SceneOutput* output = scene_output_get_primary(scene_graph);
            if (output && server->active_workspace < SCENE_MAX_WORKSPACES) {
                SceneWorkspace* ws = scene_workspace_get(output, server->active_workspace);
                if (ws) {
                    // Create scene graph view
                    view->scene_graph_view = scene_view_create(ws, xdg_surface);
                    LOG_INFO("[Scene] Created scene graph view %p for XDG surface %p",
                             view->scene_graph_view, (void*)xdg_surface);
                }
            }
        }
    }

    LOG_INFO("[XDG] View setup complete for %p (cpp_view=%p, scene_graph_view=%p, parent=%p, appId=%s, title=%s)",
             (void*)view, view->cpp_view, view->scene_graph_view, (void*)parent, appId ? appId : "unknown", title ? title : "unknown");
}

static void server_new_xdg_surface(struct wl_listener *listener, void *data) {
    // Don't handle new_surface - wait for new_toplevel event instead
    // This ensures the role is already assigned
    (void)listener;
    (void)data;
}

// ============================================================================
// XWayland View Handlers
// ============================================================================

// X-surface title/class changes: propagate into the C++ View and the
// window model, same as the XDG set_title/set_app_id handlers. Without
// these, an X client renaming its window left the taskbar, switcher and
// get_windows stuck with the creation-time title.
static void xwayland_handle_title(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, set_title);
    (void)data;
    if (!view || !view->cpp_view) return;
    const char *title = view->xsurface ? view->xsurface->title : NULL;
    LOG_INFO("[XWayland] Title set: %s", title ? title : "(null)");
    if (title && view->server && view->server->cpp_server) {
        havel_cpp_on_view_title_changed(view->server->cpp_server, view->cpp_view, title);
    }
}

static void xwayland_handle_class(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, set_class);
    (void)data;
    if (!view || !view->cpp_view) return;
    const char *class_name = view->xsurface ? view->xsurface->class : NULL;
    const char *role_name = view->xsurface ? view->xsurface->role : NULL;
    LOG_INFO("[XWayland] Class set: %s", class_name ? class_name : "(null)");
    // The class and the role are what the window rules match on; the
    // class also plays the app-id role.
    if (view->server && view->server->cpp_server) {
        havel_cpp_on_view_class_changed(view->server->cpp_server, view->cpp_view,
                                        class_name ? class_name : "",
                                        role_name ? role_name : "");
    }
}

static void xwayland_handle_role(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, set_role);
    (void)data;
    if (!view || !view->cpp_view) return;
    const char *class_name = view->xsurface ? view->xsurface->class : NULL;
    const char *role_name = view->xsurface ? view->xsurface->role : NULL;
    LOG_INFO("[XWayland] Role set: %s", role_name ? role_name : "(null)");
    if (view->server && view->server->cpp_server) {
        havel_cpp_on_view_class_changed(view->server->cpp_server, view->cpp_view,
                                        class_name ? class_name : "",
                                        role_name ? role_name : "");
    }
}

// Client-initiated fullscreen: forward through the same API the IPC
// path uses so the X window and the scene node agree.
static void xwayland_handle_request_fullscreen(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, request_fullscreen);
    (void)data;
    if (!view || !view->xsurface) return;
    LOG_INFO("[XWayland] Fullscreen request for %p", (void*)view);
    wlr_xwayland_surface_set_fullscreen(view->xsurface, view->xsurface->fullscreen);
}

// Client-initiated maximize: X has no server-side maximized state, so
// honor it with a full-output configure (the client keeps its restore
// geometry), same contract as the XDG maximize handler.
static void xwayland_handle_request_maximize(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, request_maximize);
    (void)data;
    if (!view || !view->xsurface) return;
    LOG_INFO("[XWayland] Maximize request for %p", (void*)view);
    struct havel_output *output = NULL;
    if (!wl_list_empty(&view->server->outputs)) {
        struct wl_list *next = view->server->outputs.next;
        output = wl_container_of(next, output, link);
    }
    if (output && output->output) {
        wlr_xwayland_surface_configure(view->xsurface, view->xsurface->x,
                                       view->xsurface->y,
                                       output->output->width,
                                       output->output->height);
    }
}

// _NET_ACTIVE_WINDOW: focus + raise, mirroring the click path.
static void xwayland_handle_request_activate(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, request_activate);
    (void)data;
    if (!view || !view->xsurface || !view->scene_tree) return;
    LOG_INFO("[XWayland] Activate request for %p", (void*)view);
    wlr_xwayland_surface_activate(view->xsurface, true);
    wlr_scene_node_raise_to_top(&view->scene_tree->node);
}

static void xwayland_surface_handle_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_xwayland_view *view = wl_container_of(listener, view, surface_commit);
    if (!view->cpp_view || !view->scene_tree || !view->xsurface) return;
    havel_cpp_on_view_geometry(view->server->cpp_server, view->cpp_view,
                               view->scene_tree->node.x, view->scene_tree->node.y,
                               view->xsurface->width, view->xsurface->height);
}

static void xwayland_link_commit(struct havel_xwayland_view *view) {
    if (view->surface_commit_linked || !view->xsurface || !view->xsurface->surface) return;
    view->surface_commit.notify = xwayland_surface_handle_commit;
    wl_signal_add(&view->xsurface->surface->events.commit, &view->surface_commit);
    view->surface_commit_linked = true;
    // Seed the model from the already-associated surface; later commits
    // keep it synchronized without reconfiguring the client.
    xwayland_surface_handle_commit(&view->surface_commit, NULL);
}

static void xwayland_unlink_commit(struct havel_xwayland_view *view) {
    if (!view->surface_commit_linked) return;
    wl_list_remove(&view->surface_commit.link);
    view->surface_commit_linked = false;
}

static void xwayland_view_handle_destroy(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, destroy);

    LOG_INFO("[XWayland] DESTROY: %p (cpp_view=%p)", (void*)view, view->cpp_view);

    // CRITICAL: Save pointers BEFORE clearing
    struct havel_wlr_server *server = view->server;
    void *cpp_view = view->cpp_view;
    
    // CRITICAL: Clear cpp_view pointer FIRST to prevent C++ from accessing freed memory
    view->cpp_view = NULL;
    
    wl_list_remove(&view->destroy.link);
    wl_list_remove(&view->associate.link);
    wl_list_remove(&view->dissociate.link);
    wl_list_remove(&view->request_configure.link);
    wl_list_remove(&view->set_title.link);
    wl_list_remove(&view->set_class.link);
    wl_list_remove(&view->set_role.link);
    wl_list_remove(&view->request_fullscreen.link);
    wl_list_remove(&view->request_maximize.link);
    wl_list_remove(&view->request_activate.link);
    xwayland_unlink_commit(view);

    // Notify C++ layer - C++ destroys View object
    // DO NOT access view-> members after this point!
    if (cpp_view && server) {
        havel_cpp_on_view_destroyed(server->cpp_server, cpp_view);
    }

    // Destroy scene graph view (C owns this, not C++)
    if (view->scene_graph_view) {
        scene_view_destroy((SceneView*)view->scene_graph_view);
        view->scene_graph_view = NULL;
        LOG_INFO("[Scene] Scene graph view destroyed");
    }

    free(view);
}

static void xwayland_view_handle_associate(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, associate);
    (void)data;

    // The listeners stay registered for the window's whole life: an X
    // window can dissociate and re-associate repeatedly.
    if (view->scene_surface_created) {
        return;
    }
    LOG_INFO("[XWayland] surface associated: binding scene surface");
    if (view->scene_tree && view->xsurface && view->xsurface->surface) {
        wlr_scene_surface_create(view->scene_tree, view->xsurface->surface);
        view->scene_surface_created = true;
        xwayland_link_commit(view);
        if (view->opacity != 1.0f) view_apply_opacity(view->scene_tree, view->opacity);

        // There is no xwayland events.map: surfaces are always mapped
        // while they exist; the C++ layer is told now (spawn offset,
        // focus, thumbnail).
        if (view->cpp_view) {
            havel_cpp_on_view_mapped(view->server->cpp_server, view->cpp_view);
        }
    } else {
        LOG_WARN("[XWayland] associate fired without a usable surface");
    }
}

static void xwayland_view_handle_dissociate(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, dissociate);
    (void)data;
    LOG_INFO("[XWayland] surface dissociated (scene surface dies with it)");
    xwayland_unlink_commit(view);
    // The wlr_scene_surface created on the old wl_surface is destroyed
    // with it by wlroots. associate will fire again if the window
    // re-binds (the associate listener stays registered).
    view->scene_surface_created = false;
}

static void xwayland_view_handle_configure(struct wl_listener *listener, void *data) {
    struct havel_xwayland_view *view = wl_container_of(listener, view, request_configure);
    struct wlr_xwayland_surface_configure_event *event = data;

    // Cascade override: clients that set their own position (x,
    // otherwise 0) cannot fight the spawn cascade after map. The
    // compositor's stacked spawn offset wins for these xwayland
    // windows; the client-configured size (w,h) still applies.
    if (view->pending_cascade_x >= 0) {
        int cx = view->pending_cascade_x;
        int cy = view->pending_cascade_y;
        wlr_scene_node_set_position(&view->scene_tree->node, cx, cy);
        wlr_xwayland_surface_configure(view->xsurface, cx, cy,
                                       event->width > 0 ? event->width : view->xsurface->width,
                                       event->height > 0 ? event->height : view->xsurface->height);
        LOG_INFO("[XWayland] re-applying cascade %d,%d over client (%d,%d)",
                 cx, cy, event->x, event->y);
        return;
    }
    // No cascade pending: honour the client's own request verbatim.
    wlr_xwayland_surface_configure(view->xsurface, event->x, event->y,
                                   event->width, event->height);
}

static void server_new_xwayland_surface(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, new_xwayland_surface);
    struct wlr_xwayland_surface *xsurface = data;

    if (xsurface->override_redirect) {
        return;
    }

    struct havel_xwayland_view *view = calloc(1, sizeof(*view));
    view->kind = HAVEL_VIEW_XWAYLAND;
    view->server = server;
    view->xsurface = xsurface;
    view->opacity = 1.0f;
    xsurface->data = view;
    // NO workspace_id in C - C++ owns this
    
    // Create scene tree first. The wl_surface is not valid yet on every
    // path - X windows bind theirs with the associate event (see the
    // associate/dissociate listeners above). The scene surface is
    // created either now (already associated) or on associate.
    view->scene_tree = wlr_scene_tree_create(&server->scene->tree);
    if (xsurface->surface) {
        wlr_scene_surface_create(view->scene_tree, xsurface->surface);
        view->scene_surface_created = true;
        xwayland_link_commit(view);
    }
    // Both lifecycle listeners register unconditionally: the associate
    // handler is guarded by scene_surface_created (no double-create),
    // and always linking keeps the destroy path's wl_list_remove safe.
    view->associate.notify = xwayland_view_handle_associate;
    wl_signal_add(&xsurface->events.associate, &view->associate);
    view->dissociate.notify = xwayland_view_handle_dissociate;
    wl_signal_add(&xsurface->events.dissociate, &view->dissociate);
    view->request_configure.notify = xwayland_view_handle_configure;
    wl_signal_add(&xsurface->events.request_configure, &view->request_configure);
    view->pending_cascade_x = -1;
    view->pending_cascade_y = -1;

    // The X-side twins of the XDG listeners: title/class changes and
    // client-initiated fullscreen/maximize/activate. Without these the
    // window model never heard about X renames and X clients could not
    // fullscreen themselves.
    view->set_title.notify = xwayland_handle_title;
    wl_signal_add(&xsurface->events.set_title, &view->set_title);
    view->set_class.notify = xwayland_handle_class;
    wl_signal_add(&xsurface->events.set_class, &view->set_class);
    view->set_role.notify = xwayland_handle_role;
    wl_signal_add(&xsurface->events.set_role, &view->set_role);
    view->request_fullscreen.notify = xwayland_handle_request_fullscreen;
    wl_signal_add(&xsurface->events.request_fullscreen, &view->request_fullscreen);
    view->request_maximize.notify = xwayland_handle_request_maximize;
    wl_signal_add(&xsurface->events.request_maximize, &view->request_maximize);
    view->request_activate.notify = xwayland_handle_request_activate;
    wl_signal_add(&xsurface->events.request_activate, &view->request_activate);

    // Apply geometry: only when the X client requested a specific
    // position (not 0,0 and not the -1 sentinel). The cascade spawn
    // positions the scene node later; a client that asks for (40,40)
    // must not overwrite it on every map (observed live: five xred
    // windows all rendered at (40,40) - the fixed stacking cascade
    // offsets were all clobbered by this unconditional call).
    bool has_position = (xsurface->x != 0 || xsurface->y != 0) &&
                        (xsurface->x != -1 && xsurface->y != -1);
    bool position_valid = false;
    if (has_position) {
        struct wlr_output *wlr_out = wlr_output_layout_output_at(server->output_layout,
                                                               xsurface->x, xsurface->y);
        position_valid = (wlr_out != NULL);
        if (position_valid) {
            xwayland_view_set_position(view, xsurface->x, xsurface->y);
        }
    }

    // Get window metadata from XWayland surface
    const char* appId = xsurface->class ? xsurface->class : "";
    const char* title = xsurface->title ? xsurface->title : "";
    // The X11 class and role: the window rules match on them.
    const char* cls = xsurface->class ? xsurface->class : "";
    const char* role = xsurface->role ? xsurface->role : "";

    // Notify C++ layer - it creates the View object and owns all state
    view->cpp_view = havel_cpp_on_xdg_surface_new(server->cpp_server, view, server->active_workspace, appId, title, cls, role);

    // Create scene graph view
    view->scene_graph_view = NULL;
    if (server->cpp_server) {
        Scene* scene_graph = (Scene*)havel_cpp_get_scene_graph((struct havel_cpp_server*)server->cpp_server);
        if (scene_graph) {
            SceneOutput* output = scene_output_get_primary(scene_graph);
            if (output && server->active_workspace < SCENE_MAX_WORKSPACES) {
                SceneWorkspace* ws = scene_workspace_get(output, server->active_workspace);
                if (ws) {
                    view->scene_graph_view = scene_view_create_xwayland(ws, xsurface);
                    LOG_INFO("[Scene] Created scene graph view %p for XWayland surface %p",
                             view->scene_graph_view, (void*)xsurface);
                }
            }
        }
    }

    view->destroy.notify = xwayland_view_handle_destroy;
    wl_signal_add(&xsurface->events.destroy, &view->destroy);

    LOG_INFO("[XWayland] View setup complete for %p (cpp_view=%p, scene_graph_view=%p, appId=%s, title=%s)",
             (void*)view, view->cpp_view, view->scene_graph_view, appId, title);
}

// ============================================================================
// Layer-Shell v1 Handlers (for waybar, notifications, etc.)
// ============================================================================

struct havel_layer_surface {
    struct wlr_scene_layer_surface_v1 *scene_layer_surface;
    struct wlr_scene_tree *scene_tree;
    struct havel_wlr_server *server;
    struct wlr_output *output;

    struct wl_listener destroy;
    struct wl_listener map;
    struct wl_listener unmap;
    // First-commit hook: the initial configure goes out on the layer
    // surface's first commit (see layer_surface_handle_commit) - at
    // new-surface time wlroots asserts surface->initialized is still
    // false, and map only fires after the client got its configure.
    struct wl_listener commit;
    bool configured;
    struct wl_list link;  // server->layer_surfaces (usable-area recompute)
};

// First commit: the layer surface has its initial state (anchors,
// desired size, exclusive zone) and wlroots has it `initialized` - the
// earliest legal moment for wlr_layer_surface_v1_configure. Waybar
// blocks on this configure before attaching its buffer (observed:
// "Timed out waiting for initial .configure" - surface torn down, no
// bar) and configuring any earlier trips the initialized assert (that
// crash was observed live too).
// Recompute the usable area (output minus every mapped layer surface's
// exclusive zone) and push it to the C++ workspaces via
// havel_cpp_set_output_geometry - that export existed but was never
// called, so C++ placement/maximize ran on an empty rect. Called on
// output enable and on layer map/unmap/destroy; waybar's top bar
// (exclusive zone 30) moves the usable area origin below the bar.
static void update_usable_area(struct havel_wlr_server *server) {
    struct havel_output *output = NULL;
    if (!wl_list_empty(&server->outputs)) {
        output = wl_container_of(server->outputs.next, output, link);
    }
    if (!output || !output->output || !output->enable_ok) return;

    struct wlr_box full_area = {0, 0, output->output->width, output->output->height};
    struct wlr_box usable_area = full_area;

    // Layer order matters: bottom layers consume usable area first
    // (exactly what wlr_scene_layer_surface_v1_configure computes).
    struct havel_layer_surface *lsurface;
    wl_list_for_each(lsurface, &server->layer_surfaces, link) {
        if (!lsurface->output || !lsurface->scene_layer_surface) continue;
        if (!lsurface->scene_layer_surface->layer_surface->surface->mapped) continue;
        wlr_scene_layer_surface_v1_configure(
            lsurface->scene_layer_surface, &full_area, &usable_area);
    }

    for (int ws = 0; ws < HAVEL_WORKSPACE_COUNT; ws++) {
        havel_cpp_set_output_geometry(server->cpp_server, ws,
                                      usable_area.x, usable_area.y,
                                      usable_area.width, usable_area.height);
    }
    LOG_INFO("[LayerShell] usable area now %dx%d+%d+%d",
             usable_area.width, usable_area.height,
             usable_area.x, usable_area.y);
}

static void layer_surface_handle_commit(struct wl_listener *listener, void *data) {
    struct havel_layer_surface *lsurface = wl_container_of(listener, lsurface, commit);
    (void)data;
    if (lsurface->configured || !lsurface->output) return;
    lsurface->configured = true;
    wl_list_remove(&lsurface->commit.link);

    struct wlr_output *output = lsurface->output;
    struct wlr_box full_area = {0, 0, output->width, output->height};
    struct wlr_box usable_area = {0, 0, output->width, output->height};
    wlr_scene_layer_surface_v1_configure(
        lsurface->scene_layer_surface, &full_area, &usable_area);
    LOG_INFO("[LayerShell] initial configure sent on first commit (%dx%d)",
             full_area.width, full_area.height);
}

static void layer_surface_handle_destroy(struct wl_listener *listener, void *data) {
    struct havel_layer_surface *lsurface = wl_container_of(listener, lsurface, destroy);

    LOG_INFO("[LayerShell] Surface destroyed");

    wl_list_remove(&lsurface->destroy.link);
    wl_list_remove(&lsurface->map.link);
    wl_list_remove(&lsurface->unmap.link);
    if (!lsurface->configured) {
        wl_list_remove(&lsurface->commit.link);
    }
    wl_list_remove(&lsurface->link);

    if (lsurface->scene_tree) {
        wlr_scene_node_destroy(&lsurface->scene_tree->node);
    }

    update_usable_area(lsurface->server);
    free(lsurface);
}

static void layer_surface_handle_map(struct wl_listener *listener, void *data) {
    struct havel_layer_surface *lsurface = wl_container_of(listener, lsurface, map);
    struct wlr_output *output = lsurface->output;

    LOG_INFO("[LayerShell] Surface mapped: namespace=%s, layer=%d",
             lsurface->scene_layer_surface->layer_surface->namespace,
             lsurface->scene_layer_surface->layer_surface->current.layer);

    // Recompute the usable area with this surface's exclusive zone -
    // also configures the surface within the fresh arrangement.
    update_usable_area(lsurface->server);

    // Raise to top when mapped
    wlr_scene_node_raise_to_top(&lsurface->scene_tree->node);
}

static void layer_surface_handle_unmap(struct wl_listener *listener, void *data) {
    struct havel_layer_surface *lsurface = wl_container_of(listener, lsurface, unmap);

    LOG_INFO("[LayerShell] Surface unmapped");
    // Its exclusive zone no longer applies.
    update_usable_area(lsurface->server);
}

static void server_new_layer_surface(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1 *layer_surface = data;

    LOG_INFO("[LayerShell] New surface: namespace=%s", layer_surface->namespace);

    // Create layer surface wrapper
    struct havel_layer_surface *lsurface = calloc(1, sizeof(*lsurface));
    lsurface->server = server;

    // If no output assigned, use primary output
    struct wlr_output *output = layer_surface->output;
    if (!output && !wl_list_empty(&server->outputs)) {
        struct havel_output *havel_out = wl_container_of(server->outputs.next, havel_out, link);
        output = havel_out->output;
        layer_surface->output = output;  // Assign output to layer surface
    }
    lsurface->output = output;

    // Create scene tree for this layer surface
    lsurface->scene_tree = wlr_scene_tree_create(&server->scene->tree);

    // Create scene layer surface - this handles all the layer-shell protocol details
    lsurface->scene_layer_surface = wlr_scene_layer_surface_v1_create(
        lsurface->scene_tree, layer_surface);

    if (!lsurface->scene_layer_surface) {
        LOG_ERROR("[LayerShell] Failed to create scene layer surface");
        wlr_scene_node_destroy(&lsurface->scene_tree->node);
        free(lsurface);
        return;
    }

    // Initial configure on the surface's FIRST COMMIT - not here: at
    // new-surface time wlroots asserts the surface is not yet
    // `initialized` (the assert crash was observed live).
    lsurface->commit.notify = layer_surface_handle_commit;
    wl_signal_add(&layer_surface->surface->events.commit, &lsurface->commit);
    wl_list_insert(&server->layer_surfaces, &lsurface->link);

    // Add listeners
    lsurface->destroy.notify = layer_surface_handle_destroy;
    wl_signal_add(&layer_surface->events.destroy, &lsurface->destroy);

    lsurface->map.notify = layer_surface_handle_map;
    wl_signal_add(&layer_surface->surface->events.map, &lsurface->map);

    lsurface->unmap.notify = layer_surface_handle_unmap;
    wl_signal_add(&layer_surface->surface->events.unmap, &lsurface->unmap);

    // Raise to top
    wlr_scene_node_raise_to_top(&lsurface->scene_tree->node);

    LOG_INFO("[LayerShell] Surface setup complete: %p (output=%s)",
             (void*)lsurface, output ? output->name : "none");
}

// ============================================================================
// ext-image-copy-capture v1 (portal / panel screen capture)
// ============================================================================
// A capture session delivers a wlr_buffer per presented frame. The
// portal helper (havel-portal) drives this over Wayland; the pixels are
// read out of the buffer with the CPU data-pointer accessor (the same
// path the zoom magnifier uses), copied into a malloc'd block, and
// handed to the registered capture callback.
struct havel_capture_session {
    struct havel_wlr_server *server;  // for the C++ frame sink
    struct wlr_ext_image_copy_capture_session_v1 *session;
    struct wlr_ext_image_capture_source_v1 *source;  // frame signal owner
    struct wl_listener frame;
    struct wl_listener destroy;
};

static void capture_session_handle_destroy(struct wl_listener *listener, void *data);

static void capture_session_handle_frame(struct wl_listener *listener, void *data) {
    (void)data;  // source frame event: the damage region, unused here
    struct havel_capture_session *cs = wl_container_of(listener, cs, frame);
    struct wlr_ext_image_copy_capture_session_v1 *session = cs->session;
    if (!session || !session->frame || !session->frame->buffer) {
        // Session started but no frame captured yet (or already drained):
        // nothing to forward.
        return;
    }
    struct wlr_ext_image_copy_capture_frame_v1 *frame = session->frame;
    struct wlr_buffer *buf = frame->buffer;
    void *pixels = NULL;
    uint32_t format = 0;
    size_t stride = 0;
    if (wlr_buffer_begin_data_ptr_access(buf, WLR_BUFFER_DATA_PTR_ACCESS_READ,
                                         &pixels, &format, &stride)) {
        if ((format == DRM_FORMAT_ARGB8888 || format == DRM_FORMAT_XRGB8888) &&
            pixels && buf->width > 0 && buf->height > 0 &&
            stride >= (size_t)buf->width * 4) {
            uint32_t *out = malloc((size_t)buf->width * buf->height * 4);
            if (out) {
                for (int y = 0; y < buf->height; y++) {
                    memcpy(out + (size_t)y * buf->width,
                           (uint8_t *)pixels + (size_t)y * stride,
                           (size_t)buf->width * 4);
                }
                havel_cpp_portal_frame(cs->server->cpp_server, out, buf->width, buf->height);
            }
        }
        wlr_buffer_end_data_ptr_access(buf);
    }
    // Report the frame as delivered; the capture protocol destroys the
    // frame object on ready.
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    wlr_ext_image_copy_capture_frame_v1_ready(frame, WL_OUTPUT_TRANSFORM_NORMAL, &ts);
}

static void server_new_capture_session(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, new_capture_session);
    struct wlr_ext_image_copy_capture_session_v1 *session = data;
    LOG_INFO("[ScreenCapture] New capture session (source=%p)", (void *)session->source);

    struct havel_capture_session *cs = calloc(1, sizeof(*cs));
    if (!cs) return;
    cs->server = server;
    cs->session = session;
    // Frames arrive on the SOURCE (the session references a source; the
    // source's events.frame fires when a new frame is available). The
    // session carries the pending frame object in session->frame.
    cs->source = session->source;
    cs->frame.notify = capture_session_handle_frame;
    wl_signal_add(&session->source->events.frame, &cs->frame);

    // A capture needs a FRESH output frame; with a static desktop there
    // is no damage and the source never emits one, so the client's first
    // capture would wait forever (observed: the first capture after a
    // quiet boot timed out, later ones succeeded on the damage the
    // earlier attempts caused). Nudge every output to render.
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->output) wlr_output_schedule_frame(output->output);
    }
    // The session's lifetime is owned by the client: free the wrapper
    // when the protocol object goes away.
    cs->destroy.notify = capture_session_handle_destroy;
    wl_signal_add(&session->events.destroy, &cs->destroy);
}

static void capture_session_handle_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct havel_capture_session *cs = wl_container_of(listener, cs, destroy);
    wl_list_remove(&cs->frame.link);
    wl_list_remove(&cs->destroy.link);
    free(cs);
}

// ============================================================================
// Pointer Constraint Handlers (for games)
// ============================================================================

static void handle_pointer_constraint(struct wl_listener *listener, void *data) {
    struct wlr_pointer_constraint_v1 *constraint = data;
    LOG_INFO("[PointerConstraint] New constraint: type=%d", constraint->type);

    // wlroots handles the constraint automatically
    // We just need to create it, wlroots does the rest
}

// ============================================================================
// Selection (clipboard) handlers
// ============================================================================
// A clipboard manager talks to zwlr_data_control_manager_v1, which forwards
// its set_selection request here as a seat event. wlroots' data-control
// layer installs the source itself; the seat only needs to accept it -
// which wlroots does in its own seat handler. Ours exists to log it and
// keep the request alive long enough for the source to be handed over
// (the default wlroots behaviour when NO listener is registered is to
// drop the source on the floor, which left the clipboard empty to every
// client - the reason clipboard managers silently failed here).
static void seat_request_set_selection(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, request_set_selection);
    struct wlr_seat_request_set_selection_event *event = data;
    if (!server || !server->seat || !event || !event->source) return;
    // This call is REQUIRED: without it neither setter nor reader works
    // (both exits non-zero, observed). It installs the source and feeds
    // set_selection. The remaining gap is on the device side - the offer
    // reaches the client but the source's send is never requested
    // (strace: zero pipe syscalls on the setter).
    wlr_seat_set_selection(server->seat, event->source, event->serial);
    LOG_DEBUG("[Clipboard] selection set via seat request (serial %u)",
              event->serial);
}

static void seat_request_set_primary_selection(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, request_set_primary_selection);
    struct wlr_seat_request_set_primary_selection_event *event = data;
    if (!server || !server->seat || !event || !event->source) return;
    wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
    LOG_DEBUG("[Clipboard] primary selection set via seat request (serial %u)",
              event->serial);
}

// ============================================================================
// Output Handlers
// ============================================================================

static bool copy_screenshot_pixels(struct wlr_buffer *buf, uint32_t **out_pixels,
                                   int *out_w, int *out_h, const char **error) {
    if (!buf || buf->width <= 0 || buf->height <= 0 ||
        (size_t)buf->width > SIZE_MAX / 4 / (size_t)buf->height) {
        *error = "invalid screenshot buffer dimensions";
        return false;
    }

    void *data = NULL;
    uint32_t format = 0;
    size_t stride = 0;
    if (!wlr_buffer_begin_data_ptr_access(buf, WLR_BUFFER_DATA_PTR_ACCESS_READ,
                                          &data, &format, &stride)) {
        *error = "screenshot buffer is not CPU-readable";
        return false;
    }

    bool ok = false;
    if ((format == DRM_FORMAT_ARGB8888 || format == DRM_FORMAT_XRGB8888) &&
        data && stride >= (size_t)buf->width * 4) {
        uint32_t *pixels = malloc((size_t)buf->width * buf->height * 4);
        if (pixels) {
            for (int y = 0; y < buf->height; y++) {
                const uint8_t *src = (const uint8_t *)data + (size_t)y * stride;
                uint8_t *dst = (uint8_t *)pixels + (size_t)y * buf->width * 4;
                for (int x = 0; x < buf->width; x++) {
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = format == DRM_FORMAT_ARGB8888
                                         ? src[x * 4 + 3] : 255;
                }
            }
            *out_pixels = pixels;
            *out_w = buf->width;
            *out_h = buf->height;
            ok = true;
        } else {
            *error = "unable to allocate screenshot pixel buffer";
        }
    } else {
        *error = "unsupported screenshot pixel format";
    }

    wlr_buffer_end_data_ptr_access(buf);
    return ok;
}

static void output_frame(struct wl_listener *listener, void *data) {
    struct havel_output *output = wl_container_of(listener, output, frame);
    struct havel_wlr_server *server = output->server;

    // Keep the overlay layer on top of everything. wlroots appends new
    // scene nodes (client surfaces, layer-shell surfaces) at the top,
    // so an overlay that was raised once at init ends up underneath
    // every window mapped afterwards - observed live: the Alt-Tab grid
    // was drawn but clients painted over it.
    if (server->overlay_layer) {
        wlr_scene_node_raise_to_top(&server->overlay_layer->node);
    }
    
    // Update workspace switch animation
    if (g_workspace_anim.animating) {
        uint64_t elapsed = get_monotonic_time_ms() - g_workspace_anim.start_time;
        float progress = (float)elapsed / (float)g_workspace_anim.duration_ms;
        
        if (progress >= 1.0f) {
            // Animation complete
            g_workspace_anim.animating = false;
            wlr_scene_node_set_enabled(&server->workspaces[g_workspace_anim.from_workspace]->node, false);
            LOG_INFO("[WORKSPACE] Workspace switch animation complete");
        } else {
            // Update opacity based on progress (ease-out cubic)
            float ease = 1.0f - (1.0f - progress) * (1.0f - progress) * (1.0f - progress);
            
            // New workspace fades in, old workspace fades out
            // Note: wlroots scene graph doesn't support per-node opacity directly
            // For now, just switch at the end of animation
            // Full implementation would require custom rendering
        }
    }
    
    // Frame timing for performance metrics
    static uint64_t lastFrameTime = 0;
    static uint32_t frameCount = 0;
    static float fps = 0.0f;
    
    uint64_t now = get_monotonic_time_ms();
    if (lastFrameTime > 0) {
        frameCount++;
        if (now - lastFrameTime >= 1000) {  // Update FPS every second
            fps = (float)frameCount * 1000.0f / (float)(now - lastFrameTime);
            frameCount = 0;
            lastFrameTime = now;
        }
    } else {
        lastFrameTime = now;
    }
    
    // Store FPS for stats API
    server->current_fps = fps;
    server->frame_count++;

    // Frame heartbeat: first frame and every 600th after (~10s at 60fps)
    static int frame_count = 0;
    frame_count++;
    if (frame_count == 1 || frame_count % 600 == 0) {
        LOG_INFO("[FRAME] Frame #%d on %s (enabled=%d, scene_output=%p, FPS=%.1f)",
                 frame_count, output->output->name,
                 output->output->enabled, output->scene_output, fps);
    }

    // Per-frame logging disabled to prevent log spam (60fps = 3600 lines/min)
    // Enable temporarily for debugging specific issues
    // LOG_INFO("[FRAME] %s: >>> START", output->output->name);

    // Update animations before rendering
    havel_cpp_update_animations(server->cpp_server);
    
    // Process IPC events for external tool communication
    havel_cpp_process_ipc_events(server->cpp_server);

    // Dispatch frame event to plugins (via C++ server) with actual output dimensions
    havel_cpp_dispatch_output_frame(server->cpp_server, output->output, output->scene_output,
                                     output->output->width, output->output->height, output->output->refresh);

    // Get background color from wallpaper plugin
    float bgR, bgG, bgB;
    havel_cpp_get_background_color(server->cpp_server, &bgR, &bgG, &bgB);
    // wlroots 0.20 has no scene background-color API (that arrived in
    // 0.21). The scene's first-child rect (created at server init)
    // renders the wallpaper color behind everything. The old TODO here
    // dropped the color entirely - the desktop rendered black.
    // The rect tracks the WHOLE layout box (not one output's mode): a
    // monitor rule that moves an output extends the layout, and a
    // mode-sized rect at (0,0) left the moved output black (observed).
    if (server->bg_rect) {
        struct wlr_box layout_box = {0};
        wlr_output_layout_get_box(server->output_layout, NULL, &layout_box);
        float bg[4] = { bgR, bgG, bgB, 1.0f };
        bool color_changed = memcmp(server->bg_rect->color, bg, sizeof bg) != 0;
        bool size_changed = server->bg_rect->width != layout_box.width ||
                            server->bg_rect->height != layout_box.height;
        bool pos_changed = server->bg_rect->node.x != layout_box.x ||
                           server->bg_rect->node.y != layout_box.y;
        if (color_changed) {
            memcpy(server->bg_rect->color, bg, sizeof bg);
        }
        if (size_changed) {
            wlr_scene_rect_set_size(server->bg_rect,
                                    layout_box.width, layout_box.height);
        }
        if (pos_changed) {
            wlr_scene_node_set_position(&server->bg_rect->node,
                                        layout_box.x, layout_box.y);
        }
        if (color_changed || size_changed || pos_changed) {
            // Scene commits only redraw damaged regions: toggling the
            // node damages the rect's area so the new color lands.
            wlr_scene_node_set_enabled(&server->bg_rect->node, false);
            wlr_scene_node_set_enabled(&server->bg_rect->node, true);
        }
    }

    // Commit scene output using wlroots 0.20 API with cursor-centered zoom
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    bool frame_committed = false;

    // Output index for the zoom/lens paths (list order matches what
    // havel_wlr_set_zoom_for_output and the C++ side address).
    int output_index = 0;
    {
        struct havel_output *o;
        wl_list_for_each(o, &server->outputs, link) {
            if (o == output) break;
            output_index++;
        }
    }
    struct wlr_output_layout_output *own_lo =
        wlr_output_layout_get(server->output_layout, output->output);

    // Apply zoom as output scale transform (fullscreen zoom mode).
    // The scene output position is derived ABSOLUTELY from the live cursor
    // every frame: at scale z, showing the point (cx,cy) under the cursor
    // requires pos + (cx,cy)/z == (cx,cy), i.e. pos = (cx,cy)*(1 - 1/z).
    // The old incremental offset (1 - prev/new) accumulated error and
    // missed the output's layout origin (every monitor past the first
    // zoomed the wrong region), and the position was never restored when
    // zoom returned to 1.0 - the output kept showing a shifted region.
    if (output->zoom != 1.0f && output->zoom > 0.0f) {
        // Only set the scale on a transition: wlroots treats ANY scale
        // commit as force_update (whole-scene damage walk) - setting it
        // every frame while zoomed made the render loop O(scene) per
        // frame. build_state reads the committed scale otherwise.
        if (output->zoom != output->committed_scale) {
            wlr_output_state_set_scale(&state, output->zoom);
        }
        if (own_lo) {
            // Follow the live cursor while it is on this output; keep the
            // last centre when it leaves (zoom must not jump on hover-out).
            float cx = output->zoom_center_x, cy = output->zoom_center_y;
            if (server->cursor) {
                struct wlr_output *cur_out = wlr_output_layout_output_at(
                    server->output_layout, server->cursor->x, server->cursor->y);
                if (cur_out == output->output) {
                    cx = server->cursor->x - (float)own_lo->x;
                    cy = server->cursor->y - (float)own_lo->y;
                    output->zoom_center_x = cx;
                    output->zoom_center_y = cy;
                }
            }
            if (cx >= 0 && cy >= 0) {
                // Clamp the pan so the view stays within the output
                float W = (float)output->output->width;
                float H = (float)output->output->height;
                if (cx > W) cx = W;
                if (cy > H) cy = H;
                float z = output->zoom;
                int pos_x = (int)((float)own_lo->x + cx * (1.0f - 1.0f / z));
                int pos_y = (int)((float)own_lo->y + cy * (1.0f - 1.0f / z));
                wlr_scene_output_set_position(output->scene_output, pos_x, pos_y);
                output->zoom_pos_override = true;
            }
        }
    } else if (output->zoom_pos_override) {
        if (own_lo) {
            wlr_scene_output_set_position(output->scene_output, own_lo->x, own_lo->y);
        }
        output->zoom_pos_override = false;
    }

    const struct wlr_scene_output_state_options options = {
        .timer = NULL,
    };

    if (!output->scene_output) {
        LOG_ERROR("[FRAME] %s: scene_output is NULL!", output->output->name);
        wlr_output_state_finish(&state);
        return;
    }

    // Overlays render before the scene commit so they composite into the
    // frame. The target describes which output this is (scene box, index,
    // primary, whether the pointer is on it) - plugin overlays that target
    // one monitor need it.
    struct havel_overlay_target overlay_target = {0, 0, output->output->width,
                                                  output->output->height, 0, 1, 1};
    {
        // The output's own layout entry, not wlr_output_layout_get_box:
        // get_box only takes a layout-wide or output box and returned the
        // WHOLE layout rectangle for the primary (observed live: x=2560 on
        // a 2560-wide dual-head layout), which laid the overlay out
        // off-screen. The layout entry's x/y plus the output's mode size
        // is the output's box.
        struct wlr_output_layout_output *lo =
            wlr_output_layout_get(server->output_layout, output->output);
        if (lo) {
            overlay_target.x = lo->x;
            overlay_target.y = lo->y;
            overlay_target.w = output->output->width;
            overlay_target.h = output->output->height;
        }
        overlay_target.index = 0;
        struct havel_output *o;
        wl_list_for_each(o, &server->outputs, link) {
            if (o == output) break;
            overlay_target.index++;
        }
        overlay_target.primary = output->is_primary ? 1 : 0;
        // With no cursor yet, fall back to the primary output: "cursor"
        // must not mean "nowhere" before the pointer has moved.
        if (server->cursor) {
            struct wlr_output *cur_out = wlr_output_layout_output_at(
                server->output_layout, server->cursor->x, server->cursor->y);
            if (cur_out) {
                overlay_target.under_cursor = (cur_out == output->output) ? 1 : 0;
            } else {
                overlay_target.under_cursor = overlay_target.primary;
            }
        }
    }
    havel_cpp_draw_overlays(server->cpp_server, output->output->width, output->output->height,
                            &overlay_target);

    // Note: wlroots handles all actual screen rendering via wlr_scene_output_commit()
    // Our custom buffer import (SHM/DMA-BUF) is available for plugins that need
    // direct texture access (Alt-Tab thumbnails, screen capture, etc.)
    // To use custom rendering, implement wlr_renderer interface and replace
    // wlr_renderer_autocreate() in havel_wlr_create()

    // Commit with zoom transform applied via output state.
    // The scene MUST be built into the state before committing —
    // wlr_output_commit_state alone attaches no buffer, which blanks
    // the output. Previously the zoom path did exactly that.
    // Magnifier modes (lens/strip/custom) need the rendered scene as CPU
    // pixels. The C++ side registers what it wants during the overlay pass
    // above; the scene is built into a state here either way, the wanted
    // region is copied out of the buffer, then the state commits normally.
    // Reading only the small source region keeps the per-frame cost at a
    // few tens of KB; GPU-backed buffers without CPU access simply yield
    // no capture and the magnifier falls back to a placeholder border.
    float cap_cx = 0.0f, cap_cy = 0.0f;
    int cap_w = 0, cap_h = 0;
    bool want_capture = havel_cpp_zoom_take_request(
        server->cpp_server, output_index, &cap_cx, &cap_cy, &cap_w, &cap_h);
    bool want_screenshot = output->is_primary &&
        havel_cpp_screenshot_capture_pending(server->cpp_server);
    bool screenshot_attempted = false;
    uint32_t *screenshot_pixels = NULL;
    int screenshot_w = 0, screenshot_h = 0;
    const char *screenshot_error = NULL;

    // The zoom path changes the output scale; a scale transition invalidates
    // cached node layouts and partial damage regions - commit with FULL
    // damage or the frame becomes a patchwork of mixed-scale updates, and
    // zoom-out must reset the scale explicitly or the output stays shrunk
    // (observed: content stuck at half size in the top-left corner after
    // zooming back out).
    float target_scale = (output->zoom != 1.0f && output->zoom > 0.0f)
                             ? output->zoom
                             : 1.0f;
    bool scale_transition = (target_scale != output->committed_scale);

    if (output->zoom != 1.0f && output->zoom > 0.0f) {
        LOG_DEBUG("[FRAME] %s: committing with zoom %.2f", output->output->name, output->zoom);
        if (!wlr_scene_output_build_state(output->scene_output, &state, &options)) {
            LOG_ERROR("[FRAME] %s: scene_output_build_state failed", output->output->name);
        } else {
            if (want_screenshot) {
                screenshot_attempted = true;
                copy_screenshot_pixels(state.buffer, &screenshot_pixels,
                                      &screenshot_w, &screenshot_h, &screenshot_error);
            }
            if (scale_transition) {
                pixman_region32_t full;
                pixman_region32_init_rect(&full, 0, 0,
                                          (unsigned int)output->output->width,
                                          (unsigned int)output->output->height);
                wlr_output_state_set_damage(&state, &full);
                pixman_region32_fini(&full);
            }
            if (!wlr_output_commit_state(output->output, &state)) {
                LOG_ERROR("[FRAME] %s: output_commit_state failed (zoom=%.2f)",
                          output->output->name, output->zoom);
            } else {
                output->committed_scale = target_scale;
                frame_committed = true;
            }
        }
    } else if (scale_transition) {
        // Zoom ended: hand the output its normal scale back. The scale
        // goes into the state BEFORE build_state renders - build_state
        // derives its transform from the committed scale when the pending
        // state carries none, so setting it after rendered one stale
        // zoomed frame. Full damage covers the rescale.
        wlr_output_state_set_scale(&state, 1.0f);
        if (wlr_scene_output_build_state(output->scene_output, &state, &options)) {
            if (want_screenshot) {
                screenshot_attempted = true;
                copy_screenshot_pixels(state.buffer, &screenshot_pixels,
                                      &screenshot_w, &screenshot_h, &screenshot_error);
            }
            pixman_region32_t full;
            pixman_region32_init_rect(&full, 0, 0,
                                      (unsigned int)output->output->width,
                                      (unsigned int)output->output->height);
            wlr_output_state_set_damage(&state, &full);
            pixman_region32_fini(&full);
            if (!wlr_output_commit_state(output->output, &state)) {
                LOG_ERROR("[FRAME] %s: output_commit_state failed (scale reset)",
                          output->output->name);
            } else {
                output->committed_scale = 1.0f;
                frame_committed = true;
            }
        }
    } else if (((want_capture && cap_w > 0 && cap_h > 0) || want_screenshot) &&
               wlr_scene_output_build_state(output->scene_output, &state, &options)) {
        screenshot_attempted = want_screenshot;
        struct wlr_buffer *buf = state.buffer;
        if (want_screenshot) {
            copy_screenshot_pixels(buf, &screenshot_pixels, &screenshot_w,
                                   &screenshot_h, &screenshot_error);
        }
        void *data = NULL;
        uint32_t format = 0;
        size_t stride = 0;
        if (want_capture && buf &&
            wlr_buffer_begin_data_ptr_access(buf, WLR_BUFFER_DATA_PTR_ACCESS_READ,
                                             &data, &format, &stride)) {
            if ((format == DRM_FORMAT_ARGB8888 || format == DRM_FORMAT_XRGB8888) &&
                data && stride >= (size_t)buf->width * 4) {
                if (want_capture && cap_w > 0 && cap_h > 0) {
                    // Clamp the region to the buffer.
                    int x0 = (int)cap_cx - cap_w / 2;
                    int y0 = (int)cap_cy - cap_h / 2;
                    if (x0 < 0) x0 = 0;
                    if (y0 < 0) y0 = 0;
                    if (x0 + cap_w > buf->width) x0 = buf->width - cap_w;
                    if (y0 + cap_h > buf->height) y0 = buf->height - cap_h;
                    if (x0 >= 0 && y0 >= 0 && cap_w <= buf->width && cap_h <= buf->height) {
                        uint32_t *px = malloc((size_t)cap_w * cap_h * 4);
                        if (px) {
                            for (int y = 0; y < cap_h; y++) {
                                memcpy(px + (size_t)y * cap_w,
                                       (uint8_t *)data + (size_t)(y0 + y) * stride +
                                           (size_t)x0 * 4,
                                       (size_t)cap_w * 4);
                            }
                            havel_cpp_zoom_feed(server->cpp_server, output_index,
                                                px, cap_w, cap_h,
                                                (float)x0, (float)y0);
                            free(px);
                        }
                    }
                }
            }
            wlr_buffer_end_data_ptr_access(buf);
        }
        if (!wlr_output_commit_state(output->output, &state)) {
            LOG_ERROR("[FRAME] %s: output_commit_state failed (capture path)",
                      output->output->name);
        } else {
            frame_committed = true;
        }
    } else {
        frame_committed = wlr_scene_output_commit(output->scene_output, &options);
    }
    wlr_output_state_finish(&state);
    if (screenshot_attempted) {
        if (frame_committed && screenshot_pixels) {
            havel_cpp_screenshot_frame(server->cpp_server, screenshot_pixels,
                                       screenshot_w, screenshot_h, NULL);
        } else {
            free(screenshot_pixels);
            havel_cpp_screenshot_frame(server->cpp_server, NULL, 0, 0,
                screenshot_error ? screenshot_error : "screenshot frame could not be committed");
        }
    }

    // wlroots renders and commits the scene, but clients' frame callbacks
    // are completed by the compositor. XWayland waits for this before it
    // attaches a resized buffer; skipping it leaves the old buffer onscreen.
    if (frame_committed) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        wlr_scene_output_send_frame_done(output->scene_output, &now);
    }

    // Honour a forced software cursor for outputs created after the switch.
    if (output->server->software_cursor_forced &&
        !output->cursor_software_locked) {
        wlr_output_lock_software_cursors(output->output, true);
        output->cursor_software_locked = true;
    }

    // Report once whether this output is driving a hardware cursor plane
    // or wlroots' software cursor (set during the commit above).
    if (!output->cursor_mode_logged) {
        output->cursor_mode_logged = true;
        LOG_INFO("[Cursor] %s: %s", output->output->name,
                 output->cursor_software_locked
                     ? "software cursor (forced)"
                     : (output->output->hardware_cursor
                            ? "hardware cursor plane"
                            : "software cursor (no plane or fallback)"));
    }

    // Drive the next frame. DRM outputs chain via page-flip; the
    // headless backend does not - without an explicit schedule the
    // frame loop runs exactly once and stalls (observed: Frame #1 then
    // silence). No-op when a frame is already pending.
    wlr_output_schedule_frame(output->output);
}

// The scene graph (or backend logic) damaged the output and wants a new
// frame committed. DRM chains frames via page-flip after a present, but
// the headless backend never self-schedules - without this hook its
// frame loop runs once and stalls.
// NOTE on output damage: wlroots 0.20's wlr_scene_output already
// listens to wlr_output->events.damage itself (scene_output's internal
// output_damage listener feeds the scene's damage ring, transformed to
// buffer space). The compositor used to keep a parallel handler here
// that re-added the region WITHOUT the output transform - stale cursor
// trails on rotated outputs - and duplicated what wlroots already
// does. Removed; wlroots' own path is authoritative.

static void output_needs_frame(struct wl_listener *listener, void *data) {
    struct havel_output *output = wl_container_of(listener, output, needs_frame);
    (void)data;
    wlr_output_schedule_frame(output->output);
}

static void output_destroy(struct wl_listener *listener, void *data) {
    struct havel_output *output = wl_container_of(listener, output, destroy);

    // Free gamma LUT buffers
    if (output->gamma_ramp_red) {
        free(output->gamma_ramp_red);
    }
    if (output->gamma_ramp_green) {
        free(output->gamma_ramp_green);
    }
    if (output->gamma_ramp_blue) {
        free(output->gamma_ramp_blue);
    }
    // Every listener added at registration must be removed here or
    // wlroots walks a freed link on the next signal emission.
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->needs_frame.link);
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->link);
    free(output);
}

// Forward: the enable logic (defined after server_new_output; also
// called by session_active_cb for the post-VT-switch retry).
static void output_try_enable(struct havel_output *output);
static void wallpaper_fit_output(struct havel_wlr_server *server);

static void output_apply_compositing_lock(struct havel_output *output) {
    bool should_lock = output->server->compositing_enabled;
    if (should_lock == output->composition_locked) {
        return;
    }

    wlr_output_lock_attach_render(output->output, should_lock);
    output->composition_locked = should_lock;
    LOG_INFO("[Compositing] %s: forced scene rendering %s",
             output->output->name, should_lock ? "enabled" : "disabled");
}

static void server_new_output(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, new_output);
    struct wlr_output *wlr_output = data;

    LOG_INFO("[OUTPUT] New output: %s", wlr_output->name);

    wlr_output_init_render(wlr_output, server->allocator, server->renderer);

    struct havel_output *output = calloc(1, sizeof(*output));
    output->server = server;
    output->output = wlr_output;
    output->scene_output = wlr_scene_output_create(server->scene, wlr_output);
    output_apply_compositing_lock(output);
    
    // Initialize per-output workspace to global active workspace
    output->active_workspace = server->active_workspace;

    // Initialize gamma/temperature/brightness/zoom state to defaults
    output->gamma = 1.0f;
    output->temperature = 6500;
    output->brightness = 1.0f;
    output->zoom = 1.0f;
    output->zoom_center_x = -1.0f;  // -1 = not set
    output->zoom_center_y = -1.0f;
    output->zoom_pos_override = false;
    output->committed_scale = 1.0f;

    // Allocate gamma LUT buffers once per output
    size_t gamma_size = wlr_output_get_gamma_size(wlr_output);
    if (gamma_size > 0) {
        output->gamma_ramp_size = gamma_size;
        output->gamma_ramp_red = calloc(gamma_size, sizeof(uint16_t));
        output->gamma_ramp_green = calloc(gamma_size, sizeof(uint16_t));
        output->gamma_ramp_blue = calloc(gamma_size, sizeof(uint16_t));
        LOG_INFO("[OUTPUT] Gamma LUT allocated for %s (size=%zu)", wlr_output->name, gamma_size);
    } else {
        output->gamma_ramp_size = 0;
        output->gamma_ramp_red = NULL;
        output->gamma_ramp_green = NULL;
        output->gamma_ramp_blue = NULL;
        LOG_WARN("[OUTPUT] %s does not support gamma control", wlr_output->name);
    }

    wl_list_insert(server->outputs.prev, &output->link);  // Append to list (not prepend)
    output->is_primary = wl_list_empty(&server->outputs) || (server->outputs.next == &output->link);

    LOG_DEBUG("[OUTPUT] %s is %s", wlr_output->name, output->is_primary ? "primary" : "secondary");


    output->frame.notify = output_frame;
    wl_signal_add(&wlr_output->events.frame, &output->frame);
    LOG_INFO("[OUTPUT] Frame handler installed for %s", wlr_output->name);

    output->needs_frame.notify = output_needs_frame;
    wl_signal_add(&wlr_output->events.needs_frame, &output->needs_frame);

    // No events.damage listener here - see the NOTE above: wlroots'
    // scene output already feeds backend damage into its damage ring
    // with the correct transform applied.


    output->destroy.notify = output_destroy;
    wl_signal_add(&wlr_output->events.destroy, &output->destroy);

    // A backend can announce the same output more than once (an enable or
    // mode change re-emits new_output on some backends). Adding it to the
    // layout again with add_auto parks it after everything already there,
    // which is how a two-output headless boot ended up with the outputs at
    // x=1280 and x=2560 and NOTHING at 0..1280 - every overlay drawn at the
    // scene origin fell outside the layout and no plugin output was ever
    // captured. Position each output once.
    if (wlr_output_layout_get(server->output_layout, wlr_output)) {
        LOG_DEBUG("[OUTPUT] %s already in the layout, keeping its position",
                  wlr_output->name);
    } else if (wl_list_empty(&server->outputs)) {
        // First monitor - position explicitly at (0,0). add_auto would
        // let wlroots re-position the output whenever the layout changes:
        // when the second output is manually placed at (1280,0), the
        // auto-placed first output gets moved to the right of everything
        // (observed live: HEADLESS-2 ended up at (2560,0) on a two-output
        // headless boot, leaving 0..1280 empty and every layout-relative
        // coordinate off by 1280).
        wlr_output_layout_add(server->output_layout, wlr_output, 0, 0);
    } else {
        // Declarative monitor rule wins over the automatic side-by-side
        // placement (config.hv: monitor_rule("HDMI-A-1", 0, 0)).
        int rx = 0, ry = 0;
        if (havel_cpp_monitor_rule_lookup(server->cpp_server, wlr_output->name,
                                          &rx, &ry)) {
            wlr_output_layout_add(server->output_layout, wlr_output, rx, ry);
            LOG_INFO("[OUTPUT] %s placed at (%d,%d) by monitor rule",
                     wlr_output->name, rx, ry);
        } else {
        // Second (or subsequent) monitor - position to the right of the
        // previous one.
        //
        // The new output is already in server->outputs by now (inserted
        // above), so reading the list tail measured the output against
        // ITSELF: wlr_output_layout_get_box on an output that is not in
        // the layout yet returns an empty box, every monitor after the
        // first was placed at (0,0) and they all overlapped (observed
        // live: "Positioned HEADLESS-1 at (0,0) to the right of
        // HEADLESS-1"). Walk the list for the output before this one.
        struct havel_output *prev = NULL;
        struct havel_output *o;
        wl_list_for_each(o, &server->outputs, link) {
            if (o == output) break;
            prev = o;
        }
        if (!prev) {
            wlr_output_layout_add(server->output_layout, wlr_output, 0, 0);
        } else {
            struct wlr_box prev_box;
            wlr_output_layout_get_box(server->output_layout, prev->output, &prev_box);
            int x = prev_box.x + prev_box.width;
            int y = 0;
            wlr_output_layout_add(server->output_layout, wlr_output, x, y);

            LOG_INFO("[OUTPUT] Positioned %s at (%d,%d) to the right of %s",
                     wlr_output->name, x, y, prev->output->name);
        }
        }
    }

    // Register this scene output with the scene output layout so the
    // output's position in the layout drives the scene output position.
    // wlr_scene_attach_output_layout alone was not enough: it manages the
    // scene outputs IT creates, while this compositor creates its own
    // (wlr_scene_output_create above). Without the registration the scene
    // output stayed at (0,0) - probe evidence on a two-output boot:
    // scene_output->x,y=(0,0) for outputs the layout placed at 1280 and
    // 2560 - so everything addressed in layout coordinates rendered on
    // the same spot on every monitor, and overlays fell off-screen.
    if (server->scene_output_layout) {
        struct wlr_output_layout_output *lo =
            wlr_output_layout_get(server->output_layout, wlr_output);
        if (lo) {
            wlr_scene_output_layout_add_output(server->scene_output_layout, lo,
                                               output->scene_output);
            LOG_INFO("[OUTPUT] %s registered with the scene output layout (pos %d,%d)",
                     wlr_output->name, lo->x, lo->y);
        }
    }

    // Verify output state and scene graph
    LOG_INFO("[OUTPUT] %s setup COMPLETE (enabled=%d)",
             wlr_output->name, wlr_output->enabled);
    LOG_INFO("[SCENE] Scene root: %p, enabled=%d",
             (void*)&server->scene->tree, server->scene->tree.node.enabled);
    LOG_INFO("[SCENE_OUTPUT] %s: scene_output=%p",
             wlr_output->name, (void*)output->scene_output);

    // Enable the output and commit a mode (tinywl pattern). Without
    // this, outputs stay disabled and the frame loop never runs - the
    // headless boot showed exactly that (enabled=0, zero frames).
    // Physical DRM outputs get their preferred mode; mode-less outputs
    // (headless) get a custom 1280x720.
    output_try_enable(output);
}

static void output_try_enable(struct havel_output *output) {
    struct wlr_output *wlr_output = output->output;
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);

    struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr_output);
    bool committed = false;
    if (mode != NULL) {
        wlr_output_state_set_mode(&state, mode);
        committed = wlr_output_commit_state(wlr_output, &state);
    } else {
        LOG_INFO("[OUTPUT] %s has no modes", wlr_output->name);
        // Mode-less outputs split two ways:
        // - headless NEEDS a custom mode (no size otherwise, and 0
        //   refresh means no frame timer at all)
        // - x11 already has a window size; an enable-only commit
        //   keeps it and succeeds where a resize commit fails
        //   (observed live: custom-mode commit failed on X11-1 and
        //   the output stayed disabled - zero frames, black window)
        committed = wlr_output_commit_state(wlr_output, &state);
        if (!committed) {
            LOG_INFO("[OUTPUT] %s: enable-only commit failed, trying custom 1280x720@60",
                     wlr_output->name);
            wlr_output_state_set_custom_mode(&state, 1280, 720, 60000);
            committed = wlr_output_commit_state(wlr_output, &state);
        }
    }

    if (!committed) {
        LOG_ERROR("[OUTPUT] %s: failed to commit enabled state", wlr_output->name);
    } else {
        output->enable_ok = true;
        LOG_INFO("[OUTPUT] %s enabled (mode committed)", wlr_output->name);

        // A software-cursor request can arrive before this output exists
        // (config.hv runs at startup), so honour it here as well as on
        // demand.
        if (output->server->software_cursor_forced && !output->cursor_software_locked) {
            wlr_output_lock_software_cursors(output->output, true);
            output->cursor_software_locked = true;
            LOG_INFO("[Cursor] %s: software cursor forced (requested before output existed)",
                     wlr_output->name);
        }
        // The splash was created before any output existed, so it ran on
        // hardcoded 1920x1080 geometry with every box parked at (0,0).
        // Now that a real mode is committed, give it the real size.
        if (loading_screen_is_visible()) {
            loading_screen_layout(wlr_output->width, wlr_output->height);
        }
        wallpaper_fit_output(output->server);

        // Publish the output geometry to the C++ workspaces (the export
        // existed but was never called - placement ran on an empty
        // rect). Layer surfaces shrink this later via their exclusive
        // zones (see update_usable_area).
        update_usable_area(output->server);
        // Kick the frame loop: DRM chains frames via page-flip, but
        // headless outputs need an explicit first present or
        // events.frame never fires. Commit the (empty) scene once to
        // present a buffer, then schedule the next frame.
        struct wlr_scene_output_state_options opts = {0};
        struct wlr_output_state scene_state;
        wlr_output_state_init(&scene_state);
        if (wlr_scene_output_build_state(output->scene_output, &scene_state, &opts) &&
            wlr_output_commit_state(wlr_output, &scene_state)) {
            LOG_INFO("[OUTPUT] %s: first frame presented", wlr_output->name);
            wlr_output_schedule_frame(wlr_output);
        } else {
            LOG_WARN("[OUTPUT] %s: first frame present failed", wlr_output->name);
        }
        wlr_output_state_finish(&scene_state);
    }
    wlr_output_state_finish(&state);
}

// Session VT activation: retry outputs whose enable commit failed during
// boot. With native DRM the first attempt can race the session
// activation - the X server on the previous VT still holds DRM master,
// so atomic modesets return EPERM (observed live: "Atomic commit failed:
// Permission denied" until the VT switch, then never retried - black
// console). wlroots signals activation here; retry while active.
static void session_active_cb(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, session_active);
    bool active = server->session && server->session->active;
    LOG_INFO("[SESSION] session %s", active ? "active (VT acquired)" : "inactive");
    if (!active) return;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->enable_ok && !output->output->enabled) {
            LOG_INFO("[OUTPUT] %s: retrying enable after session activation",
                     output->output->name);
            output_try_enable(output);
        }
    }
}

// ============================================================================
// Overlay Rendering (Scene Graph Based)
// ============================================================================
// (Alt-Tab overlay removed: AltTabPlugin in the C++ layer owns window
// switching end-to-end. See keyboard_handle_key for the dispatch note.)

// ============================================================================
// Input Handlers
// ============================================================================

static void keyboard_handle_modifiers(struct wl_listener *listener, void *data) {
    struct havel_keyboard *keyboard = wl_container_of(listener, keyboard, modifiers);
    wlr_seat_set_keyboard(keyboard->server->seat, keyboard->keyboard);
    wlr_seat_keyboard_notify_modifiers(keyboard->server->seat, &keyboard->keyboard->modifiers);
}

static void keyboard_notify_xkb_modifiers(struct havel_keyboard *keyboard) {
    if (!keyboard->xkb_state) return;
    // Virtual keyboards do not emit a separate modifiers event. Forward
    // the state updated in keyboard_handle_key so clients see Ctrl/Alt/
    // Meta rather than an unmodified keysym.
    struct wlr_keyboard_modifiers modifiers = {
        .depressed = xkb_state_serialize_mods(keyboard->xkb_state, XKB_STATE_MODS_DEPRESSED),
        .latched = xkb_state_serialize_mods(keyboard->xkb_state, XKB_STATE_MODS_LATCHED),
        .locked = xkb_state_serialize_mods(keyboard->xkb_state, XKB_STATE_MODS_LOCKED),
        .group = xkb_state_serialize_layout(keyboard->xkb_state, XKB_STATE_LAYOUT_LOCKED),
    };
    wlr_seat_keyboard_notify_modifiers(keyboard->server->seat, &modifiers);
}

static void keyboard_handle_key(struct wl_listener *listener, void *data) {
    struct havel_keyboard *keyboard = wl_container_of(listener, keyboard, key);
    struct havel_wlr_server *server = keyboard->server;
    struct wlr_keyboard_key_event *event = data;

    wlr_seat_set_keyboard(server->seat, keyboard->keyboard);

    // Update XKB state
    if (keyboard->xkb_state) {
        // xkb keymaps are indexed by evdev+8 (the X11 keycode offset);
        // wlroots hands us raw evdev codes here, so the offset must be
        // applied for the keysym/modifier lookup (observed live: Esc
        // arrived as keycode 1 and resolved to keysym 0 without it).
        xkb_state_update_key(keyboard->xkb_state, event->keycode + 8,
                            event->state == WL_KEYBOARD_KEY_STATE_PRESSED ? XKB_KEY_DOWN : XKB_KEY_UP);
    }

    if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        const uint32_t keycode = event->keycode + 8;  // xkb evdev+8 index
        // Read modifiers from OUR xkb_state (updated above). wlroots's
        // keyboard->modifiers only refreshes on wlr_keyboard_notify_key,
        // which virtual keyboards never receive - so wlroots's copy stays
        // zero for injected keys (observed live: Meta held, mods=0).
        uint32_t modifiers = 0;
        if (keyboard->xkb_state) {
            xkb_mod_mask_t depressed = xkb_state_serialize_mods(
                keyboard->xkb_state, XKB_STATE_MODS_DEPRESSED);
            // xkb modifier bits: Shift=0 CapsLock=1 Ctrl=2 Alt=3 Mod2=4
            // Mod3=5 Mod4(Meta)=6 Mod5=7 - same layout the C++ layer uses
            modifiers = (uint32_t)depressed;
        } else {
            modifiers = keyboard->keyboard->modifiers.depressed;
        }

        // Get keysym from XKB state (layout-aware)
        xkb_keysym_t keysym = 0;
        char key_char = 0;
        char utf8_buffer[8] = {0};  // Buffer for UTF-8 character
        if (keyboard->xkb_state) {
            keysym = xkb_state_key_get_one_sym(keyboard->xkb_state, keycode);

            // Convert keysym to UTF-8 character (handles shift, layout, etc.)
            int len = xkb_keysym_to_utf8(keysym, utf8_buffer, sizeof(utf8_buffer));
            if (len > 0 && len <= 4) {
                // For single-byte ASCII, use directly
                if (len == 1 && utf8_buffer[0] >= 32 && utf8_buffer[0] <= 126) {
                    key_char = utf8_buffer[0];
                }
                // For multi-byte UTF-8, key_char stays 0 and AppLauncher should use utf8_buffer
            }
        }

        // Handle shift-modified symbols for common keys
        // This ensures shift+number produces correct symbols (!@#$%^&*() etc.)
        if (keyboard->xkb_state && key_char == 0) {
            // Check if shift is pressed
            xkb_mod_index_t shift_idx = xkb_keymap_mod_get_index(keyboard->keymap, XKB_MOD_NAME_SHIFT);
            bool shift_pressed = (shift_idx != XKB_MOD_INVALID) &&
                               (xkb_state_mod_index_is_active(keyboard->xkb_state, shift_idx, XKB_STATE_MODS_DEPRESSED) > 0);

            if (shift_pressed && keysym >= XKB_KEY_exclam && keysym <= XKB_KEY_asciitilde) {
                // Shift-modified symbol keys (! " # $ % & ' ( ) * + , - . / : ; < = > ? @ [ \ ] ^ _ ` { | } ~)
                int len = xkb_keysym_to_utf8(keysym, utf8_buffer, sizeof(utf8_buffer));
                if (len == 1) {
                    key_char = utf8_buffer[0];
                }
            }
        }

        // Check for Ctrl+Alt modifiers for VT switching
        xkb_mod_index_t ctrl_idx = xkb_keymap_mod_get_index(keyboard->keymap, XKB_MOD_NAME_CTRL);
        xkb_mod_index_t alt_idx = xkb_keymap_mod_get_index(keyboard->keymap, XKB_MOD_NAME_ALT);
        bool ctrl_pressed = (ctrl_idx != XKB_MOD_INVALID) &&
                           (xkb_state_mod_index_is_active(keyboard->xkb_state, ctrl_idx, XKB_STATE_MODS_DEPRESSED) > 0);
        bool alt_pressed = (alt_idx != XKB_MOD_INVALID) &&
                          (xkb_state_mod_index_is_active(keyboard->xkb_state, alt_idx, XKB_STATE_MODS_DEPRESSED) > 0);

        // VT Switching (Ctrl+Alt+F1..F12) - Direct ioctl call (no shell)
        if (ctrl_pressed && alt_pressed && keysym >= XKB_KEY_F1 && keysym <= XKB_KEY_F12) {
            unsigned int vt = keysym - XKB_KEY_F1 + 1;
            LOG_INFO("[VT] Switching to VT%u", vt);
            
            // Method 1: Try ioctl VT_ACTIVATE directly
            int console_fd = open("/dev/console", O_WRONLY);
            int ret = -1;
            if (console_fd >= 0) {
                ret = ioctl(console_fd, VT_ACTIVATE, vt);
                close(console_fd);
                if (ret == 0) {
                    LOG_INFO("[VT] Switched via ioctl");
                }
            }
            
            if (ret != 0 && server->session) {
                // Method 2: Fallback to wlroots session VT switch
                wlr_session_change_vt(server->session, vt);
            }
            
            if (ret != 0) {
                LOG_WARN("[VT] All VT switch methods failed for VT%u", vt);
            }
            
            return;  // Consume the event, don't forward
        }

        // Alt+Tab window switching is owned by AltTabPlugin in the C++
        // layer (thumbnails, alt-release select). Previously this C-side
        // 3-rect overlay intercepted Alt+Tab before the C++ dispatch and
        // shadowed the plugin completely; it was removed so the plugin
        // receives the keys through havel_cpp_on_key below.

        // Forward to C++ layer for keybindings/plugins
        LOG_INFO("[KEY] Pressed: keycode=%u keysym=0x%x mods=0x%x char='%c'", keycode, keysym, modifiers, key_char ? key_char : ' ');
        bool consumed = havel_cpp_on_key(server->cpp_server, keycode, true, modifiers, keysym, key_char, utf8_buffer);
        LOG_INFO("[KEY] Consumed=%d", consumed);

        // Desktop manager (logout binding, show-desktop) sees keys the
        // keybindings/plugins did not consume, keysym-based like the
        // C++ layer (it previously never received keys at all).
        if (!consumed) {
            havel_cpp_process_desktop_key(server->cpp_server, keysym, modifiers);
        }

        // Only forward to seat if not consumed by compositor
        if (!consumed) {
            wlr_seat_keyboard_notify_key(server->seat, event->time_msec, event->keycode, event->state);
        }
        keyboard_notify_xkb_modifiers(keyboard);
        return;
    }

    // Forward release to C++ layer too (push-to-zoom end, alt-tab
    // select-on-alt-release depend on it). Releases are never "consumed"
    // for seat purposes: the matching press was already swallowed, so the
    // client never saw a press and must not see an orphan release.
    const uint32_t keycode = event->keycode + 8;  // xkb evdev+8 index
    xkb_keysym_t keysym = 0;
    char key_char = 0;
    char utf8_buffer[8] = {0};
    if (keyboard->xkb_state) {
        keysym = xkb_state_key_get_one_sym(keyboard->xkb_state, keycode);
        int len = xkb_keysym_to_utf8(keysym, utf8_buffer, sizeof(utf8_buffer));
        if (len == 1 && utf8_buffer[0] >= 32 && utf8_buffer[0] <= 126) {
            key_char = utf8_buffer[0];
        }
    }
    // Same modifier source as the press path (our xkb_state - wlroots's
    // copy never updates for injected keys)
    uint32_t rel_modifiers = 0;
    if (keyboard->xkb_state) {
        rel_modifiers = (uint32_t)xkb_state_serialize_mods(
            keyboard->xkb_state, XKB_STATE_MODS_DEPRESSED);
    }
    (void)havel_cpp_on_key(server->cpp_server, keycode, false,
                            rel_modifiers,
                            keysym, key_char, utf8_buffer);

    wlr_seat_keyboard_notify_key(server->seat, event->time_msec, event->keycode, event->state);
    keyboard_notify_xkb_modifiers(keyboard);
}

static void keyboard_handle_destroy(struct wl_listener *listener, void *data) {
    struct havel_keyboard *keyboard = wl_container_of(listener, keyboard, destroy);
    
    // Free XKB resources
    if (keyboard->xkb_state) {
        xkb_state_unref(keyboard->xkb_state);
    }
    if (keyboard->keymap) {
        xkb_keymap_unref(keyboard->keymap);
    }
    
    wl_list_remove(&keyboard->modifiers.link);
    wl_list_remove(&keyboard->key.link);
    wl_list_remove(&keyboard->destroy.link);
    free(keyboard);
}

static void server_new_keyboard(struct havel_wlr_server *server, struct wlr_input_device *device) {
    struct wlr_keyboard *wlr_keyboard = wlr_keyboard_from_input_device(device);

    // Check for duplicate keyboard (same device pointer)
    // This can happen if hotplug events fire multiple times
    struct wlr_seat *seat = server->seat;
    if (seat->keyboard_state.keyboard == wlr_keyboard) {
        LOG_DEBUG("[INPUT] Keyboard already active (device=%p), skipping", (void*)device);
        return;
    }

    // Log device pointer to detect duplicates
    LOG_INFO("[INPUT] Keyboard added to seat (device=%p, keyboard=%p)", (void*)device, (void*)wlr_keyboard);

    struct havel_keyboard *keyboard = calloc(1, sizeof(*keyboard));
    keyboard->server = server;
    keyboard->keyboard = wlr_keyboard;

    struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);

    wlr_keyboard_set_keymap(wlr_keyboard, keymap);
    
    // Store keymap and create state for keysym lookup
    keyboard->keymap = keymap;
    keyboard->xkb_state = xkb_state_new(keymap);
    
    xkb_context_unref(context);

    wlr_keyboard_set_repeat_info(wlr_keyboard, 25, 600);

    keyboard->modifiers.notify = keyboard_handle_modifiers;
    wl_signal_add(&wlr_keyboard->events.modifiers, &keyboard->modifiers);

    keyboard->key.notify = keyboard_handle_key;
    wl_signal_add(&wlr_keyboard->events.key, &keyboard->key);

    keyboard->destroy.notify = keyboard_handle_destroy;
    wl_signal_add(&device->events.destroy, &keyboard->destroy);

    wlr_seat_set_keyboard(server->seat, wlr_keyboard);

    // Virtual keyboards do not emit backend new_input. Advertise the
    // keyboard here as well, or headless/XWayland clients see capabilities(0)
    // and never create the wl_keyboard resource needed to receive keys.
    wlr_seat_set_capabilities(server->seat,
        WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);

    LOG_INFO("[INPUT] Keyboard added to seat");
}

static void server_new_pointer(struct havel_wlr_server *server, struct wlr_input_device *device) {
    wlr_cursor_attach_input_device(server->cursor, device);
}

// A client created a virtual pointer (zwlr_virtual_pointer_v1). Attach it
// to the cursor so motion/button/axis events flow through the normal seat
// dispatch. Required by remote desktop / input-injection clients (Sunshine,
// weylus, wayvnc-style stacks).
static void server_new_virtual_pointer(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, new_virtual_pointer);
    struct wlr_virtual_pointer_v1_new_pointer_event *event = data;
    struct wlr_virtual_pointer_v1 *pointer = event->new_pointer;
    struct wlr_input_device *device = &pointer->pointer.base;

    LOG_INFO("[Input] New virtual pointer (client-injected)");

    if (event->suggested_output) {
        struct wlr_output_layout_output *lo =
            wlr_output_layout_get(server->output_layout, event->suggested_output);
        if (lo) {
            wlr_cursor_map_input_to_output(server->cursor, device, event->suggested_output);
            wlr_cursor_warp_closest(server->cursor, device,
                                    lo->x + event->suggested_output->width / 2.0,
                                    lo->y + event->suggested_output->height / 2.0);
        }
    }

    wlr_cursor_attach_input_device(server->cursor, device);
    wlr_seat_set_capabilities(server->seat,
        WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
}

// A client created a virtual keyboard (zwp_virtual_keyboard_v1). These
// do NOT arrive through backend->events.new_input (that path is for
// session devices) - the manager emits its own signal. Route through
// the same server_new_keyboard path so injected keys drive the normal
// dispatch chain.
static void server_new_virtual_keyboard(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server =
        wl_container_of(listener, server, new_virtual_keyboard);
    struct wlr_virtual_keyboard_v1 *vk = data;

    LOG_INFO("[Input] New virtual keyboard (client-injected)");
    struct wlr_input_device *device = &vk->keyboard.base;

    // The client keymap arrives via the protocol AFTER creation (the
    // zwp_virtual_keyboard_v1.keymap request); by the time keys flow,
    // the keyboard->events.key signal fires regardless. Attach through
    // the same path as physical keyboards.
    server_new_keyboard(server, device);

    // A virtual keyboard counts as a seat input device too - wire the
    // xwayland seat here as well: the headless backend exposes zero
    // backend input devices, so server_new_input never fires there and
    // X key events would never be routed without this.
    if (server->xwayland && !server->xwayland_seat_set) {
        wlr_xwayland_set_seat(server->xwayland, server->seat);
        server->xwayland_seat_set = true;
        LOG_INFO("[XWayland] seat wired for X key events (virtual keyboard)");
    }
}

static void server_new_input(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, new_input);
    struct wlr_input_device *device = data;

    LOG_INFO("[Input] New input device: %s (type=%d)",
             device->name ? device->name : "(unnamed)", (int)device->type);

    switch (device->type) {
    case WLR_INPUT_DEVICE_KEYBOARD:
        server_new_keyboard(server, device);
        break;
    case WLR_INPUT_DEVICE_POINTER:
        server_new_pointer(server, device);
        break;
    case WLR_INPUT_DEVICE_TOUCH:
        // Touchscreen support
        LOG_INFO("[Input] New touchscreen: %s", device->name);
        break;
    case WLR_INPUT_DEVICE_TABLET_PAD:
        // Tablet pad (buttons/dials)
        LOG_INFO("[Input] New tablet pad: %s", device->name);
        break;
    case WLR_INPUT_DEVICE_SWITCH:
        // Laptop lid switch
        LOG_INFO("[Input] New switch: %s", device->name);
        break;
    default:
        // Check if it's a gamepad/joystick via device name
        if (device->name) {
            const char* name = device->name;
            if (strstr(name, "gamepad") || strstr(name, "controller") ||
                strstr(name, "joystick") || strstr(name, "Xbox") ||
                strstr(name, "PlayStation") || strstr(name, "DualShock") ||
                strstr(name, "DualSense") || strstr(name, "Steam")) {
                // Accepted by the seat as a plain input device; gamepad-
                // specific handling would need a real consumer first.
                LOG_INFO("[Input] New gamepad/controller: %s", device->name);
            }
        }
        break;
    }

    uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
    if (server->seat->keyboard_state.keyboard) {
        caps |= WL_SEAT_CAPABILITY_KEYBOARD;
    }
    wlr_seat_set_capabilities(server->seat, caps);

    // XWayland needs the seat for key events to reach X clients; the
    // xwayland server is created BEFORE the seat in init, so wire it
    // here on the first input device (idempotent on later devices).
    if (server->xwayland && !server->xwayland_seat_set) {
        wlr_xwayland_set_seat(server->xwayland, server->seat);
        server->xwayland_seat_set = true;
        LOG_INFO("[XWayland] seat wired for X key events");
    }
}

// ============================================================================
// Cursor Handlers
// ============================================================================

static struct wlr_surface *seat_surface_at(struct havel_wlr_server *server, double lx, double ly, double *sx, double *sy) {
    struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node, lx, ly, sx, sy);
    if (!node || node->type != WLR_SCENE_NODE_BUFFER) {
        return NULL;
    }

    struct wlr_scene_buffer *scene_buffer = wl_container_of(node, scene_buffer, node);
    struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(scene_buffer);
    if (!scene_surface) {
        return NULL;
    }

    return scene_surface->surface;
}

static void process_cursor_motion(struct havel_wlr_server *server, uint32_t time_msec) {
    // Locked: never move pointer focus onto a client surface.
    if (server->cpp_server && havel_cpp_is_screen_locked(server->cpp_server)) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "left_ptr");
        wlr_seat_pointer_clear_focus(server->seat);
        return;
    }

    // Interactive move/resize: the grab update lives HERE, in the shared
    // motion path. It used to sit only in server_cursor_motion, so a
    // script-driven drag (begin_drag + warp_cursor) never moved the
    // window - warps ran process_cursor_motion and skipped the grab.
    if (server->grab.mode != INTERACTIVE_NONE && server->grab.view) {
        if (server->grab.mode == INTERACTIVE_MOVE) {
            // Move: update view position based on cursor delta
            double dx = server->cursor->x - server->grab.start_x;
            double dy = server->cursor->y - server->grab.start_y;
            int new_x = server->grab.view_start_x + (int)dx;
            int new_y = server->grab.view_start_y + (int)dy;
            LOG_DEBUG("[Grab] move: cursor=(%.0f,%.0f) dx=%.0f dy=%.0f new=(%d,%d)",
                      server->cursor->x, server->cursor->y, dx, dy, new_x, new_y);
            wlr_scene_node_set_position(&server->grab.view->scene_tree->node, new_x, new_y);
        } else if (server->grab.mode == INTERACTIVE_RESIZE) {
            // Resize: update view size based on cursor delta
            double dx = server->cursor->x - server->grab.start_x;
            double dy = server->cursor->y - server->grab.start_y;
            int new_w = server->grab.view_start_w + (int)dx;
            int new_h = server->grab.view_start_h + (int)dy;
            // Minimum size constraints
            if (new_w < 100) new_w = 100;
            if (new_h < 60) new_h = 60;
            // Note: wlr_scene doesn't have direct resize, need to update xdg toplevel
            if (server->grab.view->xdg_surface && server->grab.view->xdg_surface->toplevel) {
                wlr_xdg_toplevel_set_size(server->grab.view->xdg_surface->toplevel, new_w, new_h);
            }
        }
        havel_cpp_on_pointer_motion(server->cpp_server, server->cursor->x, server->cursor->y);
        return;
    }

    double sx = 0.0, sy = 0.0;
    struct wlr_surface *surface = seat_surface_at(server, server->cursor->x, server->cursor->y, &sx, &sy);

    if (!surface) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "left_ptr");
        wlr_seat_pointer_clear_focus(server->seat);
        return;
    }

    wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
    wlr_seat_pointer_notify_motion(server->seat, time_msec, sx, sy);
}

static void server_cursor_motion(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, cursor_motion);
    struct wlr_pointer_motion_event *event = data;

    wlr_cursor_move(server->cursor, &event->pointer->base, event->delta_x, event->delta_y);

    // Process desktop events
    havel_cpp_process_desktop_motion(server->cpp_server,
                                      (int)server->cursor->x, (int)server->cursor->y);

    // Grab handling now lives in process_cursor_motion (shared with
    // warp_pointer so script-driven drags work).
    havel_cpp_on_pointer_decoration_motion(server->cpp_server,
                                           (int)server->cursor->x,
                                           (int)server->cursor->y);
    havel_cpp_on_pointer_motion(server->cpp_server, server->cursor->x, server->cursor->y);
    process_cursor_motion(server, event->time_msec);
}

static void server_cursor_motion_absolute(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, cursor_motion_absolute);
    struct wlr_pointer_motion_absolute_event *event = data;
    
    wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x, event->y);
    havel_cpp_on_pointer_motion(server->cpp_server, server->cursor->x, server->cursor->y);
    process_cursor_motion(server, event->time_msec);
}

static void server_cursor_button(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, cursor_button);
    struct wlr_pointer_button_event *event = data;

    // Screen lock: no pointer event may reach a client while locked.
    // Swallow presses before the seat notify; releases drop too so the
    // (never-delivered) press has no stray release.
    if (server->cpp_server && havel_cpp_is_screen_locked(server->cpp_server)) {
        return;
    }

    // Hit test FIRST: Meta+drag and click-to-focus must work even when an
    // overlay plugin later claims the click. The old order ran the plugin
    // consumption check before the grab setup, which let a plugin swallow
    // title-bar clicks and killed window dragging entirely (observed live).
    bool consumed_by_overlay = false;
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED &&
        server->cpp_server &&
        havel_cpp_on_pointer_button_consumed(server->cpp_server, event->button,
                                             server->cursor->x, server->cursor->y)) {
        consumed_by_overlay = true;
    }

    if (!consumed_by_overlay) {
        wlr_seat_pointer_notify_button(server->seat, event->time_msec, event->button, event->state);
    }

    // Process desktop events
    if (!consumed_by_overlay) {
        havel_cpp_process_desktop_mouse(server->cpp_server, event->button,
                                        event->state == WL_POINTER_BUTTON_STATE_PRESSED,
                                        (int)server->cursor->x, (int)server->cursor->y);
    }

    if (event->state != WL_POINTER_BUTTON_STATE_PRESSED) {
        // Button released - end interactive move/resize
        if (server->grab.mode != INTERACTIVE_NONE) {
            LOG_INFO("[Cursor] Interactive %s ended",
                     server->grab.mode == INTERACTIVE_MOVE ? "move" : "resize");
            server->grab.view = NULL;
            server->grab.mode = INTERACTIVE_NONE;
        }
        // Notify decoration plugin of button release
        havel_cpp_on_pointer_decoration_button(server->cpp_server, event->button, false,
                                               (int)server->cursor->x, (int)server->cursor->y);
        havel_cpp_on_pointer_button(server->cpp_server, event->button, false, server->cursor->x, server->cursor->y);
        return;
    }

    // Check for Meta (Mod4) modifier for move/resize
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    uint32_t mods = keyboard ? keyboard->modifiers.depressed : 0;
    bool meta_pressed = (mods & (1 << 6)) != 0;  // Mod4 = Meta/Windows key

    // Hit test for surface under cursor
    double sx = 0, sy = 0;
    struct wlr_surface *surface = consumed_by_overlay
        ? NULL
        : seat_surface_at(server, server->cursor->x, server->cursor->y, &sx, &sy);

    if (surface) {
        // Get the view from the surface
        struct wlr_xdg_surface *xdg_surface = wlr_xdg_surface_try_from_wlr_surface(surface);
        struct havel_xdg_view *xdg_view = xdg_surface ? (struct havel_xdg_view*)xdg_surface->data : NULL;

        if (xdg_view) {
            // Focus the view
            if (xdg_view->xdg_surface && xdg_view->xdg_surface->toplevel) {
                wlr_xdg_toplevel_set_activated(xdg_view->xdg_surface->toplevel, true);
            }
            if (xdg_view->scene_tree) {
                wlr_scene_node_raise_to_top(&xdg_view->scene_tree->node);
            }
            // CRITICAL: Give keyboard focus
            keyboard = wlr_seat_get_keyboard(server->seat);
            if (keyboard) {
                wlr_seat_keyboard_notify_enter(server->seat, surface,
                    keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
            }
            LOG_DEBUG("[FOCUS] XDG surface focused");
            
            // Meta+click for move/resize (compositor-driven, manual scene node manipulation)
            if (meta_pressed) {
                if (event->button == BTN_LEFT) {
                    // Meta+Left = Move
                    LOG_INFO("[Cursor] Meta+Left: Starting manual window move");
                    server->grab.view = xdg_view;
                    server->grab.mode = INTERACTIVE_MOVE;
                    server->grab.start_x = server->cursor->x;
                    server->grab.start_y = server->cursor->y;
                    server->grab.view_start_x = xdg_view->scene_tree->node.x;
                    server->grab.view_start_y = xdg_view->scene_tree->node.y;
                } else if (event->button == BTN_RIGHT) {
                    // Meta+Right = Resize
                    LOG_INFO("[Cursor] Meta+Right: Starting manual window resize");
                    server->grab.view = xdg_view;
                    server->grab.mode = INTERACTIVE_RESIZE;
                    server->grab.start_x = server->cursor->x;
                    server->grab.start_y = server->cursor->y;
                    // Get current size from xdg surface geometry
                    struct wlr_box geo = xdg_view->xdg_surface->current.geometry;
                    server->grab.view_start_w = geo.width > 0 ? geo.width : 800;
                    server->grab.view_start_h = geo.height > 0 ? geo.height : 600;
                }
                return;  // Don't process further for Meta+click
            }
        }

        // Also check XWayland
        if (!xdg_view && server->xwayland) {
            struct wlr_xwayland_surface *xsurface = wlr_xwayland_surface_try_from_wlr_surface(surface);
            if (xsurface && xsurface->data) {
                struct havel_xwayland_view *xwayland_view = (struct havel_xwayland_view*)xsurface->data;
                wlr_xwayland_surface_activate(xsurface, true);
                wlr_scene_node_raise_to_top(&xwayland_view->scene_tree->node);
                // CRITICAL: Give keyboard focus
                keyboard = wlr_seat_get_keyboard(server->seat);
                if (keyboard) {
                    wlr_seat_keyboard_notify_enter(server->seat, surface,
                        keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
                }
                LOG_DEBUG("[FOCUS] XWayland surface focused");
            }
        }
    }

    // Notify decoration plugin of button press (for click handling)
    havel_cpp_on_pointer_decoration_button(server->cpp_server, event->button, true,
                                           (int)server->cursor->x, (int)server->cursor->y);
    havel_cpp_on_pointer_button(server->cpp_server, event->button, true, server->cursor->x, server->cursor->y);
}

static void server_cursor_axis(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, cursor_axis);
    struct wlr_pointer_axis_event *event = data;
    // Locked: scroll belongs to the lock screen, not to clients.
    if (server->cpp_server && havel_cpp_is_screen_locked(server->cpp_server)) {
        return;
    }
    wlr_seat_pointer_notify_axis(server->seat, event->time_msec, event->orientation,
        event->delta, event->delta_discrete, event->source, event->relative_direction);


    // Forward scroll to plugins too: the seat notification above only
    // reaches the focused client. Plugins (Alt-Tab grid, hot corners)
    // consume wheel as scroll ticks - positive vertical delta = down.
    if (event->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        havel_cpp_on_pointer_axis(server->cpp_server, 0.0, event->delta);
    } else if (event->orientation == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        havel_cpp_on_pointer_axis(server->cpp_server, event->delta, 0.0);
    }
}

static void server_cursor_frame(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, cursor_frame);
    wlr_seat_pointer_notify_frame(server->seat);
}

// A client asked for a cursor surface (wl_pointer.set_cursor). Any client
// can send this, so only honour the one that currently has pointer focus.
// wlr_cursor then shows it on whichever output the pointer is on -
// hardware cursor plane where the backend has one, wlroots' software
// cursor otherwise.
static void seat_request_set_cursor(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, request_set_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *event = data;
    if (event->seat_client == server->seat->pointer_state.focused_client) {
        wlr_cursor_set_surface(server->cursor, event->surface,
                               event->hotspot_x, event->hotspot_y);
    }
}

// A client asked for a named cursor shape (cursor-shape-v1): "text",
// "ew-resize", ... - same focus check, then the theme provides the image.
static void cursor_shape_request_set_shape(struct wl_listener *listener, void *data) {
    struct havel_wlr_server *server = wl_container_of(listener, server, request_set_shape);
    struct wlr_cursor_shape_manager_v1_request_set_shape_event *event = data;
    if (event->seat_client == server->seat->pointer_state.focused_client) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr,
                               wlr_cursor_shape_v1_name(event->shape));
    }
}

// ============================================================================
// Server Lifecycle
// ============================================================================

havel_wlr_server_t* havel_wlr_create(void) {
    // Initialize logger first
    logger_init(LOG_DEBUG);
    
    wlr_log_init(WLR_DEBUG, NULL);

    struct havel_wlr_server *server_local = calloc(1, sizeof(*server));
    server = server_local;  // Set global server pointer for overlay access

    wl_list_init(&server->outputs);
    wl_list_init(&server->layer_surfaces);
    wl_list_init(&g_deco_trees);
    server->active_workspace = 0;
    server->grab.mode = INTERACTIVE_NONE;  // Initialize grab state
    server->compositing_enabled = true;

    LOG_DEBUG("Initializing havel_wlr_server");

    // Register callbacks before creating C++ server
    havel_cpp_register_view_callbacks(
        cpp_impl_view_set_position,
        cpp_impl_view_set_size,
        cpp_impl_view_focus,
        cpp_impl_view_raise,
        cpp_impl_view_get_geometry,
        cpp_impl_view_close,
        cpp_impl_view_set_fullscreen,
        cpp_impl_view_minimize
    );
    havel_cpp_register_workspace_callbacks(
        cpp_impl_workspace_arrange,
        cpp_impl_workspace_set_active
    );
    havel_cpp_register_server_callbacks(
        cpp_impl_server_quit,
        cpp_impl_server_spawn
    );

    // Create C++ server
    server->cpp_server = havel_cpp_server_create();
    havel_cpp_server_set_native_handle(server->cpp_server, server);
    
    // Initialize performance metrics
    server->frame_count = 0;
    server->current_fps = 0.0f;
    server->startup_time = get_monotonic_time_ms();

    server->display = wl_display_create();
    if (!server->display) {
        havel_cpp_server_destroy(server->cpp_server);
        free(server);
        return NULL;
    }

    server->backend = wlr_backend_autocreate(wl_display_get_event_loop(server->display), &server->session);
    if (!server->backend) {
        wl_display_destroy(server->display);
        havel_cpp_server_destroy(server->cpp_server);
        free(server);
        return NULL;
    }

    if (server->session) {
        LOG_INFO("[SESSION] Session acquired (for VT switching)");
        // Outputs often first appear while the session is NOT yet
        // VT-active (native DRM: the previous VT's X server still holds
        // DRM master); their enable commits fail EPERM. Retry them when
        // the session activates. See session_active_cb.
        server->session_active.notify = session_active_cb;
        wl_signal_add(&server->session->events.active, &server->session_active);
    } else {
        LOG_WARN("[SESSION] No session available (VT switching disabled)");
    }

    server->renderer = wlr_renderer_autocreate(server->backend);
    if (!server->renderer) {
        LOG_ERROR("[RENDERER] Failed to create renderer (no GPU/DRM access)");
        LOG_ERROR("[RENDERER] Try setting WLR_RENDERER=pixman for software rendering");
        LOG_ERROR("[RENDERER] Or ensure you have proper GPU drivers installed");
        wlr_backend_destroy(server->backend);
        wl_display_destroy(server->display);
        havel_cpp_server_destroy(server->cpp_server);
        free(server);
        return NULL;
    }

    wlr_renderer_init_wl_display(server->renderer, server->display);

    // Initialize text input manager (IME support)
    // This requires wl_display to be created
    havel_cpp_server_init_text_input(server->cpp_server, server->display);

    // Initialize desktop manager
    havel_cpp_init_desktop(server->cpp_server);

    // Initialize window group manager
    havel_cpp_init_window_groups(server->cpp_server);

    // Initialize screen capture (PipeWire/screencopy)
    // This requires wl_display and output_layout to be created
    // Will be initialized after output_layout creation

    server->allocator = wlr_allocator_autocreate(server->backend, server->renderer);
    if (!server->allocator) {
        LOG_ERROR("[ALLOCATOR] Failed to create allocator");
        LOG_ERROR("[ALLOCATOR] This usually means no DRM/GPU access is available");
        LOG_ERROR("[ALLOCATOR] Try:");
        LOG_ERROR("[ALLOCATOR]   - Running on a real GPU with proper drivers");
        LOG_ERROR("[ALLOCATOR]   - Setting WLR_RENDERER=pixman for software rendering");
        LOG_ERROR("[ALLOCATOR]   - Using WLR_BACKENDS=x11 or wayland for nested mode");
        wlr_backend_destroy(server->backend);
        wl_display_destroy(server->display);
        havel_cpp_server_destroy(server->cpp_server);
        free(server);
        return NULL;
    }
    LOG_INFO("[ALLOCATOR] Allocator created successfully");
    
    // (No loading-screen update here: the loading screen is only
    // created further down, after the overlay layer exists - status
    // calls this early were dead code, and their labels described work
    // that had already finished: "Creating allocator" ran after the
    // allocator was created.)
    server->compositor = wlr_compositor_create(server->display, 5, server->renderer);
    struct wlr_subcompositor *sub = wlr_subcompositor_create(server->display);
    fprintf(stderr, "subcompositor_create: %p\n", (void *)sub);
    // wl_shm is auto-created by wlroots 0.20 with renderer - don't create twice
    wlr_data_device_manager_create(server->display);

    server->output_layout = wlr_output_layout_create(server->display);
    server->scene = wlr_scene_create();

    // Make the scene follow the output layout. Without this the scene has
    // no idea where each output sits: every scene_output renders from
    // (0,0), so on a multi-monitor setup anything positioned in layout
    // coordinates - windows AND overlays - is drawn off-screen (observed
    // live on a two-output headless boot: the layout is 2560 wide, windows
    // were positioned at x=2801, and nothing from the second monitor
    // reached the capture). Single-output boots never noticed because
    // (0,0) is correct there. wlroots keeps scene_output positions in sync
    // from here on, including output moves.
    server->scene_output_layout =
        wlr_scene_attach_output_layout(server->scene, server->output_layout);

    // Background rect: created as the scene's FIRST child (bottom z),
    // before any workspace tree, so the wallpaper plugin's color
    // renders behind everything. Sized per-output in output_frame.
    {
        float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        server->bg_rect = wlr_scene_rect_create(
            &server->scene->tree, 1, 1, black);
    }

    // Wallpaper tree: second child of the scene (after bg_rect, before
    // the workspace trees), so an image wallpaper lands behind windows.
    server->wallpaper_tree = wlr_scene_tree_create(&server->scene->tree);

    // Screencopy protocol: one line, unlocks grim / wf-recorder /
    // xdg-desktop-portal-wlr screen sharing. (The old C++ ScreenCapture /
    // PipeWireStream / DesktopPortal stack never ran - its bridge calls
    // were commented out and HAVE_PIPEWIRE was never defined by the
    // build - and was removed 2026-09. This is the real, supported path.)
    if (wlr_screencopy_manager_v1_create(server->display)) {
        LOG_INFO("[ScreenCapture] wlr-screencopy-v1 protocol created");
    } else {
        LOG_WARN("[ScreenCapture] Failed to create wlr-screencopy-v1 protocol");
    }

    // ext-image-copy-capture v1: the modern screen capture path, and the
    // protocol portal backends actually use (xdg-desktop-portal-wlr).
    // wlroots 0.20 deprecates wlr-screencopy-v1, so both are created -
    // screencopy for grim, ext-image-copy-capture for the portal.
    server->ext_output_capture_source_manager =
        wlr_ext_output_image_capture_source_manager_v1_create(server->display, 1);
    if (server->ext_output_capture_source_manager) {
        LOG_INFO("[ScreenCapture] ext_output_image_capture_source_manager_v1 created");
    } else {
        LOG_WARN("[ScreenCapture] ext_output_image_capture_source_manager_v1 failed");
    }
    server->ext_image_copy_capture_manager =
        wlr_ext_image_copy_capture_manager_v1_create(server->display, 1);
    if (server->ext_image_copy_capture_manager) {
        server->new_capture_session.notify = server_new_capture_session;
        wl_signal_add(&server->ext_image_copy_capture_manager->events.new_session,
                      &server->new_capture_session);
        LOG_INFO("[ScreenCapture] ext_image_copy_capture_manager_v1 created");
    } else {
        LOG_WARN("[ScreenCapture] ext_image_copy_capture_manager_v1 failed");
    }

    // Background color is now handled by wallpaper plugin via output_frame handler
    // No static background rect needed - plugin draws per-output backgrounds

    // Create global workspace trees (shared across all outputs)
    for (uint32_t i = 0; i < HAVEL_WORKSPACE_COUNT; ++i) {
        server->workspaces[i] = wlr_scene_tree_create(&server->scene->tree);
        // Enable only active workspace initially
        wlr_scene_node_set_enabled(&server->workspaces[i]->node, (i == server->active_workspace));
        LOG_INFO("[WORKSPACE] Global workspace %u tree created, enabled=%d", i, (i == server->active_workspace));
    }

    // Create overlay layer (raised to top for Alt-Tab, Overview, etc.)
    server->overlay_layer = wlr_scene_tree_create(&server->scene->tree);
    wlr_scene_node_raise_to_top(&server->overlay_layer->node);
    wlr_scene_node_set_enabled(&server->overlay_layer->node, true);  // ENABLED for testing
    LOG_INFO("[Overlay] Overlay layer created (ENABLED for testing)");

    // Initialize loading screen (before outputs are created)
    loading_screen_init(server->overlay_layer, wl_display_get_event_loop(server->display));
    
    // Show loading screen
    if (loading_screen_get_config()->enabled) {
        loading_screen_show();
        loading_screen_set_status("Initializing compositor...");
        loading_screen_set_progress(10);
    }

    // Pass overlay layer to C++ server for plugin rendering
    havel_cpp_server_set_overlay_layer(server->cpp_server, server->overlay_layer);

    // Create XDG output manager (required by waybar and other clients)
    wlr_xdg_output_manager_v1_create(server->display, server->output_layout);
    LOG_INFO("[XDG Output] xdg_output_manager_v1 created");

    server->xdg_shell = wlr_xdg_shell_create(server->display, 7);
    // wp_viewporter: video players (mpv's wlshm/dmabuf VOs, Firefox,
    // Chromium) crop/scale their surfaces through it, and refuse to start
    // without it ("Compositor doesn't support the required wp_viewporter
    // protocol", observed).
    if (wlr_viewporter_create(server->display)) {
        LOG_INFO("[Viewporter] wp_viewporter created");
    } else {
        LOG_WARN("[Viewporter] failed to create wp_viewporter");
    }
    server->new_xdg_toplevel.notify = server_new_xdg_toplevel;
    wl_signal_add(&server->xdg_shell->events.new_toplevel, &server->new_xdg_toplevel);
    server->new_xdg_surface.notify = server_new_xdg_surface;
    wl_signal_add(&server->xdg_shell->events.new_surface, &server->new_xdg_surface);

    // Initialize layer-shell v1 (for waybar, notifications, etc.)
    server->layer_shell = wlr_layer_shell_v1_create(server->display, 1);
    if (!server->layer_shell) {
        LOG_WARN("[LayerShell] Failed to create layer_shell_v1");
    } else {
        LOG_INFO("[LayerShell] layer_shell_v1 initialized");
        server->new_layer_surface.notify = server_new_layer_surface;
        wl_signal_add(&server->layer_shell->events.new_surface, &server->new_layer_surface);
    }

    // Create XDG decoration manager (for server-side window decorations)
    struct wlr_server_decoration_manager *kde_decoration_manager =
        wlr_server_decoration_manager_create(server->display);
    if (kde_decoration_manager) {
        // GTK/KDE clients otherwise accept the protocol's initial NONE mode
        // and draw CSD underneath our SSD titlebar (observed with nemo).
        wlr_server_decoration_manager_set_default_mode(kde_decoration_manager,
            WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);
    }
    LOG_INFO("[Decoration] server_decoration_manager created (default SSD)");
    server->xdg_decoration_manager = wlr_xdg_decoration_manager_v1_create(server->display);
    if (server->xdg_decoration_manager) {
        server->new_toplevel_decoration.notify = server_new_toplevel_decoration;
        wl_signal_add(&server->xdg_decoration_manager->events.new_toplevel_decoration,
                      &server->new_toplevel_decoration);
        LOG_INFO("[Decoration] xdg-decoration-v1 manager created (SSD mode)");
    }

    // Create XDG activation manager (for window activation/urgency hints)
    wlr_xdg_activation_v1_create(server->display);
    LOG_INFO("[Activation] xdg_activation_v1 created");

    // Create primary selection device manager (for clipboard)
    wlr_primary_selection_v1_device_manager_create(server->display);
    LOG_INFO("[Primary Selection] primary_selection_v1_device_manager created");

    // Create output management v1 (for dynamic output configuration via wlr-randr)
    wlr_output_manager_v1_create(server->display);
    LOG_INFO("[Output Management] output_manager_v1 created (wlr-randr support)");

    // Note: output_power_manager_v1 requires wlr-protocols >= 1.21
    // Power management available via gamma control in the meantime

    // Initialize gamma control v1 manager
    server->gamma_control_manager = wlr_gamma_control_manager_v1_create(server->display);
    if (!server->gamma_control_manager) {
        LOG_WARN("[Gamma] Failed to create gamma_control_manager_v1");
    } else {
        LOG_INFO("[Gamma] gamma_control_manager_v1 initialized");
    }

    // Create foreign toplevel manager v1 (for taskbars, window switchers like waybar)
    server->foreign_toplevel_manager = wlr_foreign_toplevel_manager_v1_create(server->display);
    if (server->foreign_toplevel_manager) {
        LOG_INFO("[Foreign Toplevel] foreign_toplevel_manager_v1 created (waybar taskbar support)");
    }

    // Create pointer constraints v1 (for games - confine cursor)
    server->pointer_constraints = wlr_pointer_constraints_v1_create(server->display);
    if (server->pointer_constraints) {
        LOG_INFO("[Pointer Constraints] pointer_constraints_v1 created (game cursor confinement)");
        server->pointer_constraint.notify = handle_pointer_constraint;
        wl_signal_add(&server->pointer_constraints->events.new_constraint, &server->pointer_constraint);
    }

    // Create relative pointer manager v1 (for games - relative mouse motion)
    server->relative_pointer_manager = wlr_relative_pointer_manager_v1_create(server->display);
    if (server->relative_pointer_manager) {
        LOG_INFO("[Relative Pointer] relative_pointer_manager_v1 created (game mouse support)");
    }

    // Create idle inhibit manager v1 (prevent screensaver during video playback)
    server->idle_inhibit_manager = wlr_idle_inhibit_v1_create(server->display);
    if (server->idle_inhibit_manager) {
        LOG_INFO("[Idle Inhibit] idle_inhibit_v1 created (video playback support)");
    }

    // Create idle notifier v1 (screensaver support)
    server->idle_notifier = wlr_idle_notifier_v1_create(server->display);
    if (server->idle_notifier) {
        LOG_INFO("[Idle Notify] idle_notifier_v1 created (screensaver support)");
    }

    // Create virtual pointer manager v1 (remote desktop control)
    server->virtual_pointer_manager = wlr_virtual_pointer_manager_v1_create(server->display);
    if (server->virtual_pointer_manager) {
        server->new_virtual_pointer.notify = server_new_virtual_pointer;
        wl_signal_add(&server->virtual_pointer_manager->events.new_virtual_pointer,
                      &server->new_virtual_pointer);
        LOG_INFO("[Virtual Pointer] virtual_pointer_manager_v1 created (remote desktop)");
    }

    // Create virtual keyboard manager v1 (input injection - lets test
    // clients drive the full key dispatch chain; also the remote-desktop
    // path). Virtual keyboards surface via the manager's own signal,
    // not backend new_input.
    server->virtual_keyboard_manager = wlr_virtual_keyboard_manager_v1_create(server->display);
    if (server->virtual_keyboard_manager) {
        server->new_virtual_keyboard.notify = server_new_virtual_keyboard;
        wl_signal_add(&server->virtual_keyboard_manager->events.new_virtual_keyboard,
                      &server->new_virtual_keyboard);
        LOG_INFO("[Virtual Keyboard] virtual_keyboard_manager_v1 created (input injection)");
    }

    // Data control manager v1 (clipboard management) is created AFTER the
    // seat below: wlroots enumerates the seats that exist when the manager
    // is created and installs one device per seat. Created here (112 lines
    // before), the seat never got a device, so a clipboard manager's
    // set_selection was accepted and then silently dropped - the offer
    // arrived but the source's send was never forwarded (observed:
    // wlclip set exit 0, recv timing out with the source alive).

    // Create input method manager v2 (IME support)
    server->input_method_manager = wlr_input_method_manager_v2_create(server->display);
    if (server->input_method_manager) {
        LOG_INFO("[Input Method] input_method_manager_v2 created (IME support)");
    }

    // Create text input manager v3 (text input for IME)
    server->text_input_manager = wlr_text_input_manager_v3_create(server->display);
    if (server->text_input_manager) {
        LOG_INFO("[Text Input] text_input_manager_v3 created (text input)");
    }

    // Create cursor shape manager v1 (cursor shape customization)
    server->cursor_shape_manager = wlr_cursor_shape_manager_v1_create(server->display, 1);
    if (server->cursor_shape_manager) {
        LOG_INFO("[Cursor Shape] cursor_shape_manager_v1 created (cursor themes)");
    }

    // Create Linux DMA-BUF v1 (hardware buffer sharing)
    // create_with_renderer: passing NULL feedback to _create makes
    // wlroots build default feedback from nothing and crashes under
    // software renderers (pixman) - the header mandates the renderer
    // variant for wlr_renderer compositors.
    if (wlr_renderer_get_drm_fd(server->renderer) < 0) {
        // pixman and other software renderers expose no DRM FD, so the
        // DMA-BUF feedback that create_with_renderer builds from cannot be
        // initialised at all (wlroots logs "Failed to get renderer DRM FD"
        // and returns null - observed under WLR_RENDERER=pixman). Omitting
        // the global is the correct behaviour here; advertising it only to
        // fail it leaves clients hunting a protocol with no usable node.
        LOG_INFO("[Linux DMA-BUF] renderer exposes no DRM FD (pixman?) - "
                 "linux_dmabuf_v1 not created");
        server->linux_dmabuf = NULL;
    } else {
        // Version 4 is the version to advertise when DMA-BUF is available:
        // it introduced the feedback mechanism and deprecated the old
        // format/modifier events. Raising it does not make pixman work.
        server->linux_dmabuf = wlr_linux_dmabuf_v1_create_with_renderer(
            server->display, 4, server->renderer);
        if (server->linux_dmabuf) {
            LOG_INFO("[Linux DMA-BUF] linux_dmabuf_v1 created (version 4)");
        }
    }

    // Create presentation time (frame timing for video sync)
    server->presentation = wlr_presentation_create(server->display, server->backend, 1);
    if (server->presentation) {
        LOG_INFO("[Presentation] presentation_time created (video sync)");
    }


    // Create fractional scale manager v1 (high DPI scaling)
    server->fractional_scale_manager = wlr_fractional_scale_manager_v1_create(server->display, 1);
    if (server->fractional_scale_manager) {
        LOG_INFO("[Fractional Scale] fractional_scale_manager_v1 created (high DPI)");
    }

    // Create export DMA-BUF manager v1 (screen capture)
    server->export_dmabuf_manager = wlr_export_dmabuf_manager_v1_create(server->display);
    if (server->export_dmabuf_manager) {
        LOG_INFO("[Export DMA-BUF] export_dmabuf_manager_v1 created (screen capture)");
    }

    // Create color manager v1 (color calibration)
    // Options must be populated (renderer-derived lists, like labwc);
    // passing NULL crashes inside wlroots when it reads the option
    // arrays, and this wlroots version asserts against unsupported
    // features (icc_v2_v4, set_primaries). Parametric-only, perceptual
    // intent - verified under headless+pixman boot.
    {
        size_t tf_len = 0, prim_len = 0;
        enum wp_color_manager_v1_transfer_function *tfs =
            wlr_color_manager_v1_transfer_function_list_from_renderer(
                server->renderer, &tf_len);
        enum wp_color_manager_v1_primaries *prims =
            wlr_color_manager_v1_primaries_list_from_renderer(
                server->renderer, &prim_len);

        // Perceptual is required (wlroots asserts has_perceptual_render_intent)
        static const enum wp_color_manager_v1_render_intent intents[] = {
            WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL,
        };
        struct wlr_color_manager_v1_options opts = {0};
        opts.features.parametric = true;
        opts.render_intents = intents;
        opts.render_intents_len = sizeof(intents) / sizeof(intents[0]);
        opts.transfer_functions = tfs;
        opts.transfer_functions_len = tf_len;
        opts.primaries = prims;
        opts.primaries_len = prim_len;

        server->color_manager = wlr_color_manager_v1_create(
            server->display, 1, &opts);
        if (server->color_manager) {
            LOG_INFO("[Color Management] color_manager_v1 created (color calibration)");
        }

        free(tfs);
        free(prims);
    }

    // Create extended foreign toplevel list v1 (taskbar support)
    server->ext_foreign_toplevel_list = wlr_ext_foreign_toplevel_list_v1_create(server->display, 1);
    if (server->ext_foreign_toplevel_list) {
        LOG_INFO("[Foreign Toplevel List] ext_foreign_toplevel_list_v1 created (taskbar)");
    }

    // Eager xwayland (lazy=false): the lazy server spawns on first client
    // connect and proved unreliable here - it accepted the connection,
    // created the surface, then died ("Restarting Xwayland (lazy)" loop,
    // clients got "X connection broken" - observed live). An eager server
    // starts at compositor boot and stays up.
    //
    // NVIDIA proprietary: Xwayland glamor init aborts in libepoxy on this
    // stack ("No provider of eglGetCurrentContext found. Requires one of:
    // EGL 14"). Known NVIDIA+Xwayland glamor incompatibility (Pascal+).
    // Even with glamor disabled, swrast EGL calls can dispatch to
    // libEGL_nvidia and segfault in libnvidia-egl-gbm, so prefer the Mesa
    // EGL vendor for the Xwayland process. Overrides respect user settings
    // and are scoped to Xwayland's fork via idle-source ordering.
    struct havel_xwayland_env *xwayland_env = NULL;
    if (access("/proc/driver/nvidia/version", F_OK) == 0) {
        const char *old_no_glamor = getenv("XWAYLAND_NO_GLAMOR");
        const char *old_egl_vendor = getenv("__EGL_VENDOR_LIBRARY_FILENAMES");
        xwayland_env = calloc(1, sizeof(*xwayland_env));
        if (xwayland_env) {
            xwayland_env->old_no_glamor = old_no_glamor ? strdup(old_no_glamor) : NULL;
            xwayland_env->old_egl_vendor = old_egl_vendor ? strdup(old_egl_vendor) : NULL;
            if (!old_no_glamor) {
                setenv("XWAYLAND_NO_GLAMOR", "1", 1);
                LOG_INFO("[XWayland] NVIDIA driver detected, setting XWAYLAND_NO_GLAMOR=1 for Xwayland");
            }
            if (!old_egl_vendor &&
                access("/usr/share/glvnd/egl_vendor.d/50_mesa.json", F_OK) == 0) {
                setenv("__EGL_VENDOR_LIBRARY_FILENAMES",
                       "/usr/share/glvnd/egl_vendor.d/50_mesa.json", 1);
                LOG_INFO("[XWayland] NVIDIA driver detected, preferring Mesa EGL vendor for Xwayland");
            }
        }
    }

    server->xwayland = wlr_xwayland_create(server->display, server->compositor, false);
    if (xwayland_env) {
        // wlroots forks Xwayland in an idle source added by wlr_xwayland_create().
        // Adding ours afterwards makes it run right after the fork, restoring the
        // compositor env before any child apps are launched.
        wl_event_loop_add_idle(wl_display_get_event_loop(server->display),
                               restore_xwayland_env, xwayland_env);
    }
    if (server->xwayland) {
        server->new_xwayland_surface.notify = server_new_xwayland_surface;
        wl_signal_add(&server->xwayland->events.new_surface, &server->new_xwayland_surface);
        setenv("DISPLAY", server->xwayland->display_name, true);
    }

    server->new_output.notify = server_new_output;
    wl_signal_add(&server->backend->events.new_output, &server->new_output);

    server->seat = wlr_seat_create(server->display, "seat0");

    server->cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(server->cursor, server->output_layout);
    server->cursor_mgr = wlr_xcursor_manager_create(NULL, 24);
    setenv("XCURSOR_SIZE", "24", 1);

    // Show a cursor before any client asks for one. Without an image the
    // pointer was invisible: nothing in this compositor ever called
    // set_xcursor at startup, and the two events that carry cursor images
    // (seat request_set_cursor, shape manager request_set_shape) had no
    // listeners at all - so client-supplied cursors and named shapes were
    // dropped on the floor.
    wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "left_ptr");

    server->request_set_cursor.notify = seat_request_set_cursor;
    wl_signal_add(&server->seat->events.request_set_cursor, &server->request_set_cursor);

    if (server->cursor_shape_manager) {
        server->request_set_shape.notify = cursor_shape_request_set_shape;
        wl_signal_add(&server->cursor_shape_manager->events.request_set_shape,
                      &server->request_set_shape);
    }

    server->cursor_motion.notify = server_cursor_motion;
    wl_signal_add(&server->cursor->events.motion, &server->cursor_motion);

    server->cursor_motion_absolute.notify = server_cursor_motion_absolute;
    wl_signal_add(&server->cursor->events.motion_absolute, &server->cursor_motion_absolute);

    server->cursor_button.notify = server_cursor_button;
    wl_signal_add(&server->cursor->events.button, &server->cursor_button);

    server->cursor_axis.notify = server_cursor_axis;
    wl_signal_add(&server->cursor->events.axis, &server->cursor_axis);

    server->cursor_frame.notify = server_cursor_frame;
    wl_signal_add(&server->cursor->events.frame, &server->cursor_frame);

    server->new_input.notify = server_new_input;
    wl_signal_add(&server->backend->events.new_input, &server->new_input);

    // Selection plumbing: without these listeners the seat's
    // request_set_selection / request_set_primary_selection signals go
    // unhandled, so a data-control client (clipboard managers like copyq,
    // cliphist, wl-clipboard holders) sets a selection the compositor
    // then ignores - the clipboard appears empty to every other client.
    // wlroots itself installs default handling only via its seat setup
    // helpers; with a raw wlr_seat_create these events need our hand.
    server->request_set_selection.notify = seat_request_set_selection;
    wl_signal_add(&server->seat->events.request_set_selection, &server->request_set_selection);
    server->request_set_primary_selection.notify = seat_request_set_primary_selection;
    wl_signal_add(&server->seat->events.request_set_primary_selection,
                  &server->request_set_primary_selection);

    // Data control manager v1 (clipboard managers) AFTER the seat, so the
    // device is attached to this seat's selection events.
    server->data_control_manager = wlr_data_control_manager_v1_create(server->display);
    if (server->data_control_manager) {
        LOG_INFO("[Data Control] data_control_manager_v1 created (clipboard history)");
    }

    // Update loading screen - almost ready
    if (loading_screen_is_visible()) {
        loading_screen_set_status("Finalizing initialization...");
        loading_screen_set_progress(90);
    }

    return server;
}

void havel_wlr_destroy(havel_wlr_server_t *server) {
    if (!server) return;

    if (server->display) {
        wl_display_destroy_clients(server->display);
    }

    if (server->backend) {
        wlr_backend_destroy(server->backend);
    }

    if (server->display) {
        wl_display_destroy(server->display);
    }

    havel_cpp_server_destroy(server->cpp_server);
    free(server);
}

// IPC fd sources on the display event loop. The timer-based service
// proved fragile on this system's timerfd-based libwayland: under render
// load the timer expired once, was never read, and never re-armed
// (fdinfo: it_value=(0,0), ticks=1; the callback stopped firing the
// moment a rendering client connected - live breakpoints). Level-triggered
// fd sources do not lose events, so the IPC sockets themselves drive
// processEvents; the timer and frame-path calls stay as extra sweeps.
#define IPC_FD_SOURCES_MAX 64
static struct wl_event_loop *g_ipc_loop = NULL;
static havel_wlr_server_t *g_ipc_ctx = NULL;
static struct wl_event_source *g_ipc_fd_src[IPC_FD_SOURCES_MAX];
static int g_ipc_fd_num[IPC_FD_SOURCES_MAX];

static int ipc_fd_event(int fd, uint32_t mask, void *data) {
    (void)mask; (void)data;
    struct havel_wlr_server *server = g_ipc_ctx;
    if (!server || !server->cpp_server) return 0;

    // Guard against fd-number collisions: evdev-style fd reuse means a
    // stale source (its close notify missed somewhere) can fire for a
    // fd that now belongs to someone else - observed live: this handler
    // received a wayland client's fd whose events it swallowed while
    // the real wl_client source starved (libwayland's epoll add failed
    // EEXIST against our stale registration). If the fd is no longer an
    // IPC fd, drop the stale source and stay silent - the current owner
    // gets its own events once our stale registration is gone.
    int ipc_fds[IPC_FD_SOURCES_MAX];
    int n = havel_cpp_ipc_fds(server->cpp_server, ipc_fds, IPC_FD_SOURCES_MAX);
    bool ours = false;
    for (int i = 0; i < n; i++) {
        if (ipc_fds[i] == fd) { ours = true; break; }
    }
    if (!ours) {
        LOG_WARN("[IPC] fd %d readable but not an IPC fd anymore (stale "
                 "source after fd reuse) - removing", fd);
        havel_wlr_notify_ipc_fd(fd, 0);
        return 0;
    }

    havel_cpp_process_ipc_events(server->cpp_server);
    return 0;
}

// Called by the C++ IPCServer (accept path adds, disconnect removes).
// No-op until the display loop exists (IPC starts before havel_wlr_run;
// havel_wlr_run registers the pre-existing fds itself).
void havel_wlr_notify_ipc_fd(int fd, int added) {
    if (fd < 0 || !g_ipc_loop) return;
    if (added) {
        // Dedup: an fd number must never hold two of our sources - the
        // second epoll_ctl would fail EEXIST and leave a source that
        // never fires while its fd's events go elsewhere (see the stale
        // guard in ipc_fd_event).
        for (int i = 0; i < IPC_FD_SOURCES_MAX; i++) {
            if (g_ipc_fd_src[i] && g_ipc_fd_num[i] == fd) {
                wl_event_source_remove(g_ipc_fd_src[i]);
                g_ipc_fd_src[i] = NULL;
                g_ipc_fd_num[i] = -1;
                break;
            }
        }
        for (int i = 0; i < IPC_FD_SOURCES_MAX; i++) {
            if (!g_ipc_fd_src[i]) {
                g_ipc_fd_num[i] = fd;
                g_ipc_fd_src[i] = wl_event_loop_add_fd(
                    g_ipc_loop, fd, WL_EVENT_READABLE, ipc_fd_event, NULL);
                break;
            }
        }
    } else {
        for (int i = 0; i < IPC_FD_SOURCES_MAX; i++) {
            if (g_ipc_fd_src[i] && g_ipc_fd_num[i] == fd) {
                wl_event_source_remove(g_ipc_fd_src[i]);
                g_ipc_fd_src[i] = NULL;
                g_ipc_fd_num[i] = -1;
                break;
            }
        }
    }
}

// Repeating event-loop timer: services IPC even when no frames are
// scheduled (idle compositor stops requesting frames once damage dries
// up - see the add_timer call site in havel_wlr_run).
static struct wl_event_source *g_ipc_timer = NULL;

static int ipc_timer_event(void *data) {
    havel_wlr_server_t *server = (havel_wlr_server_t *)data;
    if (server && server->cpp_server) {
        havel_cpp_process_ipc_events(server->cpp_server);
    }
    // Explicit re-arm. Returning the delay from the callback is the
    // documented re-arm mechanism, but this system's timerfd-based
    // libwayland fired the callback exactly ONCE and never again
    // (observed live: gdb breakpoint hit at +50ms, then silence for
    // 40s; epoll kept waiting with timeout=-1). The explicit
    // wl_event_source_timer_update() works on both implementations.
    if (g_ipc_timer) {
        wl_event_source_timer_update(g_ipc_timer, 50);
    }
    return 0;
}

int havel_wlr_run(havel_wlr_server_t *server) {
    if (!server) return 1;

    // Set global pointer for quit functionality
    g_running_server = server;

    const char *socket = wl_display_add_socket_auto(server->display);
    if (!socket) {
        LOG_ERROR("Failed to create wayland socket");
        return 1;
    }

    if (!wlr_backend_start(server->backend)) {
        LOG_ERROR("Failed to start backend");
        return 1;
    }


    setenv("WAYLAND_DISPLAY", socket, true);
    LOG_INFO("=== Havel Compositor running on %s ===", socket);
    printf("Havel Compositor running on %s\n", socket);

    // Self-injection keyboard: persistent virtual keyboard over a
    // background connection to our own socket. The background roundtrip
    // completes once the event loop below starts dispatching.
    havel_self_kbd_start();

    // Hide loading screen once compositor is fully running
    if (loading_screen_is_visible()) {
        loading_screen_set_progress(100);
        loading_screen_set_status("Ready!");
        
        // Auto-hide after 1 second
        struct LoadingScreenConfig* config = loading_screen_get_config();
        config->timeout_ms = 1000;
        loading_screen_start_timer();
    }

    // IPC liveness: processEvents is also driven from output_frame and
    // from fd sources on the loop (see havel_wlr_notify_ipc_fd above -
    // the reliable path). The repeating timer stays as an extra sweep
    // for the fully-idle case; its callback-return re-arm does not work
    // on this timerfd-based libwayland (fires once then stops under
    // load - observed), hence the explicit timer_update re-arm.
    g_ipc_loop = wl_display_get_event_loop(server->display);
    g_ipc_ctx = server;
    {
        int fds[IPC_FD_SOURCES_MAX];
        int n = havel_cpp_ipc_fds(server->cpp_server, fds, IPC_FD_SOURCES_MAX);
        for (int i = 0; i < n; i++) {
            havel_wlr_notify_ipc_fd(fds[i], 1);
        }
    }
    g_ipc_timer = wl_event_loop_add_timer(g_ipc_loop, ipc_timer_event, server);
    if (g_ipc_timer) {
        wl_event_source_timer_update(g_ipc_timer, 50);
    } else {
        LOG_ERROR("Failed to add IPC timer - IPC only serviced on frame ticks");
    }

    wl_display_run(server->display);
    
    // Clear global pointer
    g_running_server = NULL;
    
    LOG_INFO("Havel Compositor shutting down");
    return 0;
}

// ============================================================================
// Gamma/Temperature/Brightness Control (COMBINED LUT)
// ============================================================================

/**
 * Convert color temperature (Kelvin) to RGB multipliers.
 * Uses simplified Planckian locus approximation.
 */
static void kelvin_to_rgb_mult(int kelvin, float *r_mult, float *g_mult, float *b_mult) {
    float temp = kelvin / 100.0f;
    float r, g, b;

    // Red channel
    if (temp <= 66.0f) {
        r = 1.0f;
    } else {
        r = 1.294f * powf(temp - 60.0f, -0.133f);
    }

    // Green channel
    if (temp <= 66.0f) {
        g = 0.994f * powf(temp, 0.170f);
    } else {
        g = 1.129f * powf(temp - 60.0f, -0.082f);
    }

    // Blue channel
    if (temp >= 66.0f) {
        b = 1.0f;
    } else if (temp <= 19.0f) {
        b = 0.0f;
    } else {
        b = 0.543f * powf(temp - 10.0f, 0.443f);
    }

    // Clamp multipliers to valid range
    *r_mult = fmaxf(0.0f, fminf(1.0f, r));
    *g_mult = fmaxf(0.0f, fminf(1.0f, g));
    *b_mult = fmaxf(0.0f, fminf(1.0f, b));
}

/**
 * Generate and apply combined gamma LUT.
 * Combines: gamma_curve × brightness × temperature_rgb
 * 
 * Safety:
 * - Allocates LUT once per output (not per-frame)
 * - Clamps values to [0, 1] before 16-bit cast to prevent overflow
 * - Uses dirty flag to avoid redundant regeneration
 * 
 * wlroots 0.20 API: Uses wlr_output_state to apply gamma LUT
 */
static void havel_output_apply_gamma(struct havel_output *output) {
    if (!output || !output->output) return;

    size_t gamma_size = wlr_output_get_gamma_size(output->output);
    if (gamma_size == 0 || gamma_size != output->gamma_ramp_size) {
        return;  // Output doesn't support gamma or size mismatch
    }

    if (!output->gamma_ramp_red || !output->gamma_ramp_green || !output->gamma_ramp_blue) {
        return;  // LUT buffers not allocated
    }

    // Calculate RGB multipliers from temperature
    float r_mult, g_mult, b_mult;
    kelvin_to_rgb_mult(output->temperature, &r_mult, &g_mult, &b_mult);

    // Generate combined LUT: gamma_curve(value) × brightness × temperature_rgb
    float inv_gamma = 1.0f / output->gamma;

    for (size_t i = 0; i < gamma_size; i++) {
        // Normalize to [0, 1]
        float value = (float)i / (float)(gamma_size - 1);

        // Apply gamma correction
        value = powf(value, inv_gamma);

        // Apply brightness
        value *= output->brightness;

        // CRITICAL: Clamp BEFORE converting to 16-bit to prevent overflow
        // This handles cases where brightness > 1.0 or gamma < 1.0
        value = fmaxf(0.0f, fminf(1.0f, value));

        // Apply temperature multipliers and clamp again
        float r_value = fmaxf(0.0f, fminf(1.0f, value * r_mult));
        float g_value = fmaxf(0.0f, fminf(1.0f, value * g_mult));
        float b_value = fmaxf(0.0f, fminf(1.0f, value * b_mult));

        // Convert to 16-bit (safe now after clamping)
        output->gamma_ramp_red[i] = (uint16_t)(r_value * 0xFFFF);
        output->gamma_ramp_green[i] = (uint16_t)(g_value * 0xFFFF);
        output->gamma_ramp_blue[i] = (uint16_t)(b_value * 0xFFFF);
    }


    // Apply LUT via wlroots 0.20 gamma_control_v1 API
    if (!output->server->gamma_control_manager) {
        LOG_WARN("[OUTPUT] %s gamma_control_manager not available", output->output->name);
        return;
    }

    struct wlr_gamma_control_v1 *gamma_control = wlr_gamma_control_manager_v1_get_control(
        output->server->gamma_control_manager, output->output);

    if (gamma_control) {
        // wlroots 0.20 requires using wlr_output_state to apply gamma
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        
        // Set the gamma LUT via the gamma control
        if (wlr_gamma_control_v1_apply(gamma_control, &state)) {
            // Apply the output state to commit the gamma change
            wlr_output_commit_state(output->output, &state);
            LOG_DEBUG("[OUTPUT] %s gamma LUT applied (gamma=%.2f, temp=%dK, brightness=%.2f)",
                      output->output->name, output->gamma, output->temperature, output->brightness);
        } else {
            LOG_WARN("[OUTPUT] %s failed to apply gamma LUT", output->output->name);
        }
        
        wlr_output_state_finish(&state);
    } else {
        // No gamma control available, output may not support it
        LOG_DEBUG("[OUTPUT] %s no gamma control available, LUT generated but not applied",
                  output->output->name);
    }
}

// ---------------------------------------------------------------------------
// Monitor enumeration
//
// Walks server->outputs (the single list new_output appends to and
// output_destroy removes from) and reports each output's layout geometry.
// Sources of truth, in order:
//   name     - wlr_output->name, the backend-announced identifier
//   x,y,w,h  - wlr_output_layout_get_box, which already accounts for any
//              manual position, transform and mode set by placement
//   enabled  - wlr_output->enabled, the committed power state
//   primary  - output->is_primary, set once at insertion time
//
// Autoplacement is deliberately NOT part of this function: placement is
// compositor policy in server_new_output, enumeration is pure reporting,
// so each can be tested on its own.
// ---------------------------------------------------------------------------
int havel_wlr_enumerate_outputs(havel_wlr_server_t *server, int max,
                                 char *namebuf, int namelen,
                                 int *x, int *y, int *w, int *h,
                                 int *enabled, int *primary) {
    if (!server) return 0;

    // Pass one: count only. Callers size their buffers with this.
    int total = 0;
    struct havel_output *o;
    wl_list_for_each(o, &server->outputs, link) total++;
    LOG_DEBUG("[OUTPUT] enumerate: total=%d", total);
    if (max <= 0) return total;

    int n = 0;
    wl_list_for_each(o, &server->outputs, link) {
        if (n >= max) break;
        int slot = n;
        // The output may be registered but not yet placed; get_box then
        // reports zeros rather than a stale position, so the caller can
        // tell "exists, unplaced" from "placed at 0,0".
        struct wlr_box box = {0};
        wlr_output_layout_get_box(server->output_layout, o->output, &box);
        if (namebuf && namelen > 0) {
            char *dst = namebuf + (size_t)slot * namelen;
            snprintf(dst, (size_t)namelen, "%s",
                     o->output->name ? o->output->name : "");
        }
        if (x) x[slot] = box.x;
        if (y) y[slot] = box.y;
        if (w) w[slot] = box.width;
        if (h) h[slot] = box.height;
        if (enabled) enabled[slot] = o->output->enabled ? 1 : 0;
        if (primary) primary[slot] = o->is_primary ? 1 : 0;
        n++;
    }
    return n;
}

void havel_wlr_set_gamma(havel_wlr_server_t *server, float gamma) {
    if (!server) return;

    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output->gamma = gamma;
        havel_output_apply_gamma(output);
    }

    LOG_INFO("[Gamma] Set to %.2f on all outputs", gamma);
}

// Per-monitor gamma control
void havel_wlr_set_gamma_for_output(havel_wlr_server_t *server, int output_index, float gamma) {
    if (!server) return;

    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) {
            output->gamma = gamma;
            havel_output_apply_gamma(output);
            LOG_INFO("[Gamma] Output %d (%s) set to %.2f", output_index, output->output->name, gamma);
            return;
        }
        i++;
    }
    LOG_WARN("[Gamma] Output %d not found", output_index);
}

void havel_wlr_set_temperature(havel_wlr_server_t *server, int kelvin) {
    if (!server) return;

    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output->temperature = kelvin;
        havel_output_apply_gamma(output);
    }

    LOG_INFO("[Temperature] Set to %dK on all outputs", kelvin);
}

// Per-monitor temperature control
void havel_wlr_set_temperature_for_output(havel_wlr_server_t *server, int output_index, int kelvin) {
    if (!server) return;

    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) {
            output->temperature = kelvin;
            havel_output_apply_gamma(output);
            LOG_INFO("[Temperature] Output %d (%s) set to %dK", output_index, output->output->name, kelvin);
            return;
        }
        i++;
    }
    LOG_WARN("[Temperature] Output %d not found", output_index);
}

void havel_wlr_set_brightness(havel_wlr_server_t *server, float brightness) {
    if (!server) return;

    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output->brightness = brightness;
        havel_output_apply_gamma(output);
    }

    LOG_INFO("[Brightness] Set to %.2f on all outputs", brightness);
}

// Per-monitor brightness control
void havel_wlr_set_brightness_for_output(havel_wlr_server_t *server, int output_index, float brightness) {
    if (!server) return;

    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) {
            output->brightness = brightness;
            havel_output_apply_gamma(output);
            LOG_INFO("[Brightness] Output %d (%s) set to %.2f", output_index, output->output->name, brightness);
            return;
        }
        i++;
    }
    LOG_WARN("[Brightness] Output %d not found", output_index);
}

// Query an output's geometry (layout position + mode size), name and
// primary flag. Returns false when output_index is out of range.
bool havel_wlr_get_output_info(struct havel_wlr_server *server, int output_index,
                                int* x, int* y, int* w, int* h,
                                char* name, size_t name_size, int* primary) {
    if (!server) return false;
    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) {
            struct wlr_output_layout_output *lo =
                wlr_output_layout_get(server->output_layout, output->output);
            if (lo) {
                if (x) *x = lo->x;
                if (y) *y = lo->y;
            } else {
                if (x) *x = 0;
                if (y) *y = 0;
            }
            if (w) *w = output->output->width;
            if (h) *h = output->output->height;
            if (name && name_size > 0) {
                snprintf(name, name_size, "%s", output->output->name);
            }
            if (primary) *primary = output->is_primary ? 1 : 0;
            return true;
        }
        i++;
    }
    return false;
}

// Per-monitor zoom control with cursor-centered zoom
void havel_wlr_set_zoom_for_output(havel_wlr_server_t *server, int output_index, float zoom, 
                                    float cursor_x, float cursor_y) {
    if (!server) return;

    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) {
            // Store an explicit zoom centre when given (output-local);
            // otherwise the frame loop follows the live cursor.
            if (cursor_x >= 0 && cursor_y >= 0) {
                output->zoom_center_x = cursor_x;
                output->zoom_center_y = cursor_y;
            }
            output->zoom = zoom;
            // DEBUG: the plugin re-applies the animated level every frame
            LOG_DEBUG("[Zoom] Output %d (%s) set to %.2f (center: %.0f,%.0f)",
                     output_index, output->output->name, zoom,
                     output->zoom_center_x, output->zoom_center_y);
            return;
        }
        i++;
    }
    LOG_WARN("[Zoom] Output %d not found", output_index);
}

// Wrapper without cursor position (for backward compatibility)
void havel_wlr_set_zoom_for_output_simple(havel_wlr_server_t *server, int output_index, float zoom) {
    havel_wlr_set_zoom_for_output(server, output_index, zoom, -1.0f, -1.0f);
}

// Query the current zoom level of an output (1.0 = none)
float havel_wlr_get_zoom(havel_wlr_server_t *server, int output_index) {
    if (!server) return 1.0f;
    int i = 0;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (i == output_index) return output->zoom;
        i++;
    }
    return 1.0f;
}

// ============================================================================
// Texture Access for Alt-Tab Thumbnails
// ============================================================================

// Resolve the wlr_surface from either wrapper struct via the kind tag.
static struct wlr_surface* view_any_surface(void* c_view) {
    if (!c_view) return NULL;
    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view* view = (struct havel_xdg_view*)c_view;
        return view->xdg_surface ? view->xdg_surface->surface : NULL;
    }
    if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view* view = (struct havel_xwayland_view*)c_view;
        return view->xsurface ? view->xsurface->surface : NULL;
    }
    return NULL;
}

// ============================================================================
// Scene Graph Integration - View Creation
// ============================================================================

SceneView* scene_view_create(SceneWorkspace* ws, struct wlr_xdg_surface* xdg_surface) {
    if (!ws || !xdg_surface) return NULL;
    
    SceneView* view = (SceneView*)calloc(1, sizeof(SceneView));
    if (!view) return NULL;
    
    view->base.type = SCENE_NODE_VIEW;
    view->xdg_surface = xdg_surface;
    view->mapped = false;
    view->floating = true;  // Default to floating
    
    // Get app_id and title
    if (xdg_surface->toplevel) {
        const char* app_id = xdg_surface->toplevel->app_id ? xdg_surface->toplevel->app_id : "";
        const char* title = xdg_surface->toplevel->title ? xdg_surface->toplevel->title : "";
        strncpy(view->app_id, app_id, sizeof(view->app_id) - 1);
        strncpy(view->title, title, sizeof(view->title) - 1);
    }
    
    // Default floating geometry
    view->float_x = 100;
    view->float_y = 100;
    view->float_width = 800;
    view->float_height = 600;
    
    return view;
}

SceneView* scene_view_create_xwayland(SceneWorkspace* ws, struct wlr_xwayland_surface* xwayland_surface) {
    if (!ws || !xwayland_surface) return NULL;
    
    SceneView* view = (SceneView*)calloc(1, sizeof(SceneView));
    if (!view) return NULL;
    
    view->base.type = SCENE_NODE_VIEW;
    view->xwayland_surface = xwayland_surface;
    view->mapped = false;
    view->floating = true;  // XWayland always floating
    
    // Get class and title
    const char* class_name = xwayland_surface->class ? xwayland_surface->class : "xwayland";
    const char* title = xwayland_surface->title ? xwayland_surface->title : "";
    strncpy(view->app_id, class_name, sizeof(view->app_id) - 1);
    strncpy(view->title, title, sizeof(view->title) - 1);
    
    // Floating geometry from the client's actual window, falling back to
    // the X defaults when the client leaves placement to the server. The
    // old hardcoded 640x480@(150,150) made the scene-graph view disagree
    // with the real window until the first configure landed.
    view->float_x = xwayland_surface->x > 0 ? xwayland_surface->x : 150;
    view->float_y = xwayland_surface->y > 0 ? xwayland_surface->y : 150;
    view->float_width = xwayland_surface->width > 0 ? xwayland_surface->width : 640;
    view->float_height = xwayland_surface->height > 0 ? xwayland_surface->height : 480;

    return view;
}

void scene_view_destroy(SceneView* view) {
    if (!view) return;
    free(view);
}

bool scene_view_set_floating(SceneView* view, bool floating) {
    if (!view) return false;
    
    if (floating && !view->floating) {
        // Save current geometry
        view->float_x = view->base.x;
        view->float_y = view->base.y;
        view->float_width = view->base.width;
        view->float_height = view->base.height;
    }
    
    view->floating = floating;
    view->base.dirty_flags |= SCENE_DIRTY_LAYOUT;
    return true;
}

bool scene_view_focus(SceneView* view) {
    if (!view || !view->workspace) return false;

    view->workspace->active_view = view;
    if (view->container) {
        view->workspace->active_container = view->container;
    }

    return true;
}

// ============================================================================
// View Manipulation (C++ → C bridge)
// ============================================================================

void havel_wlr_set_view_position(void* c_view, int x, int y) {
    if (!c_view) return;

    // xwayland views need their cascade explicitly marked so the
    // configure handler can re-apply it after the client requests
    // its own (0,0)/spawn position at map time - see
    // xwayland_view_handle_configure.
    enum havel_view_kind* tag = (enum havel_view_kind*)c_view;
    if (*tag == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view* xw = (struct havel_xwayland_view*)c_view;
        xw->pending_cascade_x = x;
        xw->pending_cascade_y = y;
    }

    // Call the registered callback
    if (g_view_set_position) {
        g_view_set_position(c_view, x, y);
    }
}

void havel_wlr_set_view_size(void* c_view, int w, int h) {
    if (!c_view) return;
    
    // Call the registered callback
    if (g_view_set_size) {
        g_view_set_size(c_view, w, h);
    }
}

// Per-view opacity: wlroots 0.20 exposes per-BUFFER opacity only
// (wlr_scene_buffer_set_opacity) - no tree-level alpha. Client windows
// render through wlr_scene_buffer nodes under the view's scene tree,
// so apply to every buffer in the subtree (subsurfaces/popups follow
// the same alpha). New buffers from later commits get the stored value
// re-applied by the commit hooks.
static void opacity_set_iter(struct wlr_scene_buffer *buf, int sx, int sy, void *data) {
    (void)sx; (void)sy;
    wlr_scene_buffer_set_opacity(buf, *(float *)data);
}

static void view_apply_opacity(struct wlr_scene_tree *tree, float opacity) {
    if (!tree) return;
    wlr_scene_node_for_each_buffer(&tree->node, opacity_set_iter, &opacity);
}

void havel_wlr_set_view_opacity(void* c_view, float alpha) {
    if (!c_view || alpha < 0.05f) alpha = 0.05f;  // floor: never invisible
    if (alpha > 1.0f) alpha = 1.0f;
    if (!g_running_server) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    struct wlr_scene_tree *tree = NULL;
    struct wlr_xdg_surface *xdg_surface = NULL;
    struct wlr_xwayland_surface *xsurface = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *v = (struct havel_xdg_view*)c_view;
        tree = v->scene_tree;
        xdg_surface = v->xdg_surface;
        v->opacity = alpha;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *v = (struct havel_xwayland_view*)c_view;
        tree = v->scene_tree;
        xsurface = v->xsurface;
        v->opacity = alpha;
    }
    if (!tree) return;
    view_apply_opacity(tree, alpha);
    (void)xdg_surface; (void)xsurface;
}

// Begin a compositor-driven interactive drag on a view (title-bar move
// or edge resize initiated by the decoration plugin's click handling).
// mode: 0 = move, 1 = resize. Uses the same grab state as Meta+click.
void havel_wlr_begin_view_drag(void* c_view, int mode) {
    LOG_DEBUG("[Cursor] begin_view_drag entry: c_view=%p mode=%d", c_view, mode);
    if (!c_view || !g_running_server) return;
    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    LOG_DEBUG("[Cursor] begin_view_drag kind=0x%X", (unsigned)kind);
    struct wlr_scene_tree *tree = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        tree = ((struct havel_xdg_view*)c_view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        tree = ((struct havel_xwayland_view*)c_view)->scene_tree;
    }
    if (!tree) return;
    struct havel_wlr_server *server = g_running_server;
    if (!server->cursor) return;
    server->grab.view = (kind == HAVEL_VIEW_XDG)
        ? (void*)((struct havel_xdg_view*)c_view)
        : (void*)((struct havel_xwayland_view*)c_view);
    server->grab.mode = (mode == 1) ? INTERACTIVE_RESIZE : INTERACTIVE_MOVE;
    server->grab.start_x = server->cursor->x;
    server->grab.start_y = server->cursor->y;
    server->grab.view_start_x = tree->node.x;
    server->grab.view_start_y = tree->node.y;
    LOG_INFO("[Cursor] Interactive %s started (decoration request)",
             server->grab.mode == INTERACTIVE_MOVE ? "move" : "resize");
}

void havel_wlr_close_view(void* c_view) {
    if (!c_view) return;
    
    // Call the registered callback
    if (g_view_close) {
        g_view_close(c_view);
    }
}

void havel_wlr_set_view_fullscreen(void* c_view, bool fullscreen) {
    if (!c_view) return;
    
    // Call the registered callback
    if (g_view_set_fullscreen) {
        g_view_set_fullscreen(c_view, fullscreen);
    }
}

void havel_wlr_minimize_view(void* c_view) {
    if (!c_view) return;

    // Call the registered callback
    if (g_view_minimize) {
        g_view_minimize(c_view);
    }
}

// The reverse of minimize: cpp_impl_view_minimize only DISABLES the
// view's scene node, so restore must re-enable it. Without this a
// restored window stayed invisible (the model flag flipped, the node
// stayed disabled - observed live with a foot terminal).
void havel_wlr_restore_view(void* c_view) {
    if (!c_view) return;
    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    struct wlr_scene_tree *scene_tree = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        scene_tree = ((struct havel_xdg_view*)c_view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        scene_tree = ((struct havel_xwayland_view*)c_view)->scene_tree;
    }
    if (scene_tree) {
        wlr_scene_node_set_enabled(&scene_tree->node, true);
        wlr_scene_node_raise_to_top(&scene_tree->node);
    }
    if (g_view_focus) {
        g_view_focus(c_view);
    }
}

void havel_wlr_focus_view(void* c_view) {
    if (!c_view) return;
    
    // Call the registered callback
    if (g_view_focus) {
        g_view_focus(c_view);
    }
}

void havel_wlr_raise_view(void* c_view) {
    if (!c_view) return;
    
    // Call the registered callback
    if (g_view_raise) {
        g_view_raise(c_view);
    }
}
// Move a view's scene node to another workspace's tree. C++ owns the
// model (View::workspaceId); without this the node stayed in the old
// workspace's tree and the window never showed on the target.
void havel_wlr_reparent_view_workspace(void* c_view, uint32_t workspace_id) {
    if (!c_view) return;
    struct havel_wlr_server *server = g_running_server;
    if (!server || workspace_id >= HAVEL_WORKSPACE_COUNT) return;

    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    struct wlr_scene_tree *scene_tree = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        scene_tree = ((struct havel_xdg_view*)c_view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        scene_tree = ((struct havel_xwayland_view*)c_view)->scene_tree;
    }
    if (!scene_tree) return;

    struct wlr_scene_tree *target = server->workspaces[workspace_id];
    if (!target || &scene_tree->node.parent->node == &target->node) return;
    wlr_scene_node_reparent(&scene_tree->node, target);
    wlr_scene_node_raise_to_top(&scene_tree->node);
}


// Capture view thumbnail texture for Alt-Tab, Overview
// Returns non-zero if texture capture succeeded (actual GL texture requires Vulkan-GLES interop)
uint32_t havel_wlr_capture_view_texture(void* c_view) {
    if (!c_view) return 0;

    // Resolve via the kind tag — the same nativeHandle carries either
    // wrapper struct, and the old unconditional havel_xdg_view* cast
    // crashed on XWayland views before reaching the stub return.
    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    struct wlr_scene_tree *scene_tree = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        struct havel_xdg_view *view = (struct havel_xdg_view*)c_view;
        scene_tree = view->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        struct havel_xwayland_view *view = (struct havel_xwayland_view*)c_view;
        scene_tree = view->scene_tree;
    }
    if (!scene_tree) return 0;

    // Get the scene surface from the scene tree
    struct wlr_scene_surface *scene_surface = NULL;

    // Walk the scene tree to find the surface
    struct wlr_scene_node *node = &scene_tree->node;
    if (node->type == WLR_SCENE_NODE_BUFFER) {
        struct wlr_scene_buffer *scene_buffer = wlr_scene_buffer_from_node(node);
        scene_surface = wlr_scene_surface_try_from_buffer(scene_buffer);
    }

    if (!scene_surface) return 0;

    // Get the underlying wlr_surface
    struct wlr_surface *surface = scene_surface->surface;
    if (!surface || !surface->buffer) return 0;

    // Texture capture not fully implemented (needs renderer access from the
    // C++ layer); Alt-Tab uses fallback colored rectangles.
    return 0;
}

// Capture a view's CURRENT committed buffer as CPU pixels (ARGB8888
// little-endian, premultiplied - the wl_shm convention, and what the
// scene buffers expect). Works with the software renderer and plain shm
// clients, which is what Alt-Tab thumbnails need; DMA-BUF (GL clients)
// and transformed/scaled buffers fall back to the placeholder honestly
// instead of rendering something garbled.
//
// *out_pixels is malloc'd (free with havel_wlr_capture_pixels_free);
// returns 0 with *out_pixels = NULL when capture is not possible.
// Iterator callback: keep the first CLIENT surface buffer. The view's
// decoration subtree is a child of the same scene tree and holds plain
// pixman buffers (title bar, border, shadow); taking the first buffer of
// the subtree captured the decoration instead of the window, so every
// Alt-Tab thumbnail came back empty.
static void first_surface_iter(struct wlr_scene_buffer *buf, int sx, int sy, void *data) {
    (void)sx; (void)sy;
    struct wlr_scene_buffer **out = (struct wlr_scene_buffer**)data;
    if (*out) return;
    if (!wlr_scene_surface_try_from_buffer(buf)) return;
    *out = buf;
}

bool havel_wlr_capture_view_pixels(void* c_view,
                                    uint32_t** out_pixels, int* out_w, int* out_h) {
    if (!c_view || !out_pixels || !out_w || !out_h) return false;
    *out_pixels = NULL; *out_w = 0; *out_h = 0;

    enum havel_view_kind kind = *(enum havel_view_kind*)c_view;
    struct wlr_scene_tree *scene_tree = NULL;
    if (kind == HAVEL_VIEW_XDG) {
        scene_tree = ((struct havel_xdg_view*)c_view)->scene_tree;
    } else if (kind == HAVEL_VIEW_XWAYLAND) {
        scene_tree = ((struct havel_xwayland_view*)c_view)->scene_tree;
    }
    if (!scene_tree) return false;

    // The view tree wraps the surface: find its buffer node. (The tree
    // node itself is a TREE, not a BUFFER - the original capture code
    // checked the tree node and always bailed.) Only client surfaces
    // count: the decoration subtree lives in the same tree.
    struct wlr_scene_buffer *scene_buffer = NULL;
    wlr_scene_node_for_each_buffer(&scene_tree->node, first_surface_iter, &scene_buffer);
    if (!scene_buffer) return false;
    struct wlr_scene_surface *scene_surface =
        wlr_scene_surface_try_from_buffer(scene_buffer);
    if (!scene_surface) return false;

    struct wlr_surface *surface = scene_surface->surface;
    if (!surface || !surface->buffer) return false;

    // Rotated/flipped or scaled buffers need transform-aware copying;
    // rather than risk a garbled thumbnail, no capture for those.
    if (surface->current.transform != WL_OUTPUT_TRANSFORM_NORMAL ||
        surface->current.scale != 1) {
        return false;
    }
    struct wlr_client_buffer *cb = surface->buffer;
    if (!cb) return false;

    void* data = NULL;
    uint32_t format = 0;
    size_t stride = 0;
    if (!wlr_buffer_begin_data_ptr_access(&cb->base, WLR_BUFFER_DATA_PTR_ACCESS_READ,
                                           &data, &format, &stride)) {
        return false;   // DMA-BUF etc. - no CPU access
    }
    bool ok = false;
    const int bw = surface->current.buffer_width;
    const int bh = surface->current.buffer_height;
    if ((format == DRM_FORMAT_ARGB8888 || format == DRM_FORMAT_XRGB8888) &&
        data && bw > 0 && bh > 0 && stride >= (size_t)bw * 4) {
        uint32_t* out = malloc((size_t)bw * bh * 4);
        if (out) {
            for (int y = 0; y < bh; y++) {
                memcpy(out + (size_t)y * bw, (uint8_t*)data + (size_t)y * stride,
                       (size_t)bw * 4);
            }
            *out_pixels = out;
            *out_w = bw;
            *out_h = bh;
            ok = true;
        }
    }
    wlr_buffer_end_data_ptr_access(&cb->base);
    return ok;
}

void havel_wlr_capture_pixels_free(uint32_t* pixels) {
    free(pixels);
}

// ============================================================================
// Input injection (script-driven; io.injectKey host function)
// ============================================================================

#include <wlr/interfaces/wlr_keyboard.h>
#include <wayland-client.h>
#include <pthread.h>
#include "virtual-keyboard-unstable-v1-client-protocol.h"

// Self-injection keyboard: a background wayland-client connection to the
// compositor's own socket, holding a persistent virtual keyboard. The
// transient-client pattern (the harness's inject_keys) dies with its
// client; this one lives for the compositor's lifetime, so io.injectKey
// works at any point after the event loop starts. This is the "WM owns
// the input system" vision from the archived input-backend plan, in
// Wayland terms.
struct havel_self_kbd {
    struct wl_display *display;
    struct wl_seat *seat;
    struct zwp_virtual_keyboard_manager_v1 *mgr;
    struct zwp_virtual_keyboard_v1 *kbd;
    pthread_t thread;
    pthread_mutex_t lock;
    volatile bool ready;
};
static struct havel_self_kbd self_kbd = {.lock = PTHREAD_MUTEX_INITIALIZER, .ready = false};

static const char *SELF_KBD_KEYMAP = \
    "xkb_keymap {\n"
    "xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
    "xkb_types { include \"complete\" };\n"
    "xkb_compat { include \"complete\" };\n"
    "xkb_symbols { include \"pc+us+inet(evdev)\" };\n"
    "};\n";

static struct xkb_context *inject_xkb_context;
static struct xkb_keymap *inject_xkb_keymap;
static pthread_once_t inject_xkb_keymap_once = PTHREAD_ONCE_INIT;

static void init_inject_xkb_keymap(void) {
    inject_xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!inject_xkb_context) return;
    inject_xkb_keymap = xkb_keymap_new_from_string(
        inject_xkb_context, SELF_KBD_KEYMAP, XKB_KEYMAP_FORMAT_TEXT_V1,
        XKB_KEYMAP_COMPILE_NO_FLAGS);
}

bool havel_wlr_keycode_for_keysym(uint32_t keysym, uint32_t *evdev_code,
                                  bool *needs_shift) {
    if (!evdev_code || !needs_shift) return false;
    pthread_once(&inject_xkb_keymap_once, init_inject_xkb_keymap);
    if (!inject_xkb_keymap) return false;

    xkb_keycode_t min = xkb_keymap_min_keycode(inject_xkb_keymap);
    xkb_keycode_t max = xkb_keymap_max_keycode(inject_xkb_keymap);
    for (xkb_keycode_t code = min; code <= max; ++code) {
        if (code < 8) continue;
        xkb_layout_index_t layouts = xkb_keymap_num_layouts(inject_xkb_keymap);
        for (xkb_layout_index_t layout = 0; layout < layouts; ++layout) {
            xkb_level_index_t levels = xkb_keymap_num_levels_for_key(
                inject_xkb_keymap, code, layout);
            for (xkb_level_index_t level = 0; level < levels && level < 2; ++level) {
                const xkb_keysym_t *symbols = NULL;
                int count = xkb_keymap_key_get_syms_by_level(
                    inject_xkb_keymap, code, layout, level, &symbols);
                for (int i = 0; i < count; ++i) {
                    if (symbols[i] == keysym) {
                        *evdev_code = code - 8;
                        *needs_shift = level == 1;
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static void self_kbd_reg_global(void *data, struct wl_registry *r,
                                 uint32_t name, const char *iface, uint32_t ver) {
    (void)data; (void)ver;
    if (strcmp(iface, "wl_seat") == 0) {
        self_kbd.seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
    } else if (strcmp(iface, "zwp_virtual_keyboard_manager_v1") == 0) {
        self_kbd.mgr = wl_registry_bind(r, name,
                                         &zwp_virtual_keyboard_manager_v1_interface, 1);
    }
}
static void self_kbd_reg_remove(void *data, struct wl_registry *r, uint32_t name) {
    (void)data; (void)r; (void)name;
}

static void *self_kbd_thread(void *arg) {
    (void)arg;
    struct wl_display *d = wl_display_connect(NULL);  // WAYLAND_DISPLAY is set
    if (!d) {
        LOG_WARN("[Inject] Self-keyboard: failed to connect to own socket");
        return NULL;
    }
    self_kbd.display = d;

    struct wl_registry *registry = wl_display_get_registry(d);
    struct wl_registry_listener reg_listener = {
        .global = self_kbd_reg_global,
        .global_remove = self_kbd_reg_remove,
    };
    wl_registry_add_listener(registry, &reg_listener, NULL);
    wl_display_roundtrip(d);

    if (!self_kbd.seat || !self_kbd.mgr) {
        LOG_WARN("[Inject] Self-keyboard: missing globals (seat=%p mgr=%p)",
                 (void*)self_kbd.seat, (void*)self_kbd.mgr);
        return NULL;
    }

    self_kbd.kbd = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(
        self_kbd.mgr, self_kbd.seat);
    wl_display_roundtrip(d);
    if (!self_kbd.kbd) {
        LOG_WARN("[Inject] Self-keyboard: keyboard creation failed");
        return NULL;
    }

    // Keymap (protocol requirement before keys)
    size_t size = strlen(SELF_KBD_KEYMAP) + 1;
    char path[] = "/tmp/havel-self-kbd-XXXXXX";
    int fd = mkstemp(path);
    if (fd >= 0) {
        unlink(path);
        if (write(fd, SELF_KBD_KEYMAP, size) == (ssize_t)size) {
            lseek(fd, 0, SEEK_SET);
            zwp_virtual_keyboard_v1_keymap(self_kbd.kbd, 1 /* xkb_v1 */, fd, (uint32_t)size);
        }
        close(fd);
    }
    wl_display_roundtrip(d);

    self_kbd.ready = true;
    LOG_INFO("[Inject] Self-keyboard ready (persistent virtual keyboard)");

    // Dispatch loop: keeps the connection alive and processes the
    // keyboard's lifecycle events for the compositor's runtime
    while (wl_display_dispatch(d) >= 0) {
    }
    LOG_WARN("[Inject] Self-keyboard connection lost");
    return NULL;
}

// Feed a synthetic key event through the self-keyboard (persistent) or,
// before it is ready, the seat's current keyboard. The full compositor
// dispatch chain runs (bridge handler -> keybindings -> plugins) exactly
// as it would for a real keypress. The global-hotkey path the monorepo's
// io.send was written for (X11 evdev grabs) has no meaning under a
// compositor that owns the seat - this is its Wayland equivalent.
bool havel_wlr_inject_key(struct havel_wlr_server *server, uint32_t keycode,
                          bool pressed) {
    if (!server) return false;

    struct wlr_keyboard_key_event event = {0};
    event.keycode = keycode;  // raw evdev; the key handler applies the +8 xkb offset
    event.state = pressed ? WL_KEYBOARD_KEY_STATE_PRESSED
                          : WL_KEYBOARD_KEY_STATE_RELEASED;
    event.time_msec = (uint32_t)get_monotonic_time_ms();

    // Preferred: the persistent self-keyboard (survives client
    // connect/disconnect cycles)
    if (self_kbd.ready && self_kbd.kbd) {
        pthread_mutex_lock(&self_kbd.lock);
        zwp_virtual_keyboard_v1_key(self_kbd.kbd, event.time_msec, keycode, event.state);
        int flush_result = wl_display_flush(self_kbd.display);
        pthread_mutex_unlock(&self_kbd.lock);
        return flush_result >= 0;
    }

    // Fallback: the seat's current keyboard (a client's virtual keyboard
    // or a physical device)
    if (server->seat) {
        struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
        if (keyboard) {
            wlr_keyboard_notify_key(keyboard, &event);
            return true;
        }
    }

    LOG_WARN("[Inject] No keyboard available (self-keyboard not ready, no seat keyboard) - key 0x%x dropped",
             keycode);
    return false;
}

void havel_wlr_schedule_screenshot(struct havel_wlr_server *server) {
    if (!server) return;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->is_primary && output->output) {
            wlr_output_schedule_frame(output->output);
            return;
        }
    }
}

// Cursor control. Moving wlr_cursor directly and running the same
// dispatch chain as the hardware pointer keeps client focus, interactive
// grabs and plugin overlays (Alt-Tab hover/buttons, hot corners) in sync.
bool havel_wlr_warp_pointer(struct havel_wlr_server *server, double x, double y) {
    if (!server || !server->cursor) return false;
    bool ok = wlr_cursor_warp(server->cursor, NULL, x, y);
    if (!ok) return false;
    havel_cpp_on_pointer_decoration_motion(server->cpp_server,
                                           (int)server->cursor->x,
                                           (int)server->cursor->y);
    havel_cpp_on_pointer_motion(server->cpp_server, server->cursor->x, server->cursor->y);
    process_cursor_motion(server, get_monotonic_time_ms());
    LOG_DEBUG("[Inject] Pointer warped to (%.0f,%.0f) grab: mode=%d view=%p start=(%.0f,%.0f) view_start=(%d,%d)",
              server->cursor->x, server->cursor->y,
              (int)server->grab.mode, server->grab.view,
              server->grab.start_x, server->grab.start_y,
              server->grab.view_start_x, server->grab.view_start_y);
    return true;
}

bool havel_wlr_click_pointer(struct havel_wlr_server *server, uint32_t button, bool pressed) {
    if (!server || !server->seat) return false;
    uint32_t t = (uint32_t)get_monotonic_time_ms();
    wlr_seat_pointer_notify_button(server->seat, t, button,
        pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    if (pressed && server->cpp_server) {
        // The plugins get the press through the consumption protocol, the
        // same way a real pointer press reaches them: the dispatch hands
        // it to the plugins until one of them consumes it, and the
        // broadcast that follows skips the plugin that consumed it.
        havel_cpp_on_pointer_button_consumed(server->cpp_server, button,
                                             server->cursor->x, server->cursor->y);
    }
    havel_cpp_on_pointer_decoration_button(server->cpp_server, button, pressed,
        (int)server->cursor->x, (int)server->cursor->y);
    havel_cpp_on_pointer_button(server->cpp_server, button, pressed,
        server->cursor->x, server->cursor->y);
    LOG_DEBUG("[Inject] Pointer button 0x%x %s", button, pressed ? "down" : "up");
    return true;
}

// Force software cursors on every output (or restore wlroots' choice).
// wlr_cursor shows a hardware cursor plane when the backend has one, which
// is what you want normally; on backends that advertise a plane but never
// composite it (headless does), or while capturing, the software cursor is
// the one that actually reaches the framebuffer.
void havel_wlr_set_software_cursor(struct havel_wlr_server *server, bool forced) {
    if (!server) return;
    if (forced == server->software_cursor_forced) return;
    server->software_cursor_forced = forced;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->cursor_software_locked == forced) {
            continue;
        }
        wlr_output_lock_software_cursors(output->output, forced);
        output->cursor_software_locked = forced;
    }
    LOG_INFO("[Cursor] software cursor %s", forced ? "forced" : "released");
}

// Force scene rendering on every output. Wayland compositors cannot remove
// composition entirely, but wlroots can prevent direct scan-out: with the
// attach-render lock enabled, the scene is always rendered. Disabling it
// lets wlroots use direct scan-out when the current scene is eligible.
void havel_wlr_set_compositing(struct havel_wlr_server *server, bool enabled) {
    if (!server || enabled == server->compositing_enabled) {
        return;
    }

    server->compositing_enabled = enabled;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output_apply_compositing_lock(output);
        wlr_output_schedule_frame(output->output);
    }
    LOG_INFO("[Compositing] forced scene rendering %s",
             enabled ? "enabled" : "disabled");
}

bool havel_wlr_get_compositing(struct havel_wlr_server *server) {
    return server && server->compositing_enabled;
}

// Hide the pointer image until something sets one again (show_cursor or a
// client request). wlr_cursor_unset_image is the supported way.
void havel_wlr_hide_cursor(struct havel_wlr_server *server) {
    if (!server || !server->cursor) return;
    wlr_cursor_unset_image(server->cursor);
    LOG_INFO("[Cursor] hidden by request");
}

// Restore the default pointer image.
void havel_wlr_show_cursor(struct havel_wlr_server *server) {
    if (!server || !server->cursor || !server->cursor_mgr) return;
    wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "left_ptr");
    LOG_INFO("[Cursor] shown by request");
}

// Swap the xcursor theme/size live: replace the manager and re-set the
// image so the new theme is visible immediately.
void havel_wlr_set_cursor_theme(struct havel_wlr_server *server,
                                const char *theme, int size) {
    if (!server || size < 16 || size > 128) return;
    // Drop the cursor's reference to the OLD manager before freeing it:
    // wlr_cursor keeps per-output xcursor pointers into the theme, and
    // wlr_cursor_set_xcursor early-returns when the manager pointer and
    // name match - a same-address realloc of the manager would leave the
    // freed theme referenced forever.
    if (server->cursor) {
        wlr_cursor_unset_image(server->cursor);
    }
    if (server->cursor_mgr) {
        wlr_xcursor_manager_destroy(server->cursor_mgr);
    }
    server->cursor_mgr = wlr_xcursor_manager_create(
        (theme && *theme) ? theme : NULL, size);
    char sz[8];
    snprintf(sz, sizeof sz, "%d", size);
    setenv("XCURSOR_SIZE", sz, 1);
    if (server->cursor && server->cursor_mgr) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "left_ptr");
    }
    LOG_INFO("[Cursor] theme set to '%s' size %d",
             (theme && *theme) ? theme : "default", size);
}

// Set a wallpaper image (ARGB8888 CPU pixels). The compositor keeps a copy
// so outputs enabled later can be covered too. Pass NULL to clear (back
// to the solid background colour). The buffer is sized to the whole
// output layout; the caller scales the image to fit.
void havel_wlr_set_wallpaper(struct havel_wlr_server *server,
                              const uint32_t *pixels, int w, int h) {
    if (!server || !server->wallpaper_tree) return;

    free(server->wallpaper_pixels);
    server->wallpaper_pixels = NULL;
    server->wallpaper_w = 0;
    server->wallpaper_h = 0;

    if (server->wallpaper_buffer) {
        wlr_scene_node_destroy(&server->wallpaper_buffer->node);
        server->wallpaper_buffer = NULL;
    }

    if (!pixels || w <= 0 || h <= 0) {
        LOG_INFO("[Wallpaper] cleared");
        return;
    }

    size_t n = (size_t)w * h;
    server->wallpaper_pixels = malloc(n * sizeof(uint32_t));
    if (!server->wallpaper_pixels) return;
    memcpy(server->wallpaper_pixels, pixels, n * sizeof(uint32_t));
    server->wallpaper_w = w;
    server->wallpaper_h = h;

    // Fit the layout box if it is known; otherwise the first output
    // enable re-creates the node (see output_try_enable).
    struct wlr_box box = {0};
    wlr_output_layout_get_box(server->output_layout, NULL, &box);
    if (box.width > 0 && box.height > 0) {
        server->wallpaper_buffer = havel_scene_pixels(
            server->wallpaper_tree, server->wallpaper_pixels, w, h,
            box.x, box.y, box.width, box.height);
    }
    LOG_INFO("[Wallpaper] set: %dx%d image", w, h);
}

// Cover a newly enabled output with the current wallpaper.
static void wallpaper_fit_output(struct havel_wlr_server *server) {
    if (!server || !server->wallpaper_tree || !server->wallpaper_pixels) return;
    struct wlr_box box = {0};
    wlr_output_layout_get_box(server->output_layout, NULL, &box);
    if (box.width <= 0 || box.height <= 0) return;
    if (server->wallpaper_buffer) {
        wlr_scene_node_destroy(&server->wallpaper_buffer->node);
        server->wallpaper_buffer = NULL;
    }
    server->wallpaper_buffer = havel_scene_pixels(
        server->wallpaper_tree, server->wallpaper_pixels,
        server->wallpaper_w, server->wallpaper_h,
        box.x, box.y, box.width, box.height);
}

// Place an output by name at an explicit layout position (declarative
// monitor_rule). Returns false when no output carries that name.
bool havel_wlr_place_output(struct havel_wlr_server *server, const char *name,
                             int x, int y) {
    if (!server || !name) return false;
    struct havel_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (strcmp(output->output->name, name) == 0) {
            // add() alone repositions an existing entry (0.20 semantics:
            // a layout member moves to the given coordinates). The old
            // remove()/add() dance destroyed the layout entry, which
            // tore down the wl_output global (every client re-fetched
            // output geometry) and all output-cursors on each live rule.
            wlr_output_layout_add(server->output_layout, output->output, x, y);
            if (server->scene_output_layout) {
                struct wlr_output_layout_output *lo =
                    wlr_output_layout_get(server->output_layout, output->output);
                if (lo) {
                    wlr_scene_output_layout_add_output(server->scene_output_layout,
                                                       lo, output->scene_output);
                }
            }
            wlr_output_schedule_frame(output->output);
            // A pixel wallpaper was fitted to the OLD layout box: re-fit
            // to the new one or the moved output shows black.
            wallpaper_fit_output(server);
            LOG_INFO("[OUTPUT] %s placed at (%d,%d) by monitor rule (live)",
                     name, x, y);
            return true;
        }
    }
    return false;
}

bool havel_wlr_get_pointer(struct havel_wlr_server *server, double *x, double *y) {
    if (!server || !server->cursor) {
        if (x) *x = -1;
        if (y) *y = -1;
        return false;
    }
    if (x) *x = server->cursor->x;
    if (y) *y = server->cursor->y;
    return true;
}

void havel_wlr_scroll_pointer(struct havel_wlr_server *server, double dx, double dy) {
    if (!server || !server->seat || !server->cpp_server) return;
    if (havel_cpp_is_screen_locked(server->cpp_server)) return;

    uint32_t time = (uint32_t)get_monotonic_time_ms();
    if (dx != 0.0) {
        wlr_seat_pointer_notify_axis(server->seat, time,
            WL_POINTER_AXIS_HORIZONTAL_SCROLL, dx, (int32_t)dx,
            WL_POINTER_AXIS_SOURCE_WHEEL,
            WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    }
    if (dy != 0.0) {
        wlr_seat_pointer_notify_axis(server->seat, time,
            WL_POINTER_AXIS_VERTICAL_SCROLL, dy, (int32_t)dy,
            WL_POINTER_AXIS_SOURCE_WHEEL,
            WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    }
    wlr_seat_pointer_notify_frame(server->seat);

    // Plugins consume the same scroll ticks after the focused client.
    havel_cpp_on_pointer_axis(server->cpp_server, dx, dy);
}

// Start the self-keyboard thread. Called from havel_wlr_run once the
// socket exists; the background roundtrip completes when the main loop
// begins dispatching.
void havel_self_kbd_start(void) {
    if (pthread_create(&self_kbd.thread, NULL, self_kbd_thread, NULL) == 0) {
        LOG_INFO("[Inject] Self-keyboard thread started");
    } else {
        LOG_WARN("[Inject] Self-keyboard thread failed to start");
    }
}
