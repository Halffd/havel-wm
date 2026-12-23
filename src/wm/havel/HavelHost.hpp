#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

// The compositor class lives in namespace havel (wm/Server.hpp); this
// header only needs the forward declaration. HavelState comes from the
// havel-lang C API (havel.h).
namespace havel { class Server; }
namespace havel::compiler {
class VM;
class EventQueue;
class ExecutionEngine;
}
struct HavelCompositorCtx;
struct HavelState;
using havel::Server;

/**
 * HavelHost - embeds the Havel language into the compositor.
 *
 * Owns a HavelState (the Lua-style C API from the havel-lang monorepo),
 * registers compositor operations as host functions, and runs .hv
 * scripts: the startup config (config.hv) and on-demand snippets via
 * the `havel_run` IPC command.
 *
 * Execution model: scripts run synchronously on the frame thread.
 * A script that loops forever hangs the compositor — config-style
 * quick operations only (same contract as i3's config parser).
 *
 * Host functions (available as globals in scripts):
 *   spawn(cmd)              run a command (fork+exec, no shell)
 *   workspace(n)            switch to workspace n (0-based)
 *   workspace_next()        next workspace
 *   workspace_prev()        previous workspace
 *   focus(id)               focus window by id
 *   close_window(id)        close window
 *   minimize(id) / maximize(id) / restore(id)
 *   move(id, x, y) / resize(id, w, h)
 *   set_floating(id, bool)
 *   set_gamma(g) / set_temperature(kelvin) / set_brightness(b)
 *   notify(summary, body)   desktop notification
 *   get_windows()           array of {id, app_id, title, workspace}
 *   get_monitors()          array of {name, x, y, width, height,
 *                           enabled, primary} - one entry per connected
 *                           output, in layout order
 *   get_workspace()         current workspace index
 *   log(msg)                compositor log (INFO)
 *   cursor_mode("auto"|"software")
 *                           hardware cursor plane when available, or force
 *                           the software cursor
 *   set_compositing(enabled) force scene rendering, or allow direct scan-out
 *   toggle_compositing()     toggle forced scene rendering
 *   lock_screen()            lock the screen (PAM overlay)
 *   set_wallpaper(path)      PNG wallpaper behind all windows ("" clears)
 *   plugin_config(plugin, key, value)
 *                           set a plugin setting at runtime and apply it
 *                           live, e.g. plugin_config("alt_tab", "columns", 2)
 *   keybind(spec, fn)       register a keybinding; fn is a Havel
 *                           closure invoked when the binding fires.
 *                           spec: "Meta+Return", "Alt+Tab", ...
 *
 * Script syntax (validated against the interpreter):
 *   keybind("Meta+Return", fn() {
 *     spawn("alacritty")
 *   })
 */
class HavelHost {
public:
    HavelHost();
    ~HavelHost();

    // Initialize with the compositor. Registers all host functions.
    bool init(Server* server);

    // Run a .hv file (startup config or on-demand). Returns false on
    // error (message retrievable via lastError()).
    bool runFile(const std::string& path);

    // Run a script source string. Returns false on error.
    bool runString(const std::string& source, const std::string& name = "snippet");

    // Evaluate a source snippet and serialize the produced value (REPL
    // path: unlike runString, the result comes back as text).
    bool evalString(const std::string& source, std::string* result,
                    const std::string& name = "repl");

    // Serialize a stack value into text (used by evalString; exposed for
    // host functions that need to report values)
    void serializeValue(int idx, std::string* out);

    bool isInitialized() const { return m_initialized; }
    const std::string& lastError() const { return m_lastError; }

    // Raw state access (used by the keybind host function to invoke closures).
    HavelState* state() { return m_H; }

    havel::compiler::VM* vm() { return m_vm; }
    void executeFrame();

    struct CallbackHandle {
        uint64_t id = 0;
        uint64_t callbackId = 0;
        uint32_t goroutineId = 0;
        std::string alias;
    };
    using CallbackCheckpoint = uint64_t;

    CallbackHandle storeCallback(int idx, const std::string& alias);
    void discardCallback(CallbackHandle handle);
    CallbackCheckpoint callbackCheckpoint() const { return m_nextCallbackId; }
    void commitCallbackReload(CallbackCheckpoint checkpoint);
    void rollbackCallbackReload(CallbackCheckpoint checkpoint);
    bool screenshotCapturePending() const { return !m_screenshotCallbacks.empty(); }
    void queueScreenshotCapture(CallbackHandle callback);
    void completeScreenshotCapture(uint32_t* pixels, int width, int height,
                                   const char* error);

private:
    Server* m_server = nullptr;
    HavelState* m_H = nullptr;
    havel::compiler::VM* m_vm = nullptr;
    std::unique_ptr<HavelCompositorCtx> m_context;
    std::unique_ptr<havel::compiler::EventQueue> m_eventQueue;
    std::unique_ptr<havel::compiler::ExecutionEngine> m_executionEngine;
    bool m_initialized = false;
    std::string m_lastError;
    uint64_t m_nextCallbackId = 0;
    std::map<uint64_t, CallbackHandle> m_callbacks;
    std::deque<CallbackHandle> m_screenshotCallbacks;

    // A script is executing: keybind() and friends run host functions
    // inside VM::execute, which is where nothing chunk-relative may be
    // resolved. Tracked for diagnostics only - firing resolves the
    // callable through vm->spawnCallback at fire time.
    bool m_executingScript = false;
    std::string m_executingScriptName;

    // RAII scope: marks a script as executing (including error and
    // early-return paths).
    struct ScriptExecScope {
        HavelHost* host;
        std::string savedName;
        bool savedFlag;
        explicit ScriptExecScope(HavelHost* h, const std::string& name);
        ~ScriptExecScope();
    };

    void releaseCallback(uint64_t id);
    void registerHostFunctions();
};
