# havel-wm redesign charter

Written after your feedback. Every point below starts from what the
Havel platform already provides (verified by reading the monorepo), not
from what the current C++ implementation does. This is the target state;
migration happens module by module, each keeping the desktop usable.

---

## What Havel already has (the platform this WM ignored)

Discovered in the monorepo — none of this needed inventing:

**Host modules with dotted APIs** (`src/host/module/bridges/`, 24
modules, ~300 host functions, all registered as `module.verb` and
published as namespace objects via `system_object_initializer`):

| Module | Already provides |
|---|---|
| `window` | **85 functions** — find/findAllBySpec/findByTitle/ByClass/ByPid, active/activeId, move, moveRel, resize, moveResize, pos, area, min/max/restore, close, focus, hide/show, setOpacity/getOpacity, setAlwaysOnTop, fullscreen, snap, sticky/pin, shade, skipTaskbar/skipPager, borderless, moveToDesktop, currentDesktop, desktopCount, getMonitors, moveToMonitor/Next/Prev, screenshot, terminate, pid, class, title, icon, filter, each, sort, properties, groupNames |
| `mouse` | pos, move, moveRel, click, down, up, scroll, buttons, lastButton(State), setSpeed/setDPI/setAccel, releaseAll |
| `keyboard` | getKey, isKeyPressed, keys, state, locks, modifiers, setLock, lastKey(s)/lastState/lastModifiers |
| `io` | send, sendKey, sendText, sendModifiers, get, getKey, getMouse, getClipboard, wait, state, isKeyPressed, executor mode |
| `display` | getMonitors, getMonitorsArea, monitorsResolution, getPrimary, getCount, displayNum, protocol, isWayland, wm |
| `event` | subscribe, unsubscribe, publish, cancel, subscriptionArg |
| `screenshot` | full, monitor |
| `gui` | notify (+ the whole gui.* scripting toolkit in the example app) |
| `timer` | after, every |
| `process` | run, runDetached, spawn, kill, find, exists, nice |
| `app` | exit, restart, reload, getVersion, getEnv/setEnv, openUrl, getHostname/Username/HomeDir/OS/CpuCores |
| `config` | get, set, save |
| `mode` | register, set, current, list, previous, transitions, time |
| `group` | add, remove, get, list, find, findBy |
| `sys`/`system` | exit, detect, hardware |
| `hotkey` | register, remove, enable, disable, list, trigger, onAnyKey |
| `alttab` | show, hide, next, previous, select, toggle, getWindows |
| `automation` | createAutoClicker/AutoKeyPresser/AutoRunner, stopAll |
| `active` | get, title, class, exe, pid, close, min/max, move, resize, hide/show |
| `mapmanager`, `devices`, `extension`, `textchunker`, `clipboard`, `media`, `audio`, `brightness` | … |

**Language statements** (`modules/lang/ast.hv`): `config { ... }`,
`devices { ... }`, `modes { ... }` (with class/title/ignore matchers),
`on mode X { } else { }`, `off mode X { }`, `on combo`, `on keydown/up`,
`on message`, `on reload`, `on start`, `when <cond> { }`, `y when mode
gating`, hotkey **arrows** (`F1 => send "hello"`, `^+V => { ... }`,
`Enter when mode gaming && title "genshin" => sequence { ... }`),
`toggle <name> { while <name> { ... } }`, `map { left: "a" ... }`,
`unmap all`, `gui.window/menu/input/choice/message/onKey`, `defer`,
`go`, `match`, `with`.

**Runtime**: a single Scheduler (fibers, no OS threads; hotkey/normal/
background classes; Drop/Replace/Queue/Coalesce trigger policies) and an
EventQueue (`push`, `onEvent`, worker pool for blocking host calls,
ASYNC_HOST_COMPLETE) — the event system the WM was told to reuse and
instead rebuilt three times over.

**The `window` module is exactly the WM's native API surface**, already
shaped, already dotted, already documented by its 85 entries.

---

## The complaints, each mapped to its resolution

### 1. Naming — snake_case was never Havel

- Kill every `snake_case` host function the WM registered
  (`get_monitors`, `move_to_workspace`, `set_window_opacity`, …).
- The WM exposes the **`window.*`, `mouse.*`, `keyboard.*`, `io.*`,
  `display.*`, `screen.*`, `workspace.*`, `wm.*` dotted namespaces**,
  implemented by thin adapters over the existing bridges where the
  semantics match (window.move, window.resize, window.setOpacity,
  mouse.warp…), and by new WM-specific functions where the concept is
  the compositor's (workspace.switch, wm.reload, layout.*).

### 2. Config in JSON → config blocks and modules

- Delete `settings.json` and `plugins.json` as the user-facing format.
- Configuration is a **`config { ... }` block** inside the user's
  `config.hv` (Havel parses `ConfigBlock` natively), persisted via the
  **`config` module** (`config.get/set/save`) which already exists.
- Plugin settings become **module state** — each plugin is a Havel
  module with `init`/`loadConfig`, configured as
  `import panel { height: 30, position: "bottom" }`.

### 3. Scattered window_* functions → the `window` module adapter

- The WM plugs into havel-lang's **HostModule** mechanism
  (`HostContext.hpp:163` — name + `registerFn`), published as a
  `window` namespace object with the 85-function surface above. No new
  design; the API already exists, the WM implements its backend.

### 4. Mouse/IO ignored → `mouse` and `io` module adapters

- `mouse.warp/move/click/scroll` wrap the existing pointer injection.
- `io.send/sendKey/block/unblock` wrap key injection and the input
  gates (io.block is already a Havel concept used by the lock screen).

### 5+6. Hotkeys: `Mods+Key` → arrows, everywhere

- `keybind("^+Return", fn)` and the `^!F1` parser live in C++ — delete.
- Hotkeys are **arrow statements compiled by havel-lang itself**
  (`F1 => ...`, `^!V => { ... }`, `Enter when mode gaming && title
  "genshin" => sequence { ... }`). The WM's job is only: receive
  `HOTKEY_TRIGGER` from the EventQueue, run the fiber, apply
  Drop/Replace/Queue/Coalesce policy. No keybind parser in the WM.

### 7. Events → scheduler + EventQueue, not `on_window_open`

- WM events (map/unmap/focus/move/mode change) are **published to the
  EventQueue**; scripts react with the language's own constructs:
  `when window.active.title has "..." { }`, `on mode gaming { }`,
  `event.subscribe`. No `on_window_open`-style host callbacks — the
  curse named in the feedback is exactly what not to build.

### 8. Window groups → `modes`/`group` blocks

- `group` module exists (`group.add/remove/find/list`). Window grouping
  configuration becomes `modes { ... }` + `group.*`, not hand-designed
  C++ snake_case functions.

### 9. C/C++ where Havel belongs → invert the layering

- The C++ layer shrinks to: wlroots plumbing, rendering, input
  injection, and **one adapter module** (`wm` host module) that exposes
  the compositor to the VM.
- Everything else moves to `.hv`: keybind semantics (already compiled
  by havel-lang), window rules (`when` conditions), modes, layout
  policies, the panel/launcher/notifications glue, config handling.
- The VM is linked **directly into the C++ compositor** (it already is
  via libhavel_lang) — no C embedding shim; `SourceExecuteOptions` +
  `PipelineOptions` (`vm_setup`, `system_object_initializer`,
  `host_functions`) are the sanctioned injection points.

### 10. Long names → ergonomics

- `set_window_always_on_top(id, true)` → `window.pin(id)`
- `move_to_workspace(id, 3)` → `window.moveToDesktop(id, 3)`
- `get_monitors()` → `display.getMonitors()`
- Havel naming: verbs on modules, short nouns, dotted namespaces.

### 11. Qt shell apps → the `gui` module

- The seven Qt shell apps (`filemanager` 3376 lines, `screenshot` 1312,
  `terminal` 1257, `panel` 1359, `settings` 936, `texteditor` 363,
  `lockscreen` 325 — ~8.8k lines of Qt) become **Havel scripts using
  the `gui.*` toolkit** (`gui.window`, `gui.menu`, `gui.input`,
  `gui.choice`, `gui.button`, `gui.image`) rendered by the
  compositor's own scene graph, exactly like the lock-screen example in
  the canonical app script. Bloat that has no Havel equivalent is
  deleted, not ported.

### 12. IPC/DBus everywhere → in-process

- The VM runs inside the compositor; scripts call functions, they do
  not cross sockets. The JSON-RPC server shrinks to a **debug/REPL
  entry** (`havel_eval` for the REPL and external tooling only).
- D-Bus (notifications) stays as the one external protocol — it is a
  protocol, not an internal bus.

### 13. `let` → gone

- `let` is already deprecated in Havel; no WM script or doc example
  uses it. Bare assignment only (`history = []`).

### 14. Unstable API → this charter + the module table

- The dotted module surface above **is** the stable API. Additions
  append; renames are breaking and require a version bump of the `wm`
  module.

### 15. Tests → unified with Havel's structure

- Havel tests: `scripts/tests/`, `*.hv.test`, module `testmod/`,
  `test_builtins/`. The WM's `tests/runtime/` shell harness shrinks to
  smoke-boot + pixel-capture checks; behavioral tests become
  `scripts/tests/wm/*.hv` run by the VM against the live compositor —
  the same runner Havel uses.

### 16. Distinguish the three script kinds

- **`config.hv`** — declarative + hotkeys + modes; loaded at boot and
  on `on reload`.
- **`modules/*.hv`** — user modules (`import`).
- **`scripts/*.hv`** — imperative one-offs, run via the REPL or
  `wm.run(path)`.
- Failure surfacing: a script that fails to parse or apply **logs a
  visible on-screen notification** and keeps the previous good config
  (already partially true; make it universal and visible).

### 17. Consolidation order (so the WM stops being unusable)

The daily-driver blockers first, in this order:

1. **Input path correctness** — click-to-focus, keyboard delivery to X
   clients, drag on X windows (the XWayland gaps already documented).
2. **Rendering correctness** — X window buffer updates on resize
   (XWayland gap), no ghost decorations.
3. **Config migration** to config blocks (removes the JSON split-brain
   that makes every setting ambiguous).
4. **Panel/launcher as Havel gui scripts** (deletes the Qt bloat).
5. Only then features.

### 18. Design questions get asked

Before any decision that shapes the API or the config surface, the
question goes to you with options. No more agent-opinion defaults like
snake_case or `Mods+Key`.

---

## Target config.hv (illustrative, using only verified platform syntax)

```havel
// config.hv — the whole WM configuration
import window, mouse, io, display, workspace, layout, panel

config {
    gaps: 10
    borderWidth: 2
    animations: true
    backgroundColor: "0.1,0.1,0.15"
    workspaces: 10
}

panel {
    position: "bottom"
    height: 30
    launcher: true
    clock: true
}

modes {
    coding: { class: ["foot", "alacritty"] }
    default: { class: ["*"] }
}

on mode coding { layout.set("master_stack") }

// hotkeys are arrows, compiled by havel
^!Return => io.spawn("foot")
F1 => workspace.switch(1)
^+Left => window.moveRel(-30, 0)

// events through when/on, not callbacks
when window.active.title has "vim" { layout.set("monocle") }
on window.map { log("mapped: " + it.title) }

// window rules are when-conditions, not JSON
when window.class == "steam" { window.float() }
```

---

## Migration map (old → new, module by module)

| Today (C++/snake/JSON) | Target (Havel module) |
|---|---|
| `keybind("^+F1", fn)` + C++ parser | arrow statements (`^+F1 => { }`), EventQueue dispatch |
| `gaps(10)`, `border_size(2)`, `settings("...")` | `config { gaps: 10 ... }` + `config` module |
| `get_monitors()` | `display.getMonitors()` |
| `move_to_workspace(id, 3)` | `window.moveToDesktop(id, 3)` |
| `set_window_opacity(id, 0.8)` | `window.setOpacity(id, 0.8)` |
| `set_window_always_on_top(id, true)` | `window.pin(id)` |
| `warp_cursor/click_pointer/scroll_pointer` | `mouse.warp/click/scroll` |
| `io.injectKey` | `io.sendKey` / `keyboard.*` |
| `notify("s","b")` | `gui.notify("s", "b")` |
| `workspace(3)`, `workspace_next/prev` | `workspace.switch(3)` / `workspace.next()/prev()` |
| `monitor_rule("H1", 0, 720)` | `display.place("H1", 0, 720)` |
| `floating_rule("app")` | `when window.class == "app" { window.float() }` |
| `plugins.json` + PluginManager C++ | plugin Havel modules + `import panel { ... }` |
| `settings.json` | `config` module (`config.save`) |
| Qt panel/launcher/settings/filemanager | `gui.*` Havel scripts |
| 62 JSON-RPC commands | `wm.*` host module + REPL/`havel_eval` debug entry |
| `window_at/window_geometry/begin_drag` | `window.at/geometry/drag` (dotted) |

---

## What stays C++ (the honest boundary)

- wlroots integration: outputs, scene graph, rendering, damage.
- Input device plumbing and injection primitives (XTest/wlr-seat).
- XWayland server lifecycle.
- The `wm` host-module adapter (a few hundred lines) exposing exactly
  the dotted surface above to the VM.
- Screenshot/portal plumbing (protocols, not policy).

Everything else — policy, configuration, rules, modes, panel, layout
logic, scripting surfaces — is Havel.
