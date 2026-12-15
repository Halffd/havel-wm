# havel-wm — Phase Zero architecture recovery map

Status: **APPROVED 2026-12-14**. The owner selected Phase One native stability
only. Runtime/API/plugin architectural migrations remain outside that boundary.

Evidence baseline: havel-wm `f3410c6`, Havel `1e6be3a964`, plus the current
uncommitted module-search/native-plugin loading changes in `CMakeLists.txt`,
`Server.cpp`, and `HavelHost.cpp`. Those uncommitted changes are inventoried but
**not verified**. Source and test implementations were inspected; historical
runtime results are labeled as such and are not current passes.

## 1. Established decisions and evidence states

### Binding owner decisions

1. **One Window API.** `modules/app/window.hv` keeps its public API and X11
   backend. Inside havel-wm it uses `wm.*` primitives behind backend detection;
   flat window functions are removed only as methods migrate. No shadow module.
2. **IPC keeps the socket and shrinks.** `havel_eval` plus a small external
   debug/integration surface remains. Duplicate command implementations are
   removed; IPC and scripts use the same native operations.
3. **Plugin granularity.** Scene graph, output damage, input-device lifecycle,
   and protocols stay native. `AltTab`, `Overview`, `Notifications`,
   `CustomLayouts`, `WindowSnap`, `HotCorners`, `Scale`, `Draw`, `FPS`, and
   `WorkspaceInfoBar` are Havel-migratable. `ServerDecoration` is native;
   `Wallpaper`, `Gamma`, and `Zoom` stay native until their adapter paths exist.
4. **Window remains dual-backend.** Standalone X11 FFI use must not regress.
5. **Committed size is staged.** Native commits first update the model; the
   duplicate model rectangle is removed only after adapter verification.
6. **The runtime is reused, not replaced.** `df3ea6b` connects the embedded VM
   to Havel's `Scheduler`, `EventQueue`, and `ExecutionEngine`; persistent
   hotkey goroutines replace synthetic C-API callback globals. Main-entry
   callables carry their owning chunk (`1e6be3a964`).

### States used below

- **Established:** implementation or an explicit owner decision exists.
- **Discovery required:** source/tests must be inspected or runtime behavior
  measured before choosing an implementation.
- **Unresolved:** a genuine owner-level contract decision remains.
- Historical/user-reported defects are not described as reproduced today.

## 2. Existing Havel capabilities

| Area | Actual public API and implementation | Dependencies and adapter seam | Tests and havel-wm integration | Classification |
|---|---|---|---|---|
| VM and embedding | `HavelEngine` owns full VM/modules/scheduler setup (`../src/havel-lang/runtime/HavelEngine.hpp`); `HavelState` owns a `shared_ptr<VM>` and C-API state (`capi/havel_state.cpp:19-79`). VM exposes host functions, callbacks, roots, module namespaces. | `HostContext` injects non-owned VM, IO, WindowManager, HotkeyManager, GUI, event runtime/sources and capabilities (`runtime/HostContext.hpp:48-151`). `HostModule` is the custom-module contract (`:154-176`). | `test-havel-embed` is the established arbitrary-host gate. havel-wm uses `havel_newstate` plus `havel_cpp_vm`, not full `HavelEngine`; module installation is manually reproduced in uncommitted code. | **Reusable** runtime; **Duplicate** initialization/registration boundary. |
| Scheduler and execution | Cooperative HOTKEY/NORMAL/BACKGROUND goroutines, Drop/Replace/Queue/Coalesce, fibers, channels, timers, waits and deferred VM work (`runtime/concurrency/Scheduler.hpp`). `ExecutionEngine::executeFrame` drains events and steps work (`runtime/execution/ExecutionEngine.hpp:28-91`). | Single VM thread; cross-thread producers defer and notify. Scheduler goroutine stacks/locals are GC roots. | havel-wm constructs the real scheduler/engine and pumps once per compositor frame (`HavelHost.cpp:1543-1591`). Scheduler/reload harness passed at `df3ea6b`; frame pacing under script load is unmeasured. | **Correct** reuse; performance **Discovery required**. |
| Modules and native plugins | `ModuleLoader` search paths/cache/plugin paths; `HostContext`/`HostModule`; native `havel_mod_*.so` plugins; dotted host-function registration. | Engine normally installs stdlib/eager plugins. Current uncommitted WM code manually adds `modules/{lang,std,app}` and preloads eager plugins (`HavelHost.cpp:1526-1567`). | No current test of the exact uncommitted WM module-loading path. CMake separately reproduces the module ABI-ID header list/hash; this must not become a second provenance convention. | **Reusable** loader; WM setup **Reusable/Broken-unverified**. |
| Window and Desktop | `class Window` wraps an integer ID and exposes properties, queries, activation, stacking, visibility, geometry, state, monitor and EWMH operations; `Desktop` and module-level active/list/find helpers (`../modules/app/window.hv`). | X11/EWMH backend plus `_wmBackend = compositor.detect() == "havel-wm"` (`:60-67`). Fourteen `wm.*` primitives back the migrated methods. | `list()` returns snapshots, not live `Window` objects; ID is the only durable identity. `Desktop` is entirely X11, and `HavelWindowInterface` is a second Wayland path in the same module. Many methods still use X11 in WM mode: `pid/exe/cmdline/type`, `pos/size`, `raise/lower/kill/hide/show` and others. No script-level Window test or direct per-`wm.*` test was found in the searched trees. | **Reusable** public model; adapter partial; native backend **Native-required**; Desktop/interface and flat APIs **Duplicate**. |
| IO and pointer | `modules/io.hv` re-exports `modules/app/io.hv`: key send/down/up, remap, block/grab, modifiers, executor mode, mouse move/click/press/release/scroll/position/sensitivity/state, locks, devices, record/play. | Pure-Havel wrappers consume `io._*`, `keyboard.*`, `mouse.*`, `devices.*` host functions (`modules/app/io.hv:1-49`). `InputBridge` registers `hotkey.*` and OS wake adapters (`../src/host/module/bridges/InputBridge.cpp:8-43,76-230`). | havel-wm currently exposes only `io.injectKey`, warp/click/scroll/position globals. It does not adapt the existing IO service surface. Hardware I/O remains excluded from automated smoke. | **Reusable** API; missing Wayland **Native-required** adapter; WM globals **Duplicate**. |
| Hotkeys | Arrow syntax lowers through `hotkey.register` or `hotkey.register_conditional`; runtime supports conditional registration, enable/disable/remove/trigger/list and persistent goroutines (`ByteCompiler.cpp:10131-10316`, `InputBridge.cpp:8-43`). | Existing `HotkeyManager` emits `HOTKEY_TRIGGER`; callbacks wake persistent scheduler goroutines and pin callback/context roots. Conditions/modes are re-evaluated by the compiled wrapper/runtime gate. | havel-wm registers only `keybind` and `hotkey.register`, both to `hf_keybind`, translating syntax to `PluginConfig` key specs (`HavelHost.cpp:1698-1719`). It does **not** register `hotkey.register_conditional`, so existing `when`/conditional lowering has no compatible host endpoint. Scheduler lifetime is fixed; the frontend and conditional path remain divergent. | **Duplicate/Reusable/Broken**; native key dispatch **Native-required**. |
| Events, `when`, `on`, modes | AST/compiler implements hotkey bindings and `when` bodies; `HostContext` owns `EventRuntime`, `WindowEventSource`, `FileWatcher`; `event.subscribe/publish` is the generic bus. Dynamic registration replaces stale callbacks on condition flips. | Native sources publish into `EventRuntime`/`EventQueue`; scheduler watchers/timers/channels handle suspension and wake. | Compositor map/unmap/focus/workspace/output sources are not connected to this bus. C++ plugin callbacks and IPC subscribe remain separate paths. Per-feature test files and self-hosted `WhenBlock`/mode lowering remain **Discovery required**; native conditional-gate regression evidence exists in the implementation. | **Reusable** runtime; missing native event adapter; WM paths **Duplicate**. |
| Config | `config.load/get/set/save/keys/getAll`, diff/saveReport/status/validate/dedupe/backups/restore, text/file conversion and `toState/fromState` (`../src/modules/config/ConfigModule.cpp:296-600`). Typed live store is INI-backed `havel.cfg`. | C++ `Configs` wraps the C config ABI. Config blocks use `ConfigProcessor`; evaluator wiring was not fully audited. `__autosave_root` is disabled because string autosave corruption is recorded in code. | WM instead has `settings.json`, `plugins.json`, `scene_layout.json`, and shell `QSettings`. No WM Config integration test exists. | **Correct/Reusable** module; WM stores **Duplicate**; autosave **Broken**. |
| State | `state.save/load/has/remove/keys/clear`; `state.use(name, format)` adds merge/format/path (`stdlib/StateModule.cpp:251-383`). | Per-store documents, explicit format > extension > TOML default; XDG/state env paths; atomic tmp+rename saves. | Appropriate for transient workspace/window/plugin snapshots, distinct from user preferences. Dedicated State test coverage remains **Discovery required**. | **Correct/Reusable**. |
| UI | C++ `ui.*` element/window/layout/event/style/canvas API (`../src/modules/ui/UIModule.cpp`) and pure-Havel `modules/ui/` classes over the `havel_ui_shim_*` ABI. | `UIBackend` has Native/Qt/GTK/ImGui implementations. `NativeBackend` uses a real `WaylandClient` (xdg-toplevel surfaces, input, shared-memory presentation), not a compositor scene/layer-shell adapter (`../src/host/ui/WaylandClient.hpp`, `NativeBackend.cpp:154-190`). | No compositor `UIBackend`/toolkit lifecycle is initialized by `HavelHost`. Qt shell interaction is largely untested; Havel UI Wayland maturity inside WM is unverified. Canonical UI path for compositor components is **Discovery required** before adapter design. | **Reusable** UI; missing **Native-required** compositor adapter; Qt shell duplication **Havel-required**. |

## 3. Compositor divergence matrix

| Subsystem | Current implementation and evidence | Tests / actual usability state | Classification and action |
|---|---|---|---|
| wlroots backend, outputs, hotplug, primary | `wlr_bridge.c:2563-2659`, output enumeration `:4349-4504`; output layout and scene-output-layout are native. | Headless boot/output probes exist. Real DRM hotplug, primary re-election, scale/position and multi-output behavior are unverified. | **Native-required**. Keep; Phase One hardware matrix. |
| Rendering and frame scheduling | `output_frame` builds/commits `wlr_scene_output` state and damage (`wlr_bridge.c:2164-2517`). | Headless frame checks exist. Real frame pacing and direct scanout transitions are **Discovery required**; absence/presence was not established by a symbol scan alone. | **Native-required**. Keep and measure. |
| Cursors | wlroots cursor, set-cursor requests, warp and software forcing (`wlr_bridge.c:3467`, `:5142`). | Basic paths exist; hardware/software transitions, constraints and cursor-shape edge cases need real input tests. | **Native-required**. |
| Scene and layout metadata | Custom `SceneGraph`/`SceneView` stores workspace/layout metadata; wlroots owns actual rendering. `scene_view_create` only allocates metadata (`wlr_bridge.c:4579-4638`). | `test-scene-graph` passed 11/11 at `df3ea6b`; that does not test rendered output. Geometry ownership is split with `View`/wlroots. | **Reusable/Native-required**, with **Duplicate** state to consolidate under decision 5. |
| XDG window lifecycle/focus | C map/unmap/destroy handlers call `Server`/`CoreWindowManager`; focus and MRU paths are native. | Runtime map/render/unmap probes exist. Transients, dialogs, crash sequences and real focus grabs lack acceptance evidence. | **Native-required** backend; Havel Window adapter **Reusable**. |
| Geometry and window states | Native move/resize/min/max/fullscreen/floating/tiling operations; 14 `wm.*` methods call the same Server paths. | Move/resize/fullscreen native pushes were fixed historically. Committed-size/model synchronization remains incomplete; per-state real-client tests are incomplete. | **Reusable/Native-required**, currently **Broken** at the model boundary. |
| XWayland | Kind-tagged native lifecycle and associate/destroy handling; DnD WIP is excluded from the build. | Headless lifecycle probes exist; three open defects below. Real client compatibility is not daily-driver proven. | **Native-required/Broken**. Fix before ecosystem expansion. |
| Workspaces and rules | `Server`, `Workspace`, `Layout`, `WindowRuleManager`; native reparent and workspace animation. | `test-window-rules` and native/Havel runtime probes exist. Multi-monitor restoration/persistence needs acceptance tests. | Native state **Reusable**; policy/rules **Havel-required** where practical. |
| Keyboard and pointer | Native seat, keyboard/modifiers, virtual keyboard, hit-testing, buttons/axis and plugin grabs. Injection primitives are C. | Unit keybinding tests and runtime injection checks exist. Repeat, grabs, constraints and X client delivery remain gaps. | **Native-required** devices; existing Havel IO/hotkey adapters **Reusable**; duplicate parser **Duplicate**. |
| Decorations and animation | Scene-native decoration/overlay rendering; native animator and workspace transitions. | Decoration/restyle probes exist. Ghost decoration cleanup is open; full lifecycle animation coverage is missing. | Native rendering **Native-required**; configurable policy **Havel-required** later. |
| Capture and portals | Screencopy, ext-image-capture, PipeWire portal and thumbnail pixel capture. | Grim/portal non-black-content probes exist. | **Native-required** protocol/capture; expose through existing abstractions, not IPC internals. |
| Lock, idle and session | Native input gates, idle managers, async PAM and in-process `ScreenLock`; a separate Qt lock app also exists. | PAM UAF was fixed and ASAN-tested historically. Session-lock protocol and real session behavior need verification. | Protocol/auth **Native-required**; UI **Havel-required**; duplicate shell path **Reusable**. |
| Havel host | Direct VM scheduler/engine plus raw C-API function registration; manual module setup is uncommitted. | Scheduler harness passed at `df3ea6b`; exact current module-loading tree is unbuilt/untested. Main script evaluation remains synchronous on the frame thread. | Scheduler **Correct**; registration/module setup **Reusable/Duplicate**. |
| Plugins | Fifteen compiled-in C++ plugins share `Plugin`/`CompositorAPI` and `plugins.json`. | Coverage is uneven; several overlay probes exist, but lifecycle/unload and per-plugin interaction tests are not comprehensive. | See §5. Do not migrate before runtime/API/UI dependencies. |
| Qt shell and desktop UI | Panel, settings, lock, screenshot, file manager, terminal, editor and stdio REPL. Panel uses IPC; other apps have separate state. | `test-panel-ipc` drives a live compositor; most interactive shell behavior is not automated. | Duplicated desktop behavior **Havel-required**; genuinely standalone tools need explicit retention decisions later. |
| IPC | JSON-RPC socket with self commands, window/workspace/input/file/plugin/config/capture/session/Havel groups. | Broad IPC probes exist. Some commands share native implementations, but three public surfaces remain. | **Reusable/Duplicate**. Apply binding decision 2; do not invent another transport. |
| Tests | C++ unit binaries plus a large headless Wayland/Python harness and probes. | `ctest -N` reports zero registered tests. `tests/run_tests.sh` checks build/binary/cache/libcurl, not compositor behavior. Historical harness totals are not current evidence. | **Reusable** fixtures; test registration and real-workflow coverage **Broken**. |

## 4. Complete registered Havel host surface

Registrations are at `src/wm/havel/HavelHost.cpp:1602-1789`. “Legacy” means
preserve during migration, not bless as the stable API.

| Group | Registered names | Classification / destination |
|---|---|---|
| Sanctioned Window adapter | `wm.list`, `wm.state`, `wm.focus`, `wm.close`, `wm.minimize`, `wm.maximize`, `wm.restore`, `wm.move`, `wm.resize`, `wm.setFloating`, `wm.setOpacity`, `wm.setFullscreen`, `wm.setAlwaysOnTop`, `wm.moveToWorkspace` | **Correct/Reusable** adapter direction; native backend **Native-required**. Partial API and test coverage. |
| Legacy window/workspace operations | `workspace`, `workspace_next`, `workspace_prev`, `focus`, `close_window`, `minimize`, `maximize`, `restore`, `move`, `resize`, `set_floating`, `set_window_opacity`, `set_window_fullscreen`, `set_window_always_on_top`, `move_to_workspace`, `window_at`, `window_geometry`, `begin_drag`, `move_window_relative`, `get_workspaces`, `set_workspace_name`, `set_workspace_tag`, `set_workspace_hidden`, `switch_to_workspace_named`, `switch_to_last_empty_workspace`, `workspace_count`, `get_workspace`, `get_windows` | **Duplicate** public surface over **Reusable** native operations. Migrate to Window/Desktop/module adapters before deletion. |
| Process and notifications | `spawn`, `open_path`, `notify`, `close_notification`, `log` | Native process/D-Bus primitives **Native-required**; flat duplicates of existing process/UI facilities **Duplicate/Reusable**. |
| Output/display/compositing | `set_gamma`, `set_temperature`, `set_brightness`, `set_output_gamma`, `set_output_temperature`, `set_output_brightness`, `cursor_mode`, `set_compositing`, `toggle_compositing`, `get_compositing`, `get_display_settings`, `get_monitors`, `monitor_rule`, `zoom`, `set_wallpaper` | Native primitives **Native-required**; public flat API **Duplicate**. Adapt existing Display/Mouse/UI modules. |
| Input | `warp_cursor`, `click_pointer`, `scroll_pointer`, `pointer_position`, `io.injectKey` | Native injection **Native-required**; parallel IO/Mouse surface **Duplicate**. |
| Configuration/layout/rules | `plugin_config`, `settings`, `reload_config`, `gaps`, `border_size`, `animations`, `floating_rule`, `window_rule`, `window_rule_remove`, `window_rules`, `default_layout` | Native enforcement **Reusable/Native-required**; configuration and policy ownership **Havel-required**; JSON/flat DSL **Duplicate**. |
| Lock/session | `lock_screen`, `unlock_screen`, `is_screen_locked`, `set_idle_lock` | Native protocol/auth **Native-required**; duplicate UI entry points **Reusable/Havel-required**. |
| Introspection/miscellaneous | `get_stats`, `get_version`, `get_keybindings` | **Reusable** native state; adapt to one diagnostics/debug API. |
| Hotkeys | `keybind`, `hotkey.register` | **Duplicate/Broken** frontend/parser. `hotkey.register_conditional` is required by existing lowering but absent. Preserve compatibility temporarily; native key delivery must enter the existing hotkey/scheduler path. |

No additional `window_*` registration exists as a separate fourth surface; the
legacy names above are the flat Window surface referred to by decision 1.

## 5. Plugin and UI ownership

All 15 plugins are registered in `Server.cpp:92-106`. Current C++
implementations are preserved until their dependencies and tests exist.

| Plugin | Target ownership under the binding granularity rule |
|---|---|
| Scale, AltTab, Overview | Havel interaction/policy/UI; native thumbnails, scene and damage primitives. |
| Notifications | Havel policy/UI; native D-Bus protocol. |
| CustomLayouts | Havel layout policy; native geometry/surface operations. |
| WindowSnap, HotCorners | Havel behavior; native input and geometry events. |
| Draw, FPS, WorkspaceInfoBar | Havel behavior/UI; native drawing, frame statistics and workspace state. |
| AppLauncher | Same established rule: Havel launcher policy/UI; native application/icon and rendering adapters. No new plugin exception is needed. |
| ServerDecoration | **Native-required** rendering/protocol; only policy/theme may move. |
| Wallpaper, Gamma, Zoom | Native until damage/output/cursor adapter paths are proven. |

UI reuse target is Havel's existing component model. `WaylandClient` proves a
non-Qt xdg-toplevel backend exists, but it does not by itself provide in-scene
desktop components, layer-shell panels, or compositor lifecycle integration.
Selecting between the C++ `UIBackend` and pure-Havel shim as the compositor
adapter boundary requires a short implementation/test comparison first; no
third UI framework is permitted.

## 6. Duplicates, missing adapters, and incorrect boundaries

### Duplicate functionality

1. Flat host functions, `wm.*`, and IPC expose overlapping capabilities.
2. `keybind`/`hotkey.register` reuse the C++ key-spec parser instead of the
   existing `InputBridge`/`HotkeyManager` architecture.
3. Native C++ `View`/`Window`, custom scene metadata, and Havel `Window` have
   incomplete identity/geometry synchronization. Within `window.hv`,
   `HavelWindowInterface` is another Wayland API beside `Window`; `Desktop`
   remains X11-only.
4. `settings.json`, `plugins.json`, `scene_layout.json`, and `QSettings`
   compete with Config/State and have no shared schema.
5. C++ plugin callbacks, IPC subscriptions, and Havel `EventRuntime` are three
   event paths.
6. Qt desktop apps duplicate compositor launch/panel/lock/settings behavior.
7. `ping`, `subscribe`, and `unsubscribe` have duplicate IPC registrations;
   first-match dispatch masks later registrations.

### Missing native adapters

1. Complete Wayland backend for the existing `Window`/`Desktop` API, including
   snapshot/live-object semantics, identity invalidation, properties, stacking,
   committed geometry and events. Consolidate `HavelWindowInterface` into this
   one API rather than preserving a second Wayland path.
2. Existing IO/Mouse API over compositor seat/pointer/keyboard primitives.
3. Existing HotkeyManager/InputBridge registration over native key dispatch,
   replacing key-spec translation without replacing scheduler callbacks.
4. Native map/unmap/focus/move/resize/workspace/output/session sources into
   `EventRuntime`/`EventQueue`.
5. Display/output adapter for geometry, gamma, brightness and compositing.
6. Config/State binding with explicit startup/reload/rollback semantics.
7. Havel UI adapter for compositor-owned desktop components and lifecycle.
8. Supported module-initialization boundary that reuses Havel's installer or
   generated module manifest instead of duplicating setup and ABI-ID inputs.

### Incorrect implementation boundaries

- The C API is no longer the scheduler boundary, but it remains the module and
  host-registration boundary; direct VM integration is partial.
- IPC remains an internal scripting control surface instead of only an
  external/debug surface.
- Native operations and policy are frequently in the same plugin/host handler.
- Main-chunk evaluation can still block the frame thread; asynchronous Havel
  work is the required path for long-running behavior.

## 7. Critical defects and verification gaps

Priority follows user impact, not test count.

1. **XWayland stale resize: FIXED 2026-12-14.** Missing frame-done completion
   blocked attachment of the resized buffer. Successful scene commits now send
   frame-done; the focused regression renders 500x400 correctly.
2. **Wayland-injected X keys: FIXED 2026-12-14.** Programmatic activation and
   virtual-keyboard capability advertisement now deliver press and release.
3. **Ghost decoration: NOT REPRODUCED in the 2026-12-14 focused probe.** Client
   and decoration pixels are both removed after close. See
   `docs/XWAYLAND_CHECKLIST.md` for evidence and remaining real-DRM gaps.
4. **Model/native committed-size sync: STAGE ONE VERIFIED 2026-12-15.** XDG
   and XWayland commits now update `View::geom()` without resizing the client.
   Maximize/restore no longer requests 0x0. The model rect is retained; stage
   two deletion is not approved or verified.
5. **Startup black-screen history.** User-reported; headless runs do not prove
   real DRM startup, output hotplug, cursor, multi-monitor or scanout health.
6. **Real application acceptance is missing.** Browser/file manager/media/
   settings/dialog/fullscreen/X11 workloads have no current end-to-end result.
7. **Current uncommitted module loading is unverified.** It must be built and
   exercised before any `use window`/Config/UI capability is claimed available.
8. **Test registration/coverage is misleading.** CTest has zero tests; the
   simple runner is not a compositor suite; per-`wm.*`, State, UI lifecycle,
   plugin unload and real shell interaction coverage is absent or unlocated.
9. **Config autosave is disabled for a recorded string corruption bug.** Do not
   enable it during migration without a regression test.
10. **Scheduler performance/isolation is unmeasured.** Cooperative reuse is
    correct; frame deadlines, failure isolation and long-session queue behavior
    still need measurement.

## 8. Migration dependencies

```mermaid
flowchart TD
    A[Owner approves this map] --> B[Phase One: native stability and real-client acceptance]
    A --> C[Finish runtime boundary proof and module initialization]
    B --> D[Daily-driver native acceptance baseline]
    C --> E[Window, IO, Display and Event adapters]
    E --> F[Approved capability matrix and public API contract]
    F --> G[Config and State lifecycle]
    F --> H[Havel UI compositor adapter]
    G --> I[Plugin migration]
    H --> I
    E --> J[Native events into when, on, modes and dynamic hotkeys]
    I --> K[Desktop components and window/layout policy]
    J --> K
    D --> L[Unified regression and end-to-end acceptance]
    K --> L
    L --> M[Executable docs, examples and release consolidation]
```

Rules:

- Native Phase One bug fixing may proceed independently after map approval;
  shared runtime/API files still require coordination.
- Do not expand `wm.*` merely to add features. Complete object semantics and
  tests for existing primitives first.
- Do not migrate plugins before the runtime, public API, Config/State and
  required UI adapters are established.
- No public legacy API is deleted until its consumers and compatibility path
  are verified.

## 9. Decisions and remaining discovery

### Owner decision required now

- **Approve or reject this refreshed recovery map and the Phase-One-first
  execution order.** The five existing signed-off decisions remain unchanged.

### Discovery required before later owner contracts

1. Compare Havel's C++ `UIBackend` and pure-Havel shim for compositor component
   lifetime, input, rendering and testability; then approve one adapter seam.
2. Define the exact IPC commands retained beside `havel_eval` during the public
   API phase; the socket/transport is already decided.
3. Define transactional Config reload semantics after inspecting ConfigProcessor
   and current native apply/rollback behavior: parse, evaluation, application,
   retained changes and recovery must be distinguishable.
4. Locate/extend Havel's scheduler, language-event, State and UI tests rather
   than assuming coverage from filenames or broad harness results.
5. Establish real DRM/multi-output/input/direct-scanout behavior and the exact
   current XWayland defects before closing Phase One.

No agent may turn these investigations into a new public architecture without
owner approval.

## 10. Phase Zero exit checklist

- [x] Havel runtime, scheduler, modules, Window, IO, events, Config, State and UI
      inspected in implementation, with residual test gaps named.
- [x] Compositor native, plugin, shell, IPC and Havel integration inventoried.
- [x] Every compositor subsystem and every registered host function classified.
- [x] Duplicate functionality and missing native adapters identified.
- [x] Incorrect implementation boundaries and public API inconsistencies listed.
- [x] Critical defects separated from unverified/historical evidence.
- [x] Migration dependencies and established owner decisions preserved.
- [x] **Owner approved this map and Phase-One-first execution on 2026-12-14.**
