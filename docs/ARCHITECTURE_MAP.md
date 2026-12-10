# havel-wm — Phase Zero: Architecture Recovery Map

Status: DRAFT for approval. Evidence from reading the actual
implementations (monorepo `src/havel-lang/`, `modules/`, `src/host/`;
WM `src/`, `wlr_bridge.c`), not from names or docs.

Owner decision required before Phase One architectural work begins —
the open questions are collected in §8.

---

## 1. Existing Havel capabilities (verified)

### 1.1 Runtime and execution

| Capability | Where | Evidence |
|---|---|---|
| Full engine with modules/scheduler/JIT | `src/havel-lang/runtime/HavelEngine.hpp` (`HavelEngine`, `initializeMinimal/Full`, `execute`, `executeBytecode`, `vm()`, `modules()`) | havel's own app (`src/Havel.cpp:156-174`) uses `HavelEngine` directly |
| VM with host functions, GC, tiering | `compiler/vm/VM.hpp` (`registerHostFunction`, `setModuleNamespace`, `makeRoot`, `getHostObjectField`) | Used by every bridge |
| Host module registry | `runtime/HostContext.hpp:163` (`HostModule { name, functions }`), `compiler/runtime/HostBridge.hpp` (`registerModule`) | 24 bridges in `src/host/module/bridges/` |
| Dotted namespace publishing | `system_object_initializer` + `setModuleNamespace` + `setHostObjectField` | `SystemBridge.cpp:19-75` (merge-or-create pattern) |
| Scheduler (fibers, no OS threads) | `runtime/concurrency/Scheduler.hpp` — hotkey/normal/background classes, Drop/Replace/Queue/Coalesce policies | `vm->setScheduler(&Scheduler::instance())` in HavelEngine |
| EventQueue | `compiler/runtime/EventQueue.hpp` — `push`, `onEvent`, worker pool, `ASYNC_HOST_COMPLETE` | Thread-safe; events wake parked goroutines |
| `when`/`on`/modes/dynamic hotkeys | `modules/lang/ast.hv` — `WhenBlock`, `OnModeStatement`, `OffModeStatement`, `OnComboStatement`, `OnKeyDown/UpStatement`, `OnMessageStatement`, `OnReloadStatement`, `OnStartStatement`, `ModeDefinition`, `ConfigBlock`, `ConfigSection` | Compiled by the self-hosted pipeline (`modules/lang/`) |
| Hotkey arrow syntax | `F1 => ...`, `^+V => { ... }`, `Enter when mode gaming && title "genshin" => sequence { ... }` | `scripts/apps/example.hv` (canonical) |
| Config/State persistence | `config.get/set/save` bridge; `modules/std/config.hv` (TOML-backed wrapper with defaults, autosave, sections) | Canonical app: `config { file: "...", defaults: { ... } }` |
| UI module | `modules/ui/` (ui, components, css, style, events, markup) + `gui.*` bridge functions (`gui.window/menu/input/choice/message/onKey/image/button`) | Canonical app lock-screen example |
| Testing | `scripts/tests/`, `*.hv.test`, module `testmod/`, `test_builtins/` | Havel's own conventions |

### 1.2 The `window` module (the critical reuse case)

`modules/app/window.hv` — a full OOP window API:

- `class Window` with ~60 methods: `valid, title, className, class, pid,
  exe, cmdline, type, role, transient, desktop, geometry, pos, size,
  setSize, screenPos, frameExtents, state(s), isMinimized/Maximized/
  Fullscreen/Hidden/Above/Below, decorated, focusable, exists, info,
  activate, raise, lower, close, kill, minimize, maximize, restore,
  hide, show, move, resize, moveResize, center, moveToCorner,
  moveToMonitor, moveMonitor(Next/Prev), min, unmin, max/unmax/toggleMax,
  sticky, isSticky, shade, isShaded, skipTaskbar, skipPager …`
- `class Desktop` (`switchTo`)
- module-level `active, activeId, list, find, findByTitle, findByClass,
  findByPid, findBySpec, findAllBySpec, activate, close, minimize,
  maximize, focus …`
- **Backend:** FFI to libX11 (`modules/app/x11.hv`) + EWMH via
  `shell.exec`/xprop — it is X11-only today.

### 1.3 Key architectural fact

The Havel `window` module already defines the user-facing window
object model, but drives it through X11 FFI. On Wayland the same
module's methods must be backed by the **compositor's own state**
instead of X11 round-trips. This is the central adaptation problem of
the whole recovery — and the reason the current WM's 137 flat
`snake_case` host functions are a parallel design rather than an
adapter.

---

## 2. Existing compositor subsystems (havel-wm inventory)

Sizes from `find src -name "*.cpp" | xargs wc -l` — 71 files, 32,146
lines total.

| Subsystem | Location | State |
|---|---|---|
| Outputs, rendering, frame loop, gamma/zoom/capture | `wlr_bridge.c` (5,379 lines C) | Works; the [Grab] motion, decoration, per-output paths all live here |
| Scene graph ops | `src/wm/scene/` | Works |
| Window model (C++) | `src/wm/core/Window.cpp`, `CoreWindowManager.cpp`, `WindowGroupManager.cpp`, `WindowRules` | Works but is a *second* window model parallel to Havel's `window.hv` |
| Workspace/model state | `src/wm/core/Server.cpp` (3,900+ lines) | Works; owns active workspace, monitor rules, settings, floating rules |
| Havel integration | `src/wm/havel/HavelHost.cpp` (1,572 lines) via the **C API** (`havel_newstate` + 73 flat host fns) | Diverged: flat snake_case names, no dotted namespaces, no module objects |
| Decorations | `src/wm/plugins/ServerDecorationPlugin.cpp` | Works (scene-node drawn) |
| Plugins (17 C++ .so-style) | `src/wm/plugins/` | Work; each has its own config channel and render loop contribution |
| Shell apps (Qt) | `src/shell/{filemanager,panel,screenshot,terminal,settings,texteditor,lockscreen}` | ~8.8k lines Qt; several with broken functionality (user report) |
| IPC | `src/shell/IPCServer.cpp` JSON-RPC, 62 commands | Works; duplicates the scripting surface |
| REPL | `src/shell/repl` | Works over IPC `havel_eval` |
| Tests | `tests/runtime/run_runtime_tests.sh` (16 phases, 124 checks) + python probes | Works; structure diverges from Havel's test conventions |

### Known critical defects (from this session's verified work)

- XWayland: resized X windows keep rendering their original buffer;
  Wayland-side key injection never reaches a focused X client; ghost
  decoration strips persist after close (documented in
  `docs/XWAYLAND_CHECKLIST.md`).
- Model/native geometry split: the C++ `View` model geometry does not
  track compositor-side moves unless every write path is explicitly
  pushed (fixed for move/resize/fullscreen/minimize/restore; the model
  still never *receives* the committed size — `Window` width reads 0
  until a script resizes).
- Startup black-screen history (user report; the months-long state the
  user named directly).

---

## 3. Divergence matrix

| # | Subsystem / capability | Classification | Action | Havel abstraction to reuse |
|---|---|---|---|---|
| 1 | wlroots integration (outputs, scene, frame loop) | Native-required | Keep native | — |
| 2 | Input device plumbing + injection primitives | Native-required | Keep native | — |
| 3 | XWayland lifecycle | Native-required | Keep native; fix the 3 documented defects | — |
| 4 | Havel runtime integration via C API (`havel_newstate`, 73 flat fns) | Duplicate / Reusable | Replace with direct `HavelEngine`/VM integration (Phase Two) | `HavelEngine`, `HostContext`, `Modules` |
| 5 | 137 flat snake_case host functions | Duplicate | Consolidate into dotted module adapters (`window.*`, `mouse.*`, `display.*`, `workspace.*`, `wm.*`) | `HostModule` + `system_object_initializer` pattern from SystemBridge |
| 6 | `keybind("^+F1", fn)` + C++ combo parser | Duplicate | Delete; hotkeys become arrow statements compiled by havel-lang; WM only consumes `HOTKEY_TRIGGER` events | EventQueue `HOTKEY_TRIGGER`, scheduler policies |
| 7 | `settings.json` store + typed validators | Duplicate | Replace with `config { }` block + `config` module (`config.get/set/save`) | `modules/std/config.hv`, `ConfigBridge` |
| 8 | `plugins.json` + C++ PluginManager config channel | Duplicate | Plugins become Havel modules; native parts stay as adapters | `HostModule` registry, scheduler |
| 9 | C++ Window model (`Window`, `CoreWindowManager`) | Reusable (native half) / Duplicate (policy half) | Keep as the native window adapter's backend; expose Havel `Window` objects over it; delete the flat function surface | `modules/app/window.hv` `class Window` |
| 10 | `window_geometry/move/resize/…` host fns | Duplicate | Fold into `window.*` dotted adapter | same |
| 11 | Workspaces (switch/named/tag/hidden/empty) | Reusable | Expose as `workspace.*` / `Desktop` class methods | `class Desktop` in window.hv |
| 12 | Monitor rules | Reusable | Expose as `display.place` / adapter | `display` module |
| 13 | Floating/window rules (C++ WindowRules) | Reusable | Express rules as `when` blocks + window predicates; keep native matcher only if matching must happen per-map in native | `WhenBlock` |
| 14 | Modes | Duplicate (none exists in WM; Havel has it) | Adopt Havel `modes { }` / `on mode` natively | `ModeDefinition`, `ModeBridge` |
| 15 | Notifications | Reusable | Keep D-Bus protocol in native; expose `gui.notify` | `gui.*` bridge |
| 16 | Decorations rendering | Native-required | Keep native (scene nodes); policy (title, buttons, theme) exposed to scripts | adapter fields |
| 17 | Animations | Reusable | Policy to Havel; primitives native | scheduler timers |
| 18 | Qt shell apps (7 apps, ~8.8k lines) | Havel-required / Broken | Rewrite as `gui.*` Havel scripts; delete bloat with no Havel equivalent | `modules/ui/`, `gui.*` bridge |
| 19 | JSON-RPC IPC (62 commands) | Reusable | Shrink to debug/REPL + external integration; every remaining command routes to the same native implementation the script surface uses | one implementation per capability |
| 20 | Runtime test harness (shell + python probes) | Reusable | Keep as compositor smoke layer; behavioral tests move to `scripts/tests/wm/*.hv` | Havel test conventions |
| 21 | Config docs (CONFIG.md current API) | Broken (documented-as-superseded) | Migrate with §7 config work; doc already points at the charter | — |
| 22 | Lock screen | Reusable | Rewrite on `gui.*` (`io.block` + `gui.window` example exists) | `gui.*`, `io.block` |
| 23 | Screenshots/portals | Native-required | Keep native; expose `screenshot.*` | bridge exists |

---

## 4. Missing native adapters (to build in Phase Two/Three)

1. **`window` backend adapter** — make the Havel `Window` class's
   methods resolve against compositor state. Two viable shapes (§8,
   decision required):
   - (a) inject a `wm` host module exposing `wm.*` primitives and
     **rewrite `modules/app/window.hv`'s backend** to call them when
     running under havel-wm (protocol-detect: `display.isWayland`);
   - (b) register a compositor-native `window.*` host module that
     shadows the X11 one, keeping the Havel `Window` class as-is but
     re-pointing its calls.
2. **`workspace` adapter** — `Desktop` class methods backed by the
   compositor's workspace state (switch, named, tag, hidden, empty).
3. **`display` adapter** — monitors, placement (monitor rules),
   gamma/brightness per-output (bridge functions already exist).
4. **Input adapters** — mouse/keyboard/IO over the injection
   primitives (verified working: warp, click, scroll, sendKey).
5. **Event adapter** — publish map/unmap/focus/move/resize/workspace/
   mode events into the EventQueue so `when`/`on` and `event.subscribe`
   see them.
6. **Session/state adapter** — lock state, idle, per-monitor prefs via
   the State/config modules.

---

## 5. Incorrect implementation boundaries found

1. **The C API became the architecture.** The WM embeds via
   `havel_newstate` and 73 flat functions while havel's own apps embed
   via `HavelEngine` (direct VM, modules, scheduler). Two integration
   models exist; the WM picked the weaker one.
2. **Config as JSON databases.** `settings.json` + `plugins.json` +
   per-plugin config channels duplicate the `config` module and the
   `ConfigBlock` statement.
3. **A second hotkey language.** `keybind("^+F1", fn)` + combo parsing
   in C++ duplicates arrow hotkeys compiled by havel-lang with
   when-gating.
4. **A second window model.** The C++ `Window`/`CoreWindowManager`
   model never synchronizes with Havel's `Window` class; the model's
   committed size is never received from the compositor (reads 0).
5. **IPC as an internal API.** 62 JSON-RPC commands implement behavior
   the scripting surface also implements, through separate code paths
   (e.g. `move_to_workspace` IPC vs `move_to_workspace` host fn now
   share typed methods — but that unification is recent and partial).
6. **Qt shell apps** duplicate compositor UI responsibilities outside
   the compositor's own scene graph.
7. **Three event paths** (C++ plugin callbacks, IPC subscribe stream,
   EventQueue) where Havel's runtime provides one.

---

## 6. Critical compositor defects (Phase One targets)

Verified this session or user-reported:

1. XWayland resize: the resized window keeps rendering its original
   buffer (X pixmap is correct; the scene never picks up the new
   buffer).
2. XWayland keyboard: Wayland-side injection never reaches the focused
   X client.
3. Ghost decoration strips persist after window close.
4. Startup black-screen history (user report; needs a real-hardware
   reproduction matrix in Phase One). Headless verification (2026-12-08,
   post-PAM-fix build): boots with zero black pixels, background
   covers the full layout, two outputs, XWayland attached — the
   black-screen defect is NOT reproducible headless; real-hardware
   matrix still pending.
5. Model/native geometry desync (partially fixed; committed size still
   never flows into the model).
6. Shell apps with broken functionality (user report; audit in Phase
   Seven §7.3).
7. **Lock screen crash (FIXED 2026-12-08):** scrubPamResponses read
   PAM-owned response buffers after pam_authenticate — heap-use-after-
   free on every wrong-password attempt, caught by ASAN in the runtime
   harness. Fixed by following swaylock's ownership model (never touch
   the responses after pam_authenticate; scrub our own password copy).
   Harness: 140 passed, 1 failed (OpenGL smoke — no DRM render node in
   this container).

---

## 7. Public API inconsistencies

- 137 flat snake_case host functions vs Havel's dotted `module.verb`
  convention.
- Two hotkey syntaxes (arrow statements vs `keybind` strings).
- Two config stores (settings.json vs plugins.json vs config module).
- Two window models (C++ model vs `window.hv` classes).
- `let` appears in older WM scripts; removed in Havel.
- Three event paths (plugin callbacks, IPC subscribe, EventQueue).
- Doc surface: CONFIG.md documents the current API and points at
  REDESIGN.md — consistent, but the API itself is not unified.

---

## 8. Unresolved design decisions (owner sign-off required)

1. **`window.hv` backend strategy:** rewrite the X11 backend behind
   the same `Window` class (option a: `wm.*` primitives + protocol
   detection via `display.isWayland`), or register a compositor-native
   `window.*` host module that shadows it (option b)? (a) keeps one
   Havel-visible API and fixes X11-era assumptions; (b) is less work
   but leaves two windows modules. **Recommendation: (a).**
2. **IPC transport:** keep JSON-RPC over the unix socket for external
   clients, or replace with a simpler line protocol? Keep only as
   debug/REPL surface? (Recommendation: keep the socket, shrink to a
   small set of external commands + `havel_eval`.)
3. **Plugin granularity:** which of the 17 C++ plugins are
   native-required vs Havel-migratable in the first pass? (Draft
   classification in REDESIGN.md §6.3.)
4. **X11 compatibility scope:** does havel-wm need to keep the X11
   FFI path of `window.hv` working for non-WM usage, or is the WM the
   only supported environment going forward?
5. **Where committed size flows:** should the C++ model subscribe to
   compositor commits (model width stops reading 0), or should the
   model rect be deleted in favor of always reading native geometry?

**SIGNED OFF (owner, 2026-12-08) - these are binding for Phase Two+; agents do not re-decide them:**

1. **`window.hv` backend: option (a).** One API. `wm.*` compositor
   primitives are consumed inside `modules/app/window.hv` behind
   `display.isWayland`; the flat `window_*` host functions are deleted
   as the class's methods migrate onto them. No shadow module.
2. **IPC: keep the socket, shrink the surface.** `havel_eval` plus a
   small set of external debug/integration commands. Every other
   capability routes through the same native implementation the script
   surface uses; duplicate command paths are deleted.
3. **Plugin granularity.** Native-required: anything touching the scene
   graph, output damage, input device lifecycle, or protocols. Havel-
   migratable: `AltTab`, `Overview`, `Notifications`, `CustomLayouts`,
   `WindowSnap`, `HotCorners`, `Scale`, `Draw`, `FPS`, `WorkspaceInfoBar`.
   Native until Phase Three proves the adapter path:
   `ServerDecoration`, `Wallpaper` (damage), `Gamma`, `Zoom`.
4. **X11 scope: `window.hv` stays dual-backend.** `display.isWayland`
   switches backends; the WM's `wm.*` module is the preferred backend
   when present; standalone Havel apps on X11 keep the FFI path. No
   regression for non-WM usage.
5. **Committed size flow: both, staged.** The model subscribes to
   commits so `Window.width` stops reading 0; the model rect is deleted
   once the adapter path is verified. A stale-reading model never stays
   the primary source.

**Also binding:** `HavelLangStubs.cpp` is not a permanent file (already
deleted in `38679b1`). Phase Two's first commit is the embed gate
`test-havel-embed` (HavelEngine from an arbitrary non-Havel main,
linking the three archives directly) - it must print `embed test PASS`
and exit 0 before any adapter work. Verified 2026-12-09: PASSES.

---

## 9. Migration dependencies

```
Phase 0 (this map) ──► owner decisions on §8
        │
        ▼
Phase 1  compositor stability (independent; can start now)
        │
        ▼
Phase 2  HavelEngine-direct integration ──► adapters (window/workspace/
         display/input/events) ──► dotted module surface
        │
        ▼
Phase 3  API contract (capability matrix §4.2) ──► config/state migration
        │                                        │
        ▼                                        ▼
Phase 4  plugin migration ──────────────► gui.* desktop components
        │
        ▼
Phase 5  unified tests ──► docs/examples ──► daily-driver acceptance
```

Hard rule: no plugin migration or new modules before Phase 2 lands and
the §8 decisions are made.

---

## 10. Exit criteria checklist (Phase Zero)

- [x] Havel capabilities inventoried with implementation locations.
- [x] WM subsystems inventoried by directory and size.
- [x] Divergence matrix classifying every subsystem.
- [x] Duplicate functionality identified (C-API integration, JSON
      config, keybind parser, second window model, IPC internals).
- [x] Missing native adapters listed (6).
- [x] Incorrect boundaries listed (7).
- [x] Critical defects listed (6).
- [x] API inconsistencies listed (7).
- [x] Migration dependencies drawn.
- [ ] **Owner approval of this map and the §8 decisions.**
