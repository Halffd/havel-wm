// HavelHost - Havel language embedded in the compositor.

#include "HavelHost.hpp"
#include <wm/Server.hpp>
#include <wm/input/KeybindingManager.hpp>
#include <wm/plugins/PluginConfig.hpp>
#include <Logger.h>
#include <havel.h>
#include <havel_cpp.hpp>
#include <dl/Loader.hpp>
#include <havel-lang/compiler/vm/VMApi.hpp>
#include <havel-lang/ffi/FFIMemory.hpp>
#include <havel-lang/runtime/ModuleLoader.hpp>
#include <havel-lang/runtime/concurrency/Scheduler.hpp>
#include <havel-lang/runtime/execution/ExecutionEngine.hpp>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <linux/input-event-codes.h>
#include <string>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>

using namespace havel;

// SDK entry point that installs the real compile pipeline behind
// ModuleCompilerHook. Defined in the embedded language archive
// (havel-lang/compiler/core/SourceModuleCompilerHook.cpp); that SDK
// header is not on the compositor's include path, so declare it here.
namespace havel::compiler {
bool registerSourceModuleCompilerHook();
}

// The compositor context passed to every host function via userdata.
struct HavelCompositorCtx {
    Server* server;
    compiler::VM* vm;
};

extern "C" bool havel_wlr_inject_key(struct havel_wlr_server*, uint32_t, bool);

// ---------------------------------------------------------------------------
// Helpers: stack access in host functions
// ---------------------------------------------------------------------------

static int64_t arg_int(HavelState* H, int idx) {
    return havel_tointeger(H, idx);
}

static double arg_num(HavelState* H, int idx) {
    return havel_tonumber(H, idx);
}

static const char* arg_str(HavelState* H, int idx) {
    return havel_tostring(H, idx);
}

// True when the value on the stack is a number.
//
// havel_isnumber() cannot be used for this: it compares the type against
// the aggregate type HAVEL_TNUMBER, but havel_type() reports integers as
// HAVEL_TINT and doubles as HAVEL_TFLOAT, so the predicate is false for
// every ordinary number.
static bool arg_is_number(HavelState* H, int idx) {
    int type = havel_type(H, idx);
    return type == HAVEL_TINT || type == HAVEL_TFLOAT || type == HAVEL_TNUMBER;
}

static void cleanupScriptGoroutines(bool failed) {
    auto& scheduler = havel::compiler::Scheduler::instance();
    if (failed) {
        std::vector<havel::compiler::Scheduler::Goroutine*> scripts;
        scheduler.forEachGoroutine([&](havel::compiler::Scheduler::Goroutine* g) {
            if (!g->persistent) scripts.push_back(g);
        });
        for (auto* g : scripts) scheduler.markGoroutineDone(g);
    }
    scheduler.cleanupDoneGoroutines();
}

// ---------------------------------------------------------------------------
// Host functions: compositor operations
// ---------------------------------------------------------------------------
// Every function: args on the stack (1-based), result pushed on return.
// Exceptions are fine: havel_call catches and reports via last_error.

static int hf_spawn(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* cmd = arg_str(H, 0);
    if (!cmd || !*cmd || !ctx || !ctx->server) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    ctx->server->spawnCommand(cmd);
    havel_pushboolean(H, 1);
    return HAVEL_OK;
}

static int hf_workspace(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t ws = arg_int(H, 0);
    if (ctx && ctx->server && ws >= 0) {
        ctx->server->workspaceStepTo((uint32_t)ws);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_workspace_next(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->workspaceStep(false);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_workspace_prev(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->workspaceStep(true);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_focus(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().focusWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_close_window(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().closeWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_minimize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().minimizeWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_maximize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().maximizeWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_restore(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().restoreWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_move(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t x = arg_int(H, 1);
    int64_t y = arg_int(H, 2);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().moveWindow((uint64_t)id, (int)x, (int)y);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_resize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t w = arg_int(H, 1);
    int64_t h = arg_int(H, 2);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().resizeWindow((uint64_t)id, (int)w, (int)h);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_floating(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    // The boolean is the second argument (index 1). Reading index 2
    // looked past the arguments, so set_floating(id, true) unfloated the
    // window instead of floating it.
    int floating = havel_toboolean(H, 1);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->windowManager().setFloating((uint64_t)id, floating != 0);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// ---- typed window ops (the IPC twins' paths, minus JSON extraction) ----
static int hf_set_window_opacity(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    double alpha = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 1.0;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowOpacityById((uint64_t)id, (float)alpha);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_set_window_fullscreen(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowFullscreenById((uint64_t)id, on != 0);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_set_window_always_on_top(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowAlwaysOnTopById((uint64_t)id, on != 0);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_move_to_workspace(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t ws = havel_gettop(H) >= 2 ? arg_int(H, 1) : -1;
    if (ctx && ctx->server && id >= 0 && ws >= 0) {
        bool ok = ctx->server->moveWindowToWorkspaceById((uint64_t)id, (uint32_t)ws);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

// window_at(x, y) -> the window id under the point, or -1.
static int hf_window_at(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    double x = havel_tonumber(H, 0);
    double y = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 0;
    int64_t id = ctx && ctx->server
        ? ctx->server->windowIdAt(x, y) : -1;
    havel_pushinteger(H, id);
    return HAVEL_OK;
}

// ---- wm.* dotted module adapter (signed decision (a), 2026-12-08) ----
// The compositor-native primitives modules/app/window.hv's class Window
// consumes behind display.isWayland. These call the SAME Server/
// CoreWindowManager methods the flat host fns call - one native
// implementation, two registration surfaces. The flat window_* names
// get deleted when the class's methods migrate onto this module.

// wm.list() -> array of {id, appId, title, workspace, focused,
// minimized, maximized, fullscreen, floating, alwaysOnTop, opacity,
// x, y, width, height} - one call for the class's info()/state()
// families instead of N round trips.
static int hf_wm_list(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (ctx && ctx->server) {
        for (Window* w : ctx->server->coreWindowManager().getAllWindows()) {
            if (!w) continue;
            havel_pushobject(H);
            havel_pushinteger(H, (int64_t)w->id());      havel_setfield(H, -2, "id");
            havel_pushstring(H, w->appId().c_str());     havel_setfield(H, -2, "appId");
            havel_pushstring(H, w->title().c_str());     havel_setfield(H, -2, "title");
            havel_pushinteger(H, (int64_t)w->workspace()); havel_setfield(H, -2, "workspace");
            havel_pushboolean(H, w->isFocused() ? 1 : 0);   havel_setfield(H, -2, "focused");
            havel_pushboolean(H, w->isMinimized() ? 1 : 0); havel_setfield(H, -2, "minimized");
            havel_pushboolean(H, w->isMaximized() ? 1 : 0); havel_setfield(H, -2, "maximized");
            havel_pushboolean(H, w->isFullscreen() ? 1 : 0);havel_setfield(H, -2, "fullscreen");
            havel_pushboolean(H, w->isFloating() ? 1 : 0);  havel_setfield(H, -2, "floating");
            havel_pushboolean(H, w->isAlwaysOnTop() ? 1 : 0); havel_setfield(H, -2, "alwaysOnTop");
            havel_pushnumber(H, (double)w->opacity());      havel_setfield(H, -2, "opacity");
            int x = 0, y = 0, gw = 0, gh = 0;
            if (ctx->server->windowGeometryById(w->id(), &x, &y, &gw, &gh)) {
                havel_pushinteger(H, x);  havel_setfield(H, -2, "x");
                havel_pushinteger(H, y);  havel_setfield(H, -2, "y");
                havel_pushinteger(H, gw); havel_setfield(H, -2, "width");
                havel_pushinteger(H, gh); havel_setfield(H, -2, "height");
            } else {
                havel_pushinteger(H, 0); havel_setfield(H, -2, "x");
                havel_pushinteger(H, 0); havel_setfield(H, -2, "y");
                havel_pushinteger(H, 0); havel_setfield(H, -2, "width");
                havel_pushinteger(H, 0); havel_setfield(H, -2, "height");
            }
            havel_arrayappend(H, -2);
        }
    }
    return HAVEL_OK;
}

// wm.state(id) -> {focused, minimized, maximized, fullscreen, floating,
// alwaysOnTop, opacity, workspace} or nil - single-window state read.
static int hf_wm_state(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        Window* w = ctx->server->coreWindowManager().getWindow((uint64_t)id);
        if (w) {
            havel_pushobject(H);
            havel_pushboolean(H, w->isFocused() ? 1 : 0);   havel_setfield(H, -2, "focused");
            havel_pushboolean(H, w->isMinimized() ? 1 : 0); havel_setfield(H, -2, "minimized");
            havel_pushboolean(H, w->isMaximized() ? 1 : 0); havel_setfield(H, -2, "maximized");
            havel_pushboolean(H, w->isFullscreen() ? 1 : 0);havel_setfield(H, -2, "fullscreen");
            havel_pushboolean(H, w->isFloating() ? 1 : 0);  havel_setfield(H, -2, "floating");
            havel_pushboolean(H, w->isAlwaysOnTop() ? 1 : 0); havel_setfield(H, -2, "alwaysOnTop");
            havel_pushnumber(H, (double)w->opacity());      havel_setfield(H, -2, "opacity");
            havel_pushinteger(H, (int64_t)w->workspace());  havel_setfield(H, -2, "workspace");
            return HAVEL_OK;
        }
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_focus(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().focusWindow((uint64_t)id);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_close(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().closeWindow((uint64_t)id);
    havel_pushnil(H);
    return HAVEL_OK;
}

// wm.minimize(id, on) - the flat minimize() had no un-minimize path;
// the class's show()/restore() need one.
static int hf_wm_minimize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        if (on) ctx->server->windowManager().minimizeWindow((uint64_t)id);
        else    ctx->server->windowManager().restoreWindow((uint64_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// wm.maximize(id, on) - CoreWindowManager::maximizeWindow toggles; the
// class's maximize(unmax) needs a directional primitive, so route
// through restore for off.
static int hf_wm_maximize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        Window* w = ctx->server->coreWindowManager().getWindow((uint64_t)id);
        if (w) {
            if (on) {
                if (!w->isMaximized())
                    ctx->server->windowManager().maximizeWindow((uint64_t)id);
            } else {
                if (w->isMaximized())
                    ctx->server->windowManager().restoreWindow((uint64_t)id);
            }
        }
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_restore(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().restoreWindow((uint64_t)id);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_move(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t x = arg_int(H, 1);
    int64_t y = arg_int(H, 2);
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().moveWindow((uint64_t)id, (int)x, (int)y);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_resize(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t w = arg_int(H, 1);
    int64_t h = arg_int(H, 2);
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().resizeWindow((uint64_t)id, (int)w, (int)h);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_set_floating(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0)
        ctx->server->windowManager().setFloating((uint64_t)id, on != 0);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_wm_set_opacity(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    double alpha = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 1.0;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowOpacityById((uint64_t)id, (float)alpha);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_wm_set_fullscreen(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowFullscreenById((uint64_t)id, on != 0);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_wm_set_always_on_top(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int on = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->setWindowAlwaysOnTopById((uint64_t)id, on != 0);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_wm_move_to_workspace(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int64_t ws = arg_int(H, 1);
    if (ctx && ctx->server && id >= 0 && ws >= 0)
        ctx->server->moveWindowToWorkspaceById((uint64_t)id, (uint32_t)ws);
    havel_pushnil(H);
    return HAVEL_OK;
}

// window_geometry(id) -> {x, y, width, height} or nil.
static int hf_window_geometry(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int x = 0, y = 0, w = 0, h = 0;
    if (ctx && ctx->server && id >= 0 &&
        ctx->server->windowGeometryById((uint64_t)id, &x, &y, &w, &h)) {
        havel_pushobject(H);
        havel_pushinteger(H, x);  havel_setfield(H, -2, "x");
        havel_pushinteger(H, y);  havel_setfield(H, -2, "y");
        havel_pushinteger(H, w);  havel_setfield(H, -2, "width");
        havel_pushinteger(H, h);  havel_setfield(H, -2, "height");
        return HAVEL_OK;
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// begin_drag(id, "move"|"resize"): the compositor-driven grab the
// decoration titlebar uses, script-triggered.
static int hf_begin_drag(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    int mode = 0;  // 0 = move
    if (havel_gettop(H) >= 2 && havel_type(H, 1) == HAVEL_TSTRING) {
        const char* s = arg_str(H, 1);
        mode = (s && std::string(s) == "resize") ? 1 : 0;
    } else if (havel_gettop(H) >= 2) {
        mode = (int)arg_int(H, 1);
    }
    if (ctx && ctx->server && id >= 0) {
        bool ok = ctx->server->beginDragById((uint64_t)id, mode);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_set_gamma(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    double g = arg_num(H, 0);
    if (ctx && ctx->server) ctx->server->setGamma((float)g);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_temperature(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t k = arg_int(H, 0);
    if (ctx && ctx->server) ctx->server->setTemperature((int)k);
    havel_pushnil(H);
    return HAVEL_OK;
}

// ---- per-output display (the for_output bridge variants; previously
// unreachable from any layer) ----
static int hf_set_output_gamma(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t index = arg_int(H, 0);
    double gamma = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 1.0;
    if (ctx && ctx->server && ctx->server->nativeHandle() && index >= 0) {
        havel_wlr_set_gamma_for_output(
            (havel_wlr_server_t*)ctx->server->nativeHandle(),
            (int)index, (float)gamma);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_output_temperature(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t index = arg_int(H, 0);
    int64_t kelvin = havel_gettop(H) >= 2 ? arg_int(H, 1) : 6500;
    if (ctx && ctx->server && ctx->server->nativeHandle() && index >= 0) {
        havel_wlr_set_temperature_for_output(
            (havel_wlr_server_t*)ctx->server->nativeHandle(),
            (int)index, (int)kelvin);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_output_brightness(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t index = arg_int(H, 0);
    double b = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 1.0;
    if (ctx && ctx->server && ctx->server->nativeHandle() && index >= 0) {
        havel_wlr_set_brightness_for_output(
            (havel_wlr_server_t*)ctx->server->nativeHandle(),
            (int)index, (float)b);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_brightness(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    double b = arg_num(H, 0);
    if (ctx && ctx->server) ctx->server->setBrightness((float)b);
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_notify(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // Copy immediately: havel_tostring shares one static buffer.
    const char* s0 = arg_str(H, 0);
    const char* s1 = havel_gettop(H) >= 2 ? arg_str(H, 1) : nullptr;
    std::string summary = s0 ? s0 : "";
    std::string body = s1 ? s1 : "";
    if (ctx && ctx->server) {
        ctx->server->showNotification("havel-wm", summary, body, 5000);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_log(HavelState* H, void*) {
    const char* msg = arg_str(H, 0);
    LOG_INFO("[Havel] %s", msg ? msg : "");
    havel_pushnil(H);
    return HAVEL_OK;
}

static bool io_keycode_for_keysym(xkb_keysym_t keysym, uint32_t* evdev,
                                  bool* needsShift) {
    return havel_wlr_keycode_for_keysym(keysym, evdev, needsShift);
}

static xkb_keysym_t io_keysym_from_name(std::string name) {
    if (name == "ctrl" || name == "control") name = "Control_L";
    else if (name == "alt") name = "Alt_L";
    else if (name == "shift") name = "Shift_L";
    else if (name == "super" || name == "meta" || name == "win") name = "Super_L";
    else if (name == "enter" || name == "return") name = "Return";
    else if (name == "esc" || name == "escape") name = "Escape";
    else if (name == "backspace") name = "BackSpace";
    else if (name == "pageup" || name == "page_up") name = "Prior";
    else if (name == "pagedown" || name == "page_down") name = "Next";
    return xkb_keysym_from_name(name.c_str(), XKB_KEYSYM_CASE_INSENSITIVE);
}

static bool io_inject_keysym(HavelCompositorCtx* ctx, xkb_keysym_t keysym,
                             bool pressed) {
    if (!ctx || !ctx->server || !ctx->server->nativeHandle()) return false;
    uint32_t code = 0;
    bool needsShift = false;
    if (!io_keycode_for_keysym(keysym, &code, &needsShift)) return false;
    auto* native =
        static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle());
    if (pressed) {
        uint32_t shiftCode = 0;
        if (needsShift) {
            bool shiftNeedsShift = false;
            if (!io_keycode_for_keysym(XKB_KEY_Shift_L, &shiftCode,
                                       &shiftNeedsShift)) return false;
            if (!havel_wlr_inject_key(native, shiftCode, true)) return false;
        }
        if (!havel_wlr_inject_key(native, code, true)) {
            if (needsShift) havel_wlr_inject_key(native, shiftCode, false);
            return false;
        }
    } else {
        const bool keyReleased = havel_wlr_inject_key(native, code, false);
        bool shiftReleased = true;
        if (needsShift) {
            uint32_t shiftCode = 0;
            bool shiftNeedsShift = false;
            if (!io_keycode_for_keysym(XKB_KEY_Shift_L, &shiftCode,
                                       &shiftNeedsShift)) return false;
            shiftReleased = havel_wlr_inject_key(native, shiftCode, false);
        }
        return keyReleased && shiftReleased;
    }
    return true;
}

static int hf_io_send_key_state(HavelState* H, bool pressed) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const char* rawName = arg_str(H, 0);
    const xkb_keysym_t keysym =
        rawName ? io_keysym_from_name(rawName) : XKB_KEY_NoSymbol;
    const bool ok = keysym != XKB_KEY_NoSymbol &&
                    io_inject_keysym(ctx, keysym, pressed);
    if (!ok) {
        LOG_WARN("[Havel] io key injection could not resolve or deliver key '%s'",
                 rawName ? rawName : "");
    }
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_key_down(HavelState* H, void*) {
    return hf_io_send_key_state(H, true);
}

static int hf_io_key_up(HavelState* H, void*) {
    return hf_io_send_key_state(H, false);
}

static int hf_io_send_named_key(HavelState* H, void*) {
    return hf_io_send_key_state(H, havel_gettop(H) >= 2 &&
                                   havel_toboolean(H, 1) != 0);
}

static int hf_io_send_key(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const char* rawName = arg_str(H, 0);
    const xkb_keysym_t keysym =
        rawName ? io_keysym_from_name(rawName) : XKB_KEY_NoSymbol;
    const bool down = keysym != XKB_KEY_NoSymbol &&
                      io_inject_keysym(ctx, keysym, true);
    const bool up = down && io_inject_keysym(ctx, keysym, false);
    if (!up) {
        LOG_WARN("[Havel] io.sendKey could not resolve or deliver key '%s'",
                 rawName ? rawName : "");
    }
    havel_pushboolean(H, up ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_send_key_state_value(HavelState* H, void*) {
    bool pressed = false;
    if (havel_gettop(H) >= 2) {
        if (havel_isboolean(H, 1)) {
            pressed = havel_toboolean(H, 1) != 0;
        } else if (havel_type(H, 1) == HAVEL_TSTRING) {
            const char* rawState = arg_str(H, 1);
            const std::string state = rawState ? rawState : "";
            if (state == "down" || state == "press") pressed = true;
            else if (state != "up" && state != "release") {
                havel_pushboolean(H, 0);
                return HAVEL_OK;
            }
        } else {
            havel_pushboolean(H, 0);
            return HAVEL_OK;
        }
    }
    return hf_io_send_key_state(H, pressed);
}

static int hf_io_send_modifiers(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const char* rawModifiers = arg_str(H, 0);
    const std::string modifiers = rawModifiers ? rawModifiers : "";
    const bool pressed = havel_gettop(H) >= 2 && havel_toboolean(H, 1) != 0;
    bool ok = true;
    size_t start = 0;
    while (start < modifiers.size()) {
        const size_t end = modifiers.find('+', start);
        const std::string name = modifiers.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        const xkb_keysym_t keysym = io_keysym_from_name(name);
        if (name.empty() || keysym == XKB_KEY_NoSymbol ||
            !io_inject_keysym(ctx, keysym, pressed)) {
            ok = false;
            break;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (!ok) {
        LOG_WARN("[Havel] io.sendModifiers could not resolve or deliver '%s'",
                 rawModifiers ? rawModifiers : "");
    }
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_sleep_ms(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const int64_t duration = arg_int(H, 0);
    if (!ctx || !ctx->vm || duration < 0) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    ctx->vm->suspendOrSleepMs(duration);
    havel_pushboolean(H, 1);
    return HAVEL_OK;
}

static bool next_utf8_codepoint(const std::string& text, size_t* offset,
                                uint32_t* codepoint) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    const size_t length = text.size();
    if (*offset >= length) return false;
    const unsigned char first = bytes[(*offset)++];
    int continuationCount = 0;
    uint32_t value = 0;
    if (first < 0x80) value = first;
    else if ((first & 0xE0) == 0xC0) {
        continuationCount = 1;
        value = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        continuationCount = 2;
        value = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
        continuationCount = 3;
        value = first & 0x07;
    } else {
        return false;
    }
    if (*offset + static_cast<size_t>(continuationCount) > length) return false;
    for (int i = 0; i < continuationCount; ++i) {
        const unsigned char next = bytes[(*offset)++];
        if ((next & 0xC0) != 0x80) return false;
        value = (value << 6) | (next & 0x3F);
    }
    if ((continuationCount == 1 && value < 0x80) ||
        (continuationCount == 2 && value < 0x800) ||
        (continuationCount == 3 && value < 0x10000) ||
        value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
        return false;
    }
    *codepoint = value;
    return true;
}

static int hf_io_send_text(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const char* rawText = arg_str(H, 0);
    const std::string text = rawText ? rawText : "";
    bool ok = ctx && ctx->server && ctx->server->nativeHandle();
    size_t offset = 0;
    while (ok && offset < text.size()) {
        uint32_t codepoint = 0;
        if (!next_utf8_codepoint(text, &offset, &codepoint)) {
            ok = false;
            break;
        }
        const xkb_keysym_t keysym = xkb_utf32_to_keysym(codepoint);
        uint32_t code = 0;
        bool needsShift = false;
        if (keysym == XKB_KEY_NoSymbol ||
            !io_keycode_for_keysym(keysym, &code, &needsShift)) {
            ok = false;
            break;
        }
        auto* native =
            static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle());
        if (needsShift) {
            uint32_t shiftCode = 0;
            bool shiftNeedsShift = false;
            if (!io_keycode_for_keysym(XKB_KEY_Shift_L, &shiftCode,
                                       &shiftNeedsShift)) {
                ok = false;
                break;
            }
            if (!havel_wlr_inject_key(native, shiftCode, true)) {
                ok = false;
                break;
            }
        }
        const bool keyPressed = havel_wlr_inject_key(native, code, true);
        const bool keyReleased = keyPressed &&
            havel_wlr_inject_key(native, code, false);
        if (!keyPressed || !keyReleased) {
            if (needsShift) {
                uint32_t shiftCode = 0;
                bool shiftNeedsShift = false;
                if (io_keycode_for_keysym(XKB_KEY_Shift_L, &shiftCode,
                                          &shiftNeedsShift)) {
                    havel_wlr_inject_key(native, shiftCode, false);
                }
            }
            ok = false;
            break;
        }
        if (needsShift) {
            uint32_t shiftCode = 0;
            bool shiftNeedsShift = false;
            if (!io_keycode_for_keysym(XKB_KEY_Shift_L, &shiftCode,
                                       &shiftNeedsShift)) {
                ok = false;
                break;
            }
            if (!havel_wlr_inject_key(native, shiftCode, false)) {
                ok = false;
                break;
            }
        }
    }
    if (!ok) {
        LOG_WARN("[Havel] io.sendKeys stopped at unsupported or invalid text");
    }
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

static bool io_pointer_position(HavelCompositorCtx* ctx, double* x, double* y) {
    return ctx && ctx->server && ctx->server->nativeHandle() &&
           havel_wlr_get_pointer(
               static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()),
               x, y);
}

static int hf_io_mouse_move(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    double x = 0, y = 0;
    const bool ok = io_pointer_position(ctx, &x, &y) &&
        havel_wlr_warp_pointer(
            static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()),
            x + havel_tonumber(H, 0), y + havel_tonumber(H, 1));
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_mouse_move_to(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const bool ok = ctx && ctx->server && ctx->server->nativeHandle() &&
        havel_wlr_warp_pointer(
            static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()),
            havel_tonumber(H, 0), havel_tonumber(H, 1));
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

static uint32_t io_mouse_button(int64_t button) {
    static constexpr uint32_t buttons[] = {
        BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_SIDE, BTN_EXTRA
    };
    return button > 0 && button <= static_cast<int64_t>(std::size(buttons))
        ? buttons[button - 1] : 0;
}

static bool io_set_mouse_button(HavelCompositorCtx* ctx, int64_t button,
                                bool pressed) {
    const uint32_t code = io_mouse_button(button);
    return code != 0 && ctx && ctx->server && ctx->server->nativeHandle() &&
        havel_wlr_click_pointer(
            static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()),
            code, pressed);
}

static int hf_io_mouse_click(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const int64_t button = havel_gettop(H) ? arg_int(H, 0) : 1;
    const bool down = io_set_mouse_button(ctx, button, true);
    const bool up = down && io_set_mouse_button(ctx, button, false);
    havel_pushboolean(H, up ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_mouse_down(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const int64_t button = havel_gettop(H) ? arg_int(H, 0) : 1;
    havel_pushboolean(H, io_set_mouse_button(ctx, button, true) ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_mouse_up(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    const int64_t button = havel_gettop(H) ? arg_int(H, 0) : 1;
    havel_pushboolean(H, io_set_mouse_button(ctx, button, false) ? 1 : 0);
    return HAVEL_OK;
}

static int hf_io_scroll(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    if (!ctx || !ctx->server || !ctx->server->nativeHandle()) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    havel_wlr_scroll_pointer(
        static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()),
        havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 0,
        havel_tonumber(H, 0));
    havel_pushboolean(H, 1);
    return HAVEL_OK;
}

static int hf_io_get_mouse_position(HavelState* H, void*) {
    auto* ctx = static_cast<HavelCompositorCtx*>(havel_getuserdata(H));
    double x = -1, y = -1;
    const bool ok = io_pointer_position(ctx, &x, &y);
    if (!ok) {
        havel_pushnil(H);
        return HAVEL_OK;
    }
    havel_pushobject(H);
    havel_pushnumber(H, x);
    havel_setfield(H, -2, "x");
    havel_pushnumber(H, y);
    havel_setfield(H, -2, "y");
    return HAVEL_OK;
}

static int hf_system_has_module(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    bool available = false;
    if (ctx && ctx->vm && havel_type(H, 0) == HAVEL_TSTRING) {
        const char* name = arg_str(H, 0);
        if (name && *name) {
            const std::string prefix = std::string(name) + ".";
            for (const std::string& functionName : ctx->vm->getHostFunctionNames()) {
                if (functionName.compare(0, prefix.size(), prefix) == 0) {
                    available = true;
                    break;
                }
            }
        }
    }
    havel_pushboolean(H, available ? 1 : 0);
    return HAVEL_OK;
}

// ---- input injection (the same paths the IPC warp/click/scroll use) ----
static int hf_warp_cursor(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    double x = havel_tonumber(H, 0);
    double y = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 0;
    if (ctx && ctx->server && ctx->server->nativeHandle()) {
        bool ok = havel_wlr_warp_pointer(
            (havel_wlr_server_t*)ctx->server->nativeHandle(), x, y);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_click_pointer(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t button = arg_int(H, 0);
    int pressed = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    if (ctx && ctx->server && ctx->server->nativeHandle() && button > 0) {
        bool ok = havel_wlr_click_pointer(
            (havel_wlr_server_t*)ctx->server->nativeHandle(),
            (uint32_t)button, pressed != 0);
        havel_pushboolean(H, ok ? 1 : 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 0);
    return HAVEL_OK;
}

static int hf_scroll_pointer(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // scroll("up"|"down"|"left"|"right", amount): name or signed amount.
    double dy = 0, dx = 0;
    if (havel_gettop(H) >= 1 && havel_type(H, 0) == HAVEL_TSTRING) {
        std::string dir = arg_str(H, 0) ? arg_str(H, 0) : "";
        double amount = havel_gettop(H) >= 2 ? havel_tonumber(H, 1) : 1.0;
        if (dir == "down") dy = amount;
        else if (dir == "up") dy = -amount;
        else if (dir == "right") dx = amount;
        else if (dir == "left") dx = -amount;
    } else {
        dy = havel_tonumber(H, 0);
    }
    if (ctx && ctx->server && ctx->server->nativeHandle()) {
        havel_wlr_scroll_pointer(
            (havel_wlr_server_t*)ctx->server->nativeHandle(), dx, dy);
        havel_pushnil(H);
        return HAVEL_OK;
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_pointer_position(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pushobject(H);
    double x = 0, y = 0;
    if (ctx && ctx->server && ctx->server->nativeHandle()) {
        havel_wlr_get_pointer(
            (havel_wlr_server_t*)ctx->server->nativeHandle(), &x, &y);
    }
    havel_pushnumber(H, x);
    havel_setfield(H, -2, "x");
    havel_pushnumber(H, y);
    havel_setfield(H, -2, "y");
    return HAVEL_OK;
}

// cursor_mode("auto"|"software"): how the pointer is composited. "auto"
// lets wlroots use a hardware cursor plane when the backend has one;
// "software" forces the cursor into the framebuffer, which is what shows
// up on backends that only advertise a plane and in screen captures.
//
//   cursor_mode("software")
static int hf_cursor_mode(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    std::string mode = arg_str(H, 0) ? arg_str(H, 0) : "";
    bool software = (mode == "software" || mode == "soft");
    if (ctx && ctx->server) {
        // Goes through the compositor's request path so it works even if
        // the C side is not wired up yet at config.hv time.
        ctx->server->requestSoftwareCursor(software);
    } else {
        LOG_WARN("[Havel] cursor_mode: no compositor context, ignored");
    }
    printf("[Havel] cursor_mode(%s)\n", software ? "software" : "auto");
    havel_pushnil(H);
    return HAVEL_OK;
}

// set_compositing(enabled): force wlroots to render the scene. When
// disabled, wlroots may use direct scan-out for an eligible scene.
static int hf_set_compositing(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    bool enabled = havel_toboolean(H, 0) != 0;
    if (ctx && ctx->server) {
        ctx->server->setCompositingEnabled(enabled);
    }
    havel_pushboolean(H, ctx && ctx->server ? ctx->server->compositingEnabled() : 0);
    return HAVEL_OK;
}

// toggle_compositing(): toggle forced scene rendering and return the
// resulting state.
static int hf_toggle_compositing(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    bool enabled = false;
    if (ctx && ctx->server) {
        enabled = ctx->server->toggleCompositing();
    }
    havel_pushboolean(H, enabled ? 1 : 0);
    return HAVEL_OK;
}

// lock_screen(): lock the screen (PAM-authenticated overlay that
// intercepts all input).
static int hf_lock_screen(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->lockScreen();
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_unlock_screen(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->unlockScreen();
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_is_screen_locked(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    bool locked = ctx && ctx->server && ctx->server->isScreenLocked();
    havel_pushboolean(H, locked ? 1 : 0);
    return HAVEL_OK;
}

static int hf_set_idle_lock(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // set_idle_lock(seconds): 0 disables idle locking.
    int64_t seconds = arg_int(H, 0);
    if (ctx && ctx->server && seconds >= 0) {
        ctx->server->setIdleLockTimeout((uint32_t)(seconds * 1000));
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_get_stats(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pushobject(H);
    if (ctx && ctx->server) {
        auto* s = ctx->server;
        havel_pushinteger(H, (int64_t)s->uptimeMs());
        havel_setfield(H, -2, "uptime_ms");
        havel_pushinteger(H, (int64_t)s->windowCount());
        havel_setfield(H, -2, "window_count");
        havel_pushinteger(H, (int64_t)s->workspaceCount());
        havel_setfield(H, -2, "workspace_count");
    }
    return HAVEL_OK;
}

static int hf_close_notification(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t id = arg_int(H, 0);
    if (ctx && ctx->server && id >= 0) {
        ctx->server->closeNotification((uint32_t)id);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// ---- workspaces: metadata and named/empty switching (IPC-twin paths) ----
static int hf_get_workspaces(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (!ctx || !ctx->server) return HAVEL_OK;
    auto* s = ctx->server;
    for (uint32_t i = 0; i < s->workspaceCount(); i++) {
        havel_pushobject(H);
        havel_pushinteger(H, (int64_t)i);
        havel_setfield(H, -2, "id");
        havel_pushboolean(H, i == s->activeWorkspaceId() ? 1 : 0);
        havel_setfield(H, -2, "active");
        havel_pushstring(H, s->workspaceName(i).c_str());
        havel_setfield(H, -2, "name");
        havel_pushstring(H, s->workspaceTag(i).c_str());
        havel_setfield(H, -2, "tag");
        havel_pushboolean(H, s->workspaceHidden(i) ? 1 : 0);
        havel_setfield(H, -2, "hidden");
        havel_arrayappend(H, -2);
    }
    return HAVEL_OK;
}

static int hf_set_workspace_name(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t ws = arg_int(H, 0);
    const char* name = havel_gettop(H) >= 2 ? arg_str(H, 1) : "";
    if (ctx && ctx->server && ws >= 0 && (uint32_t)ws < ctx->server->workspaceCount()) {
        ctx->server->setWorkspaceName((uint32_t)ws, name ? name : "");
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_workspace_tag(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t ws = arg_int(H, 0);
    const char* tag = havel_gettop(H) >= 2 ? arg_str(H, 1) : "";
    if (ctx && ctx->server && ws >= 0 && (uint32_t)ws < ctx->server->workspaceCount()) {
        ctx->server->setWorkspaceTag((uint32_t)ws, tag ? tag : "");
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_set_workspace_hidden(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t ws = arg_int(H, 0);
    int hidden = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 0;
    if (ctx && ctx->server && ws >= 0 && (uint32_t)ws < ctx->server->workspaceCount()) {
        ctx->server->setWorkspaceHidden((uint32_t)ws, hidden != 0);
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

static int hf_switch_to_workspace_named(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* name = havel_gettop(H) >= 1 ? arg_str(H, 0) : "";
    if (ctx && ctx->server && name && *name) {
        int ws = ctx->server->workspaceByName(name);
        if (ws < 0) ws = ctx->server->workspaceByTag(name);
        if (ws >= 0) {
            ctx->server->workspaceStepTo((uint32_t)ws);
            havel_pushinteger(H, (int64_t)ws);
            return HAVEL_OK;
        }
    }
    havel_pushinteger(H, -1);
    return HAVEL_OK;
}

static int hf_switch_to_last_empty_workspace(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) {
        int ws = ctx->server->lastEmptyWorkspace();
        if (ws >= 0) {
            ctx->server->workspaceStepTo((uint32_t)ws);
            havel_pushinteger(H, (int64_t)ws);
            return HAVEL_OK;
        }
    }
    havel_pushinteger(H, -1);
    return HAVEL_OK;
}

static int hf_move_window_relative(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* dir = havel_gettop(H) >= 1 ? arg_str(H, 0) : "next";
    if (ctx && ctx->server) {
        ctx->server->moveViewToWorkspaceRelative(dir && std::string(dir) == "prev");
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// ---- introspection (the IPC query twins' data, script-shaped) ----
static int hf_get_version(HavelState* H, void*) {
    havel_pushobject(H);
    havel_pushstring(H, "Havel WM");
    havel_setfield(H, -2, "name");
    havel_pushstring(H, "0.1.0");
    havel_setfield(H, -2, "version");
    havel_pushstring(H, "0.20");
    havel_setfield(H, -2, "wlroots");
    return HAVEL_OK;
}

static int hf_get_compositing(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    bool on = ctx && ctx->server && ctx->server->compositingEnabled();
    havel_pushboolean(H, on ? 1 : 0);
    return HAVEL_OK;
}

static int hf_get_display_settings(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pushobject(H);
    if (ctx && ctx->server) {
        auto* ds = ctx->server->displaySettings();
        havel_pushnumber(H, ds->gamma());
        havel_setfield(H, -2, "gamma");
        havel_pushnumber(H, (double)ds->temperature());
        havel_setfield(H, -2, "temperature");
        havel_pushnumber(H, ds->brightness());
        havel_setfield(H, -2, "brightness");
        havel_pushboolean(H, ds->isGrayscaleEnabled() ? 1 : 0);
        havel_setfield(H, -2, "grayscale");
        havel_pushboolean(H, ds->isNegativeEnabled() ? 1 : 0);
        havel_setfield(H, -2, "negative");
    }
    return HAVEL_OK;
}

// get_keybindings(): [{modifiers, keysym, name}, ...] - the same rows the
// IPC command returns, so scripts can document or re-bind defensively.
static int hf_get_keybindings(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (ctx && ctx->server) {
        for (const auto& kb : ctx->server->keybindingsForScripts()) {
            havel_pushobject(H);
            havel_pushinteger(H, (int64_t)kb.modifiers);
            havel_setfield(H, -2, "modifiers");
            havel_pushinteger(H, (int64_t)kb.keysym);
            havel_setfield(H, -2, "keysym");
            havel_pushstring(H, kb.name.c_str());
            havel_setfield(H, -2, "name");
            havel_arrayappend(H, -2);
        }
    }
    return HAVEL_OK;
}

// zoom(action, output = 0): "in"|"out"|"reset"|"toggle"|"mode" on one
// output, or "status" pushing the JSON state string.
static int hf_zoom(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // Copy: havel_tostring points into one static buffer (see hf_settings)
    std::string a = arg_str(H, 0) ? arg_str(H, 0) : "";
    int64_t output = havel_gettop(H) >= 1 ? arg_int(H, 1) : 0;
    if (ctx && ctx->server && !a.empty()) {
        auto* s = ctx->server;
        if (a == "in") s->zoomIn((int)output);
        else if (a == "out") s->zoomOut((int)output);
        else if (a == "reset") s->zoomReset((int)output);
        else if (a == "toggle") s->zoomToggle((int)output);
        else if (a == "push_start") s->zoomPushStart((int)output);
        else if (a == "push_end") s->zoomPushEnd((int)output);
        else if (a == "mode") {
            // zoom("mode", "lens" | 1): name or index from arg 1;
            // no argument cycles
            if (havel_gettop(H) >= 2) {
                std::string ms = arg_str(H, 1) ? arg_str(H, 1) : "";
                int mode;
                if (ms == "lens") mode = 1;
                else if (ms == "strip") mode = 2;
                else if (ms == "custom") mode = 3;
                else if (ms == "fullscreen") mode = 0;
                else mode = (int)arg_int(H, 1);
                s->zoomSetMode(mode);
            } else {
                s->zoomCycleMode();
            }
        }
        else if (a == "status") {
            std::string st = s->zoomStatusJson();
            havel_pushstring(H, st.c_str());
            return HAVEL_OK;
        }
    }
    havel_pushnil(H);
    return HAVEL_OK;
}

// set_wallpaper(path): PNG wallpaper behind all windows; "" clears
// back to the solid background colour.
static int hf_set_wallpaper(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    std::string path = arg_str(H, 0) ? arg_str(H, 0) : "";
    bool ok = ctx && ctx->server && ctx->server->setWallpaperFromFile(path);
    printf("[Havel] set_wallpaper(%s) -> %s\n", path.c_str(), ok ? "ok" : "failed");
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

// open_path(path): open a directory in the file manager or a file with
// its default application (xdg-open). Pushes a boolean result.
static int hf_open_path(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    std::string path = arg_str(H, 0) ? arg_str(H, 0) : "";
    bool ok = false;
    if (ctx && ctx->server && !path.empty()) {
        ok = ctx->server->openPath(path);
    }
    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

// settings(key) -> string (or nil when unset); settings(key, value) sets
// and applies the setting live.
static int hf_settings(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // Copy immediately: havel_tostring returns a pointer into one static
    // buffer, so a later arg_str call would alias an earlier result.
    const char* k = arg_str(H, 0);
    std::string key = k ? k : "";
    if (key.empty() || !ctx || !ctx->server) {
        havel_pushnil(H);
        return HAVEL_OK;
    }
    if (havel_gettop(H) >= 2) {
        const char* v = arg_str(H, 1);
        std::string value = v ? v : "";
        // settingsSet returns false when a typed key rejects the value;
        // surface that so scripts can detect the failure.
        havel_pushboolean(H, ctx->server->settingsSet(key, value) ? 1 : 0);
        return HAVEL_OK;
    }
    auto value = ctx->server->settingsGet(key);
    if (value) {
        havel_pushstring(H, value->c_str());
    } else {
        havel_pushnil(H);
    }
    return HAVEL_OK;
}

// reload_config(): re-run config.hv (drops script keybindings first so
// re-registration succeeds). Pushes true, or false + last_error on a
// broken config.
static int hf_reload_config(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (!ctx || !ctx->server) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    std::string err = ctx->server->reloadHavelConfig();
    if (!err.empty()) {
        printf("[Havel] reload_config failed: %s\n", err.c_str());
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    havel_pushboolean(H, 1);
    return HAVEL_OK;
}

// ---------------------------------------------------------------------------
// Declarative configuration statements (all applied live)
// ---------------------------------------------------------------------------

// gaps(px): tiling gap between and around tiled windows.
static int hf_gaps(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->setGaps((int)arg_int(H, 0));
    havel_pushnil(H);
    return HAVEL_OK;
}

// border_size(px): decoration border thickness.
static int hf_border_size(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->setBorderWidth((int)arg_int(H, 0));
    havel_pushnil(H);
    return HAVEL_OK;
}

// animations(bool): enable/disable view animations.
static int hf_animations(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->setAnimationsEnabled(havel_toboolean(H, 0) != 0);
    havel_pushnil(H);
    return HAVEL_OK;
}

// floating_rule(app_id): windows with this app id spawn floating.
static int hf_floating_rule(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* id = arg_str(H, 0);
    if (ctx && ctx->server && id) ctx->server->addFloatingRule(id);
    havel_pushnil(H);
    return HAVEL_OK;
}

// ---------------------------------------------------------------------------
// Window rules
// ---------------------------------------------------------------------------

// Read a field of the object argument. havel_getfield pushes the value
// (null when the field is missing); it is popped again here.
static bool object_field_str(HavelState* H, int objIdx, const char* key,
                             std::string* out) {
    havel_getfield(H, objIdx, key);
    int top = havel_gettop(H);
    bool found = false;
    if (top > 0) {
        int idx = top - 1;
        if (havel_isstring(H, idx)) {
            // havel_tostring points into one shared buffer: copy at once.
            const char* value = havel_tostring(H, idx);
            if (value) {
                *out = value;
                found = true;
            }
        }
    }
    havel_pop(H, 1);
    return found;
}

// Read a numeric (or boolean) field of the object argument.
static bool object_field_int(HavelState* H, int objIdx, const char* key,
                             int64_t* out) {
    havel_getfield(H, objIdx, key);
    int top = havel_gettop(H);
    bool found = false;
    if (top > 0) {
        int idx = top - 1;
        if (arg_is_number(H, idx)) {
            *out = havel_tointeger(H, idx);
            found = true;
        } else if (havel_isboolean(H, idx)) {
            *out = havel_toboolean(H, idx);
            found = true;
        }
    }
    havel_pop(H, 1);
    return found;
}

// window_rule({ app_id: "foot", floating: true }): match a window by app
// id, title, class (wm_class) or role (wm_role) and force floating, size,
// position and workspace. Every criterion the rule carries has to match.
//
//   window_rule({ app_id: "steam", floating: true })
//   window_rule({ title: "Preferences", width: 800, height: 600 })
//   window_rule({ app_id: "gimp", wm_class: "Gimp", workspace: 2 })
//
// Returns the id of the stored rule (nil when the rule was rejected).
static int hf_window_rule(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (!ctx || !ctx->server || havel_gettop(H) < 1 || !havel_isobject(H, 0)) {
        havel_pushnil(H);
        return HAVEL_OK;
    }

    WindowRule rule;
    object_field_str(H, 0, "id", &rule.id);
    object_field_str(H, 0, "app_id", &rule.appId);
    object_field_str(H, 0, "title", &rule.title);
    object_field_str(H, 0, "wm_class", &rule.cls);
    object_field_str(H, 0, "wm_role", &rule.role);

    int64_t value = 0;
    if (object_field_int(H, 0, "floating", &value)) {
        rule.forceFloating = true;
        rule.floating = value != 0;
    }
    if (object_field_int(H, 0, "width", &value)) {
        rule.forceWidth = true;
        rule.width = static_cast<int>(value);
    }
    if (object_field_int(H, 0, "height", &value)) {
        rule.forceHeight = true;
        rule.height = static_cast<int>(value);
    }
    if (object_field_int(H, 0, "x", &value)) {
        rule.forceX = true;
        rule.x = static_cast<int>(value);
    }
    if (object_field_int(H, 0, "y", &value)) {
        rule.forceY = true;
        rule.y = static_cast<int>(value);
    }
    if (object_field_int(H, 0, "workspace", &value)) {
        rule.forceWorkspace = true;
        rule.workspace = static_cast<uint32_t>(value);
    }

    std::string id = ctx->server->addWindowRule(rule);
    if (id.empty()) {
        havel_pushnil(H);
    } else {
        havel_pushstring(H, id.c_str());
    }
    return HAVEL_OK;
}

// window_rule_remove(id): drop a window rule.
static int hf_window_rule_remove(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* id = arg_str(H, 0);
    bool removed = false;
    if (ctx && ctx->server && id && *id) {
        removed = ctx->server->removeWindowRule(id);
    }
    havel_pushboolean(H, removed ? 1 : 0);
    return HAVEL_OK;
}

// window_rules(): the stored window rules.
static int hf_window_rules(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (!ctx || !ctx->server) return HAVEL_OK;

    for (const WindowRule& rule : ctx->server->windowRules()) {
        havel_pushobject(H);
        havel_pushstring(H, rule.id.c_str());
        havel_setfield(H, -2, "id");
        havel_pushstring(H, rule.appId.c_str());
        havel_setfield(H, -2, "app_id");
        havel_pushstring(H, rule.title.c_str());
        havel_setfield(H, -2, "title");
        havel_pushstring(H, rule.cls.c_str());
        havel_setfield(H, -2, "wm_class");
        havel_pushstring(H, rule.role.c_str());
        havel_setfield(H, -2, "wm_role");
        if (rule.forceFloating) {
            havel_pushboolean(H, rule.floating);
            havel_setfield(H, -2, "floating");
        }
        if (rule.forceWidth) {
            havel_pushinteger(H, rule.width);
            havel_setfield(H, -2, "width");
        }
        if (rule.forceHeight) {
            havel_pushinteger(H, rule.height);
            havel_setfield(H, -2, "height");
        }
        if (rule.forceX) {
            havel_pushinteger(H, rule.x);
            havel_setfield(H, -2, "x");
        }
        if (rule.forceY) {
            havel_pushinteger(H, rule.y);
            havel_setfield(H, -2, "y");
        }
        if (rule.forceWorkspace) {
            havel_pushinteger(H, static_cast<int64_t>(rule.workspace));
            havel_setfield(H, -2, "workspace");
        }
        havel_arrayappend(H, -2);
    }
    return HAVEL_OK;
}

// default_layout(name): "master" (built-in) or a custom-layouts name
// (grid, horizontal, vertical) routed to the plugin.
static int hf_default_layout(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* name = arg_str(H, 0);
    if (ctx && ctx->server && name) ctx->server->setDefaultLayout(name);
    havel_pushnil(H);
    return HAVEL_OK;
}

// workspace_count(n): 1..10 visible workspaces. Shrinking rehomes the
// windows of removed workspaces into the last surviving one.
static int hf_workspace_count(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (ctx && ctx->server) ctx->server->setWorkspaceCount((uint32_t)arg_int(H, 0));
    havel_pushnil(H);
    return HAVEL_OK;
}

// monitor_rule(name, x, y): pin an output to a layout position instead
// of the automatic side-by-side placement.
static int hf_monitor_rule(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    const char* name = arg_str(H, 0);
    if (ctx && ctx->server && name)
        ctx->server->addMonitorRule(name, (int)arg_int(H, 1), (int)arg_int(H, 2));
    havel_pushnil(H);
    return HAVEL_OK;
}

// plugin_config(plugin, key, value): set a plugin setting from config.hv
// and apply it live. Values are strings; numbers/bools are converted
// here so `plugin_config("alt_tab", "columns", 4)` works.
//
//   plugin_config("alt_tab", "columns", 2)
//   plugin_config("alt_tab", "monitor", "main")
//   plugin_config("alt_tab", "keybinding", "Meta+Tab")
static int hf_plugin_config(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // Copy immediately: havel_tostring returns a shared static buffer, so
    // holding several arg pointers at once aliases them all to the last
    // converted value.
    std::string plugin = arg_str(H, 0) ? arg_str(H, 0) : "";
    std::string key = arg_str(H, 1) ? arg_str(H, 1) : "";
    if (!ctx || !ctx->server || plugin.empty() || key.empty()) {
        havel_pushnil(H);
        return HAVEL_OK;
    }

    std::string value;
    if (havel_gettop(H) >= 3) {
        if (havel_isboolean(H, 2)) {
            value = havel_toboolean(H, 2) ? "true" : "false";
        } else if (arg_is_number(H, 2)) {
            double d = havel_tonumber(H, 2);
            char buf[64];
            if (d == (long long)d) snprintf(buf, sizeof buf, "%lld", (long long)d);
            else snprintf(buf, sizeof buf, "%g", d);
            value = buf;
        } else {
            const char* s = arg_str(H, 2);
            value = s ? s : "";
        }
    }

    PluginConfig::getInstance().setValue(plugin, key, value);
    ctx->server->pluginManager().reloadPluginSettings(plugin);
    printf("[Havel] plugin_config(%s, %s, %s)\n", plugin.c_str(), key.c_str(), value.c_str());
    havel_pushnil(H);
    return HAVEL_OK;
}

// io.injectKey(code, pressed): script-driven input synthesis, the
// Wayland equivalent of the monorepo's X11 io.send. Feeds the key
// through the compositor's persistent virtual keyboard or current seat
// keyboard, and reports when neither can accept the event.
// Code is the evdev keycode (the handler adds 8 for xkb).
extern "C" void havel_wlr_schedule_screenshot(struct havel_wlr_server*);
static int hf_inject_key(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    int64_t code = arg_int(H, 0);
    int pressed = havel_gettop(H) >= 2 ? havel_toboolean(H, 1) : 1;
    bool sent = false;
    if (ctx && ctx->server && code >= 0) {
        void* native = ctx->server->nativeHandle();
        if (native) {
            sent = havel_wlr_inject_key((struct havel_wlr_server*)native,
                                        (uint32_t)code, pressed != 0);
        }
    }
    havel_pushboolean(H, sent ? 1 : 0);
    return HAVEL_OK;
}

static int hf_screenshot_capture(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (!ctx || !ctx->server || !ctx->server->havelHost() ||
        !ctx->server->nativeHandle() || !havel_isfunction(H, 0)) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }

    auto callback = ctx->server->havelHost()->storeCallback(0, "screenshot.capture");
    if (callback.id == 0) {
        const char* err = havel_errmsg(H);
        LOG_WARN("[Havel] screenshot.captureAsync could not register callback%s%s",
                 err && *err ? ": " : "", err && *err ? err : "");
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    ctx->server->havelHost()->queueScreenshotCapture(callback);
    havel_wlr_schedule_screenshot(
        static_cast<struct havel_wlr_server*>(ctx->server->nativeHandle()));
    havel_pushboolean(H, 1);
    return HAVEL_OK;
}

static int hf_get_workspace(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    // Server::activeWorkspaceId owns the truth: the WindowManager
    // projection derives from its focused window, which reports 0 with
    // no windows (observed live: workspace(2) switched but the script
    // still read 0). The IPC get_workspaces path already reported 2.
    uint32_t ws = ctx && ctx->server ? ctx->server->activeWorkspaceId() : 0;
    havel_pushinteger(H, (int64_t)ws);
    return HAVEL_OK;
}

// get_monitors(): connected outputs with layout geometry, mirroring
// get_windows. Two-pass against the bridge so the Havel layer never has
// to guess a buffer size: count first, then fetch.
static int hf_get_monitors(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (!ctx || !ctx->server) return HAVEL_OK;

    const int kMaxName = 64;
    int count = ctx->server->enumerateOutputs(
        0, nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    if (count <= 0) return HAVEL_OK;

    std::vector<char> names((size_t)count * kMaxName, 0);
    std::vector<int> px(count), py(count), pw(count), ph(count),
                     pen(count), ppr(count);
    int n = ctx->server->enumerateOutputs(
        count, names.data(), kMaxName,
        px.data(), py.data(), pw.data(), ph.data(), pen.data(), ppr.data());

    for (int i = 0; i < n; i++) {
        havel_pushobject(H);
        havel_pushstring(H, names.data() + (size_t)i * kMaxName);
        havel_setfield(H, -2, "name");
        havel_pushinteger(H, px[i]);
        havel_setfield(H, -2, "x");
        havel_pushinteger(H, py[i]);
        havel_setfield(H, -2, "y");
        havel_pushinteger(H, pw[i]);
        havel_setfield(H, -2, "width");
        havel_pushinteger(H, ph[i]);
        havel_setfield(H, -2, "height");
        havel_pushboolean(H, pen[i]);
        havel_setfield(H, -2, "enabled");
        havel_pushboolean(H, ppr[i]);
        havel_setfield(H, -2, "primary");
        havel_arrayappend(H, -2);
    }
    return HAVEL_OK;
}

static int hf_get_windows(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    havel_pusharray(H);
    if (ctx && ctx->server) {
        auto windows = ctx->server->windowManager().getAllWindows();
        for (const auto& w : windows) {
            // Window object: {id, app_id, title, workspace}
            havel_pushobject(H);
            havel_pushinteger(H, (int64_t)w.id);
            havel_setfield(H, -2, "id");
            havel_pushstring(H, w.appId.c_str());
            havel_setfield(H, -2, "app_id");
            havel_pushstring(H, w.title.c_str());
            havel_setfield(H, -2, "title");
            havel_pushinteger(H, (int64_t)w.workspace);
            havel_setfield(H, -2, "workspace");
            havel_arrayappend(H, -2);
        }
    }
    return HAVEL_OK;
}

// ---------------------------------------------------------------------------
// keybind(spec, fn): Havel-defined keybindings
// ---------------------------------------------------------------------------

// Convert a compact havel hotkey spec ("^+F1", "#Return", "!" alone)
// into the canonical "Meta+Shift+..." form PluginConfig understands.
static std::string hotkeySpecToBinding(const std::string& hk) {
    std::string mods;
    std::string key;
    size_t i = 0;
    for (; i < hk.size(); ++i) {
        char c = hk[i];
        if (c == '^') mods += "Ctrl+";
        else if (c == '#') mods += "Meta+";
        else if (c == '!') mods += "Alt+";
        else if (c == '+' && i + 1 < hk.size()) mods += "Shift+";  // '+' followed by key
        else if (c == '+' && i + 1 >= hk.size()) { key = "+"; }       // "+" alone is the key
        else { key = hk.substr(i); break; }
    }
    if (key.empty()) key = hk;  // nothing consumed as modifiers
    if (key == "->") key = "Plus";  // only "+" would've consumed by typo; guard
    return mods + key;
}

static int hf_keybind(HavelState* H, void*) {
    auto* ctx = (HavelCompositorCtx*)havel_getuserdata(H);
    if (!ctx || !ctx->server) {
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }
    std::string rawSpec = arg_str(H, 0) ? arg_str(H, 0) : "";
    int arg1type = havel_type(H, 1);
    // Any non-nil value qualifies: closures arrive as FUNCTION_OBJ_ID
    // values which don't satisfy the capi's TFUNCTION mapping over the
    // bridge. The runtime decides callable-ness at callback time.
    if (rawSpec.empty() || arg1type == HAVEL_TNIL) {
        LOG_WARN("[Havel] keybind: needs (\"Mods+Key\", fn)");
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }

    // Translate havel hotkey syntax ("^+F1", "#Return", "!F1") into the
    // binding spec ("Ctrl+Shift+F1", "Meta+Return", "Alt+F1") so both the
    // host-function form keybind("Meta+Return", fn) and the language sugar
    // ^+F1 => {...} land in the same table.
    std::string spec = hotkeySpecToBinding(rawSpec);

    uint32_t mods = 0, keysym = 0;
    if (!PluginConfig::parseKeybindingSpec(spec.c_str(), &mods, &keysym)) {
        LOG_WARN("[Havel] keybind: unrecognized binding spec '%s' (translated: '%s')",
                 rawSpec.c_str(), spec.c_str());
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }

    HavelHost* host = ctx->server->havelHost();
    auto callback = host->storeCallback(1, spec);
    if (callback.id == 0) {
        LOG_WARN("[Havel] keybind: could not create persistent callback");
        havel_pushboolean(H, 0);
        return HAVEL_OK;
    }

    auto* vm = host->vm();
    // callbackId is the VM's own CallbackId - spawnCallback resolves it to
    // a callable at fire time. No goroutine id is captured: an earlier
    // design parked a goroutine at registration and woke that gid here,
    // which needed deferral (the goroutine could not be created
    // mid-VM::execute) and still never resumed (TRIGGERED logged,
    // closure silent - observed).
    uint64_t callbackId = callback.callbackId;
    bool ok = ctx->server->registerHavelKeybinding(mods, keysym,
        ("havel:" + std::string(spec)).c_str(),
        [vm, callbackId]() {
            if (!vm) return;
            auto* scheduler = vm->getScheduler();
            if (!scheduler) return;
            // Fire exactly like the language's own event listeners
            // (VMHostFunctions.cpp): spawnCallback(CallbackId, HOTKEY)
            // pins the callable to its chunk at fire time
            // (pinCallableAsClosure), so a closure from a chunk that is
            // no longer current still runs.
            auto fire = [vm, callbackId]() {
                vm->spawnCallback(callbackId, compiler::FiberPriority::HOTKEY, {});
            };
            if (scheduler->isVMThread()) fire();
            else scheduler->deferToVM(std::move(fire));
            scheduler->notifyWakeup();
        });
    if (!ok) {
        host->discardCallback(callback);
    }

    havel_pushboolean(H, ok ? 1 : 0);
    return HAVEL_OK;
}

// ---------------------------------------------------------------------------
// HavelHost
// ---------------------------------------------------------------------------

HavelHost::HavelHost() = default;

HavelHost::~HavelHost() {
    m_executionEngine.reset();
    m_eventQueue.reset();
    m_vm = nullptr;
    if (m_H) {
        havel_close(m_H);
        m_H = nullptr;
    }
}

bool HavelHost::init(Server* server) {
    if (m_initialized) return true;
    m_server = server;

    m_H = havel_newstate();
    if (!m_H) {
        m_lastError = "havel_newstate failed";
        return false;
    }
    // Script modules (use compositor, use window, modules/app/*) resolve
    // against the monorepo's modules tree; the C API state starts with no
    // search paths (HavelEngine's installer never runs on this path).
#ifdef HAVEL_MODULES_PATH
    havel_add_search_path(m_H, HAVEL_MODULES_PATH "/lang");
    havel_add_search_path(m_H, HAVEL_MODULES_PATH "/std");
    havel_add_search_path(m_H, HAVEL_MODULES_PATH "/app");
    havel_add_search_path(m_H, HAVEL_MODULES_PATH);
#endif

    m_vm = havel_cpp_vm(m_H);
    if (!m_vm) {
        m_lastError = "Havel C++ VM bridge unavailable";
        havel_close(m_H);
        m_H = nullptr;
        return false;
    }
#ifdef HAVEL_MODULES_SO_PATH
    // Native module plugins (sys, env, ffi, shell, ...): dlopened
    // havel_mod_<name>.so files built alongside the dependency. Needs
    // the VM bridge pointer, hence after havel_cpp_vm above.
    m_vm->moduleLoader().addModuleSoPath(HAVEL_MODULES_SO_PATH);

    // Preload the EAGER plugins the way Modules::installStdLib does for
    // the engine path: their register_fn publishes the sys.* / shell.*
    // / ffi.* host functions that script modules (modules/std/env.hv
    // wraps sys.env, etc.) call at load time. Without this the first
    // `use env` fails with "Unknown member 'env' on module namespace
    // 'sys'" - the source module resolved, its host fns didn't exist.
    {
        static havel::Loader pluginLoader;
        pluginLoader.addModulePaths();
        pluginLoader.addSearchPath(HAVEL_MODULES_SO_PATH);
        m_vm->setPluginLoader(&pluginLoader);
        havel::compiler::VMApi api(*m_vm);
        for (auto& mod : pluginLoader.scanModules()) {
            if (!mod.eager) continue;
            if (auto plugin = pluginLoader.loadModulePlugin(mod.name)) {
                havel::compiler::VM::HostModuleScope scope(*m_vm, mod.name);
                plugin->register_fn(static_cast<void*>(&api));
            }
        }
    }
#endif
    auto& scheduler = compiler::Scheduler::instance();
    m_vm->setScheduler(&scheduler);
    scheduler.start();
    m_eventQueue = std::make_unique<compiler::EventQueue>();
    m_executionEngine = std::make_unique<compiler::ExecutionEngine>(
        m_vm, &scheduler, m_eventQueue.get());
    m_executionEngine->setScriptReady(true);

    m_context = std::make_unique<HavelCompositorCtx>(HavelCompositorCtx{server, m_vm});
    havel_setuserdata(m_H, m_context.get());

    // The SDK-side compiler hook self-registers through a static
    // initializer; lazy archive linking can drop that object (nothing
    // references the TU otherwise), which makes every loadstring/eval
    // report "no compiler available in this runtime". Reference it
    // explicitly so the real pipeline is always the registered hook.
    havel::compiler::registerSourceModuleCompilerHook();

    registerHostFunctions();
    m_initialized = true;
    LOG_INFO("[Havel] Language embedded (%s)", havel_version());
    return true;
}

void HavelHost::executeFrame() {
    if (m_executionEngine) m_executionEngine->executeFrame();
}

void HavelHost::registerHostFunctions() {
    havel_pushcfunction_with_ctx(m_H, hf_spawn, nullptr, "spawn");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_workspace, nullptr, "workspace");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_workspace_next, nullptr, "workspace_next");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_workspace_prev, nullptr, "workspace_prev");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_focus, nullptr, "focus");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_close_window, nullptr, "close_window");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_close_notification, nullptr, "close_notification");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_minimize, nullptr, "minimize");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_maximize, nullptr, "maximize");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_restore, nullptr, "restore");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_move, nullptr, "move");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_resize, nullptr, "resize");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_floating, nullptr, "set_floating");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_window_opacity, nullptr, "set_window_opacity");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_window_fullscreen, nullptr, "set_window_fullscreen");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_window_always_on_top, nullptr, "set_window_always_on_top");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_move_to_workspace, nullptr, "move_to_workspace");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_window_at, nullptr, "window_at");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_window_geometry, nullptr, "window_geometry");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_begin_drag, nullptr, "begin_drag");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_gamma, nullptr, "set_gamma");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_temperature, nullptr, "set_temperature");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_brightness, nullptr, "set_brightness");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_output_gamma, nullptr, "set_output_gamma");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_output_temperature, nullptr, "set_output_temperature");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_output_brightness, nullptr, "set_output_brightness");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_notify, nullptr, "notify");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_log, nullptr, "log");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_warp_cursor, nullptr, "warp_cursor");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_click_pointer, nullptr, "click_pointer");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_scroll_pointer, nullptr, "scroll_pointer");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_pointer_position, nullptr, "pointer_position");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_plugin_config, nullptr, "plugin_config");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_cursor_mode, nullptr, "cursor_mode");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_compositing, nullptr, "set_compositing");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_toggle_compositing, nullptr, "toggle_compositing");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_lock_screen, nullptr, "lock_screen");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_unlock_screen, nullptr, "unlock_screen");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_is_screen_locked, nullptr, "is_screen_locked");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_idle_lock, nullptr, "set_idle_lock");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_stats, nullptr, "get_stats");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_version, nullptr, "get_version");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_compositing, nullptr, "get_compositing");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_display_settings, nullptr, "get_display_settings");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_keybindings, nullptr, "get_keybindings");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_workspaces, nullptr, "get_workspaces");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_workspace_name, nullptr, "set_workspace_name");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_workspace_tag, nullptr, "set_workspace_tag");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_workspace_hidden, nullptr, "set_workspace_hidden");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_switch_to_workspace_named, nullptr, "switch_to_workspace_named");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_switch_to_last_empty_workspace, nullptr, "switch_to_last_empty_workspace");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_move_window_relative, nullptr, "move_window_relative");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_zoom, nullptr, "zoom");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_set_wallpaper, nullptr, "set_wallpaper");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_open_path, nullptr, "open_path");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_settings, nullptr, "settings");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_reload_config, nullptr, "reload_config");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_gaps, nullptr, "gaps");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_border_size, nullptr, "border_size");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_animations, nullptr, "animations");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_floating_rule, nullptr, "floating_rule");
    havel_pushcfunction_with_ctx(m_H, hf_window_rule, nullptr, "window_rule");
    havel_pushcfunction_with_ctx(m_H, hf_window_rule_remove, nullptr, "window_rule_remove");
    havel_pushcfunction_with_ctx(m_H, hf_window_rules, nullptr, "window_rules");
    havel_pop(m_H, 4);
    havel_pushcfunction_with_ctx(m_H, hf_default_layout, nullptr, "default_layout");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_workspace_count, nullptr, "workspace_count");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_monitor_rule, nullptr, "monitor_rule");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_monitors, nullptr, "get_monitors");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_workspace, nullptr, "get_workspace");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_get_windows, nullptr, "get_windows");
    havel_pop(m_H, 1);
    havel_pushcfunction_with_ctx(m_H, hf_inject_key, nullptr, "io.injectKey");
    havel_pop(m_H, 1);
    struct IoFn { int (*fn)(HavelState*, void*); const char* name; };
    const IoFn ioFns[] = {
        {hf_io_send_text,            "io._send"},
        {hf_io_send_named_key,       "io._sendX11Key"},
        {hf_io_send_key,             "io.sendKey"},
        {hf_io_send_text,            "io.sendKeys"},
        {hf_io_send_text,            "io.sendText"},
        {hf_io_key_down,             "io.keyDown"},
        {hf_io_key_up,               "io.keyUp"},
        {hf_io_send_key_state_value, "io.sendKeyState"},
        {hf_io_send_modifiers,       "io.sendModifiers"},
        {hf_io_sleep_ms,             "io._sleepMs"},
        {hf_io_mouse_move,           "io._mouseMove"},
        {hf_io_mouse_move_to,        "io._mouseMoveTo"},
        {hf_io_mouse_click,          "io._mouseClick"},
        {hf_io_mouse_down,           "io._mouseDown"},
        {hf_io_mouse_up,             "io._mouseUp"},
        {hf_io_scroll,               "io._scroll"},
        {hf_io_get_mouse_position,   "io._getMousePosition"},
        {hf_io_mouse_move,           "io.mouseMove"},
        {hf_io_mouse_move_to,        "io.mouseMoveTo"},
        {hf_io_mouse_click,          "io.mouseClick"},
        {hf_io_mouse_down,           "io.mousePress"},
        {hf_io_mouse_up,             "io.mouseRelease"},
        {hf_io_scroll,               "io.scroll"},
        {hf_io_get_mouse_position,   "io.getMousePosition"},
    };
    for (const IoFn& f : ioFns) {
        havel_pushcfunction_with_ctx(m_H, f.fn, nullptr, f.name);
        havel_pop(m_H, 1);
    }
    havel_pushcfunction_with_ctx(m_H, hf_screenshot_capture, nullptr,
                                 "screenshot.captureAsync");
    havel_pop(m_H, 1);
    havel_require(m_H, "screenshot");
    havel_pop(m_H, 1);
    havel::compiler::VMApi screenshotApi(*m_vm);
    havel::compiler::Value screenshotModule = havel::compiler::Value::makeNull();
    if (screenshotApi.findGlobalValue("screenshot", &screenshotModule) &&
        screenshotModule.isObjectId()) {
        screenshotApi.setField(
            screenshotModule, "captureAsync",
            havel::compiler::Value::makeHostFuncId(
                m_vm->getHostFunctionIndex("screenshot.captureAsync")));
    } else {
        const char* err = havel_errmsg(m_H);
        LOG_WARN("[Havel] Screenshot module unavailable; screenshot.captureAsync is not exposed%s%s",
                 err && *err ? ": " : "", err && *err ? err : "");
    }
    havel_pushcfunction_with_ctx(m_H, hf_keybind, nullptr, "keybind");
    havel_pop(m_H, 1);
    // Language-level hotkey syntax (^+F1 => {...}, #Return => {...})
    // lowers to calls to the global "hotkey.register". Register the same
    // handler under that dotted name; the keymap parse inside hf_keybind
    // normalizes the syntax sugar into the same mods+keysym form.
    havel_pushcfunction_with_ctx(m_H, hf_keybind, nullptr, "hotkey.register");
    havel_pop(m_H, 1);

    // ---- wm.* dotted module adapter (signed decision (a)) ----
    // modules/app/window.hv's class Window calls these on Wayland; the
    // flat window_* names above remain until the class migrates off
    // them, then get deleted (no parallel behavior - same Server paths).
    struct WmFn { int (*fn)(HavelState*, void*); const char* name; };
    const WmFn wmFns[] = {
        {hf_wm_list,             "wm.list"},
        {hf_wm_state,            "wm.state"},
        {hf_wm_focus,            "wm.focus"},
        {hf_wm_close,            "wm.close"},
        {hf_wm_minimize,         "wm.minimize"},
        {hf_wm_maximize,         "wm.maximize"},
        {hf_wm_restore,          "wm.restore"},
        {hf_wm_move,             "wm.move"},
        {hf_wm_resize,           "wm.resize"},
        {hf_wm_set_floating,     "wm.setFloating"},
        {hf_wm_set_opacity,      "wm.setOpacity"},
        {hf_wm_set_fullscreen,   "wm.setFullscreen"},
        {hf_wm_set_always_on_top,"wm.setAlwaysOnTop"},
        {hf_wm_move_to_workspace,"wm.moveToWorkspace"},
    };
    for (const WmFn& f : wmFns) {
        havel_pushcfunction_with_ctx(m_H, f.fn, nullptr, f.name);
        havel_pop(m_H, 1);
    }

    havel_pushcfunction_with_ctx(m_H, hf_system_has_module, nullptr,
                                 "system.hasModule");
    havel_pop(m_H, 1);
    havel::compiler::VMApi systemApi(*m_vm);
    havel::compiler::Value systemObject = havel::compiler::Value::makeNull();
    if (!systemApi.findGlobalValue("system", &systemObject) ||
        !systemObject.isObjectId()) {
        systemObject = systemApi.makeObject();
        systemApi.setGlobal("system", systemObject);
    }
    systemApi.setField(
        systemObject, "hasModule",
        havel::compiler::Value::makeHostFuncId(
            m_vm->getHostFunctionIndex("system.hasModule")));
}

void HavelHost::queueScreenshotCapture(CallbackHandle callback) {
    m_screenshotCallbacks.push_back(callback);
}

void HavelHost::completeScreenshotCapture(uint32_t* pixels, int width, int height,
                                          const char* error) {
    std::unique_ptr<uint32_t, decltype(&std::free)> incomingPixels(pixels, &std::free);
    if (m_screenshotCallbacks.empty()) {
        return;
    }

    const CallbackHandle callback = m_screenshotCallbacks.front();
    m_screenshotCallbacks.pop_front();
    auto it = m_callbacks.find(callback.id);
    if (it == m_callbacks.end() || !m_vm) {
        releaseCallback(callback.id);
        return;
    }

    havel::compiler::VMApi api(*m_vm);
    havel::compiler::Value result = havel::compiler::Value::makeNull();
    havel::compiler::Value errorValue = havel::compiler::Value::makeNull();
    std::unique_ptr<void, decltype(&havel::ffi::FFIMemory::free)> managedPixels(
        nullptr, &havel::ffi::FFIMemory::free);
    if (pixels && width > 0 && height > 0 && !error) {
        const size_t byteCount = static_cast<size_t>(width) *
                                 static_cast<size_t>(height) * 4;
        managedPixels.reset(havel::ffi::FFIMemory::alloc_bytes(byteCount));
        if (managedPixels) {
            std::memcpy(managedPixels.get(), pixels, byteCount);
            result = api.makeObject();
            api.setField(result, "width", havel::compiler::Value::makeInt(width));
            api.setField(result, "height", havel::compiler::Value::makeInt(height));
            api.setField(result, "pixels", havel::compiler::Value::makePtr(managedPixels.get()));
            api.setField(result, "format", api.makeString("rgba8"));
        } else {
            error = "unable to allocate screenshot pixel buffer";
        }
    }
    if (error) errorValue = api.makeString(error);

    const uint32_t goroutineId = m_vm->spawnCallback(
        callback.callbackId, havel::compiler::FiberPriority::HOTKEY,
        {result, errorValue});
    if (goroutineId == 0) {
        LOG_ERROR("[Havel] Could not schedule screenshot callback %s",
                  callback.alias.c_str());
    } else {
        managedPixels.release();
    }
    releaseCallback(callback.id);
}

HavelHost::CallbackHandle HavelHost::storeCallback(int idx,
                                                   const std::string& alias) {
    CallbackHandle handle;
    handle.id = ++m_nextCallbackId;
    handle.alias = alias + "#" + std::to_string(handle.id);
    handle.callbackId = havel_cpp_register_callback(m_H, idx);
    if (handle.callbackId == 0) return {};

    // Registration only. Firing does not need a parked goroutine: the
    // keybinding lambda calls vm->spawnCallback(callbackId, HOTKEY),
    // which resolves the callable's chunk at fire time
    // (pinCallableAsClosure) and cannot bind a stale thunk.
    //
    // createPersistentHotkeyCallback is what forced the earlier
    // deferral: buildDirectCallThunk reads current_chunk, and from a
    // host function inside havel_loadfile that chunk is only partially
    // built, so the thunk corrupted the VM's internal hash containers
    // (ASAN: allocation-size-too-big in RobinHoodHashMap, stack:
    // runFile -> VM::execute -> registerDefaultPrototypes). It is no
    // longer on the firing path.
    m_callbacks[handle.id] = handle;
    return handle;
}

void HavelHost::releaseCallback(uint64_t id) {
    m_screenshotCallbacks.erase(
        std::remove_if(m_screenshotCallbacks.begin(), m_screenshotCallbacks.end(),
                       [id](const CallbackHandle& handle) { return handle.id == id; }),
        m_screenshotCallbacks.end());
    auto it = m_callbacks.find(id);
    if (it == m_callbacks.end()) return;
    const auto handle = it->second;
    m_callbacks.erase(it);
    if (m_vm) {
        m_vm->releaseCallback(handle.callbackId);
        if (handle.goroutineId != 0 && m_vm->getScheduler()) {
            m_vm->getScheduler()->removeHotkeyByAlias(handle.alias);
        }
    }
}

void HavelHost::discardCallback(CallbackHandle handle) {
    releaseCallback(handle.id);
}

void HavelHost::commitCallbackReload(CallbackCheckpoint checkpoint) {
    while (!m_callbacks.empty() && m_callbacks.begin()->first <= checkpoint) {
        releaseCallback(m_callbacks.begin()->first);
    }
}

void HavelHost::rollbackCallbackReload(CallbackCheckpoint checkpoint) {
    while (!m_callbacks.empty() && m_callbacks.rbegin()->first > checkpoint) {
        releaseCallback(m_callbacks.rbegin()->first);
    }
}

HavelHost::ScriptExecScope::ScriptExecScope(HavelHost* h, const std::string& name)
    : host(h), savedName(h->m_executingScriptName), savedFlag(h->m_executingScript) {
    host->m_executingScript = true;
    host->m_executingScriptName = name;
}

HavelHost::ScriptExecScope::~ScriptExecScope() {
    host->m_executingScript = savedFlag;
    host->m_executingScriptName = savedName;
}

bool HavelHost::runFile(const std::string& path) {
    if (!m_initialized || !m_H) {
        m_lastError = "not initialized";
        return false;
    }
    // C-API semantics: havel_loadfile already compiles AND executes
    // the chunk, leaving its return value on the stack. No havel_call
    // here - the stack top is a value, not a function.
    int status;
    {
        ScriptExecScope guard(this, path);
        void* pin = havel_pin_main_chunk(m_H);
        status = havel_loadfile(m_H, path.c_str());
        havel_restore_chunk(m_H, pin);
    }
    cleanupScriptGoroutines(status != HAVEL_OK);
    if (status != HAVEL_OK) {
        m_lastError = havel_errmsg(m_H) ? havel_errmsg(m_H) : "load failed";
        LOG_ERROR("[Havel] Failed to load %s: %s", path.c_str(), m_lastError.c_str());
        havel_settop(m_H, 0);
        return false;
    }
    havel_pop(m_H, 1);
    LOG_INFO("[Havel] Executed %s", path.c_str());
    return true;
}

bool HavelHost::runString(const std::string& source, const std::string& name) {
    if (!m_initialized || !m_H) {
        m_lastError = "not initialized";
        return false;
    }
    // C-API semantics: havel_loadstring already compiles AND executes
    // the chunk, leaving its return value on the stack. No havel_call
    // here - the stack top is a value, not a function.
    //
    // Pin the config chunk around every snippet: loadstring REPLACES the
    // VM's main chunk, and keybind()'s stored closures are chunk-relative
    // FUNCTION_OBJ_ID indexes - without the pin they re-resolve into the
    // snippet's own function table (a havel_run snippet calling
    // io.injectKey re-resolved into itself and spun: 139 triggers, zero
    // closure logs - observed live). Restoring also resets current_chunk,
    // so triggers that fire after the snippet resolve in the pinned chunk.
    void* pin = havel_pin_main_chunk(m_H);
    int status;
    {
        ScriptExecScope scope(this, name);
        status = havel_loadstring(m_H, source.c_str(), name.c_str());
    }
    // Exactly one restore per pin. havel_restore_chunk interns the saved
    // chunk back through setMainChunkShared; restoring the same handle
    // twice reads a freed chunk (ASAN heap-use-after-free through
    // VM::setMainChunkShared, observed on every failing havel_run).
    cleanupScriptGoroutines(status != HAVEL_OK);
    if (status != HAVEL_OK) {
        m_lastError = havel_errmsg(m_H) ? havel_errmsg(m_H) : "load failed";
        LOG_ERROR("[Havel] Failed to compile %s: %s", name.c_str(), m_lastError.c_str());
        havel_settop(m_H, 0);
        havel_restore_chunk(m_H, pin);
        return false;
    }
    havel_restore_chunk(m_H, pin);
    havel_pop(m_H, 1);
    return true;
}

// Serialize a value on the stack for the REPL. Scalars print raw, arrays
// recurse through havel_arraylen/getindex, aggregates we cannot enumerate
// degrade to a placeholder instead of crashing.
static void havelSerializeValue(HavelState* H, int idx, std::string* out, int depth);

void HavelHost::serializeValue(int idx, std::string* out) {
    havelSerializeValue(m_H, idx, out, 0);
}

static void havelSerializeValue(HavelState* H, int idx, std::string* out, int depth) {
    if (depth > 6) {
        *out += "...";
        return;
    }
    int t = havel_type(H, idx);
    switch (t) {
        case HAVEL_TNIL:
            *out += "nil";
            break;
        case HAVEL_TBOOLEAN:
            *out += havel_toboolean(H, idx) ? "true" : "false";
            break;
        case HAVEL_TINT:
        case HAVEL_TFLOAT:
        case HAVEL_TNUMBER: {
            double n = havel_tonumber(H, idx);
            char buf[32];
            if (n == (long long)n && n > -1e15 && n < 1e15)
                snprintf(buf, sizeof(buf), "%lld", (long long)n);
            else
                snprintf(buf, sizeof(buf), "%g", n);
            *out += buf;
            break;
        }
        case HAVEL_TSTRING:
            *out += havel_tostring(H, idx) ? havel_tostring(H, idx) : "";
            break;
        case HAVEL_TARRAY: {
            *out += "[";
            size_t len = havel_arraylen(H, idx);
            for (size_t i = 0; i < len && i < 32; i++) {
                if (i) *out += ", ";
                havel_getindex(H, idx, (int)i);  // C API is 0-based
                havelSerializeValue(H, -1, out, depth + 1);
                havel_pop(H, 1);
            }
            if (len > 32) *out += ", ...";
            *out += "]";
            break;
        }
        case HAVEL_TFUNCTION:
            *out += "<fn>";
            break;
        default: {
            // Objects/tuples/sets: no key-enumeration primitive exposed,
            // show the kind and size instead of guessing the layout.
            size_t len = havel_rawlen(H, idx);
            *out += "{";
            *out += (t == HAVEL_TOBJECT ? "object" : "value");
            char buf[32];
            snprintf(buf, sizeof(buf), ": %zu fields}", len);
            *out += buf;
            break;
        }
    }
}

bool HavelHost::evalString(const std::string& source, std::string* result,
                           const std::string& name) {
    if (!m_initialized || !m_H) {
        m_lastError = "not initialized";
        return false;
    }
    if (result) result->clear();
    void* pin = havel_pin_main_chunk(m_H);
    int status;
    {
        ScriptExecScope scope(this, name);
        status = havel_loadstring(m_H, source.c_str(), name.c_str());
    }
    cleanupScriptGoroutines(status != HAVEL_OK);
    if (status != HAVEL_OK) {
        m_lastError = havel_errmsg(m_H) ? havel_errmsg(m_H) : "load failed";
        havel_settop(m_H, 0);
        havel_restore_chunk(m_H, pin);
        return false;
    }
    if (result) serializeValue(-1, result);
    havel_pop(m_H, 1);
    havel_restore_chunk(m_H, pin);
    return true;
}
