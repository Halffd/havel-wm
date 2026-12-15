# The havel-wm user interface

Two UI layers live in this repository, and only one of them is Qt.

| Layer | Where | Runs as | Qt? |
|---|---|---|---|
| Compositor overlays, decorations, fonts, lock screen | `src/wm/render/`, `src/wm/plugins/`, `src/ui/` | inside `havel-wm` | **no** — C++ on the wlroots scene graph |
| Shell applications (panel, file manager, terminal, …) | `src/shell/` | separate processes, ordinary Wayland clients | **yes** — Qt 6 Widgets |

The compositor itself never links Qt. It draws its own overlays with the
GLES2 scene-graph path (`src/wm/render/OverlayRenderer.cpp`), so the
alt-tab grid, the overview and the app launcher do not need a second
window system. The shell applications are normal Qt programs; they are
clients of the compositor like any other window.

---

## 1. Compositor-side UI (no Qt)

| Part | Source | What it does |
|---|---|---|
| Overlay renderer | `src/wm/render/OverlayRenderer.cpp` | draws plugin overlays into the scene graph |
| Alt-tab | `src/wm/plugins/AltTabPlugin.cpp` | the window switcher grid |
| Overview | `src/wm/plugins/OverviewPlugin.cpp` | all windows of a workspace, scalable |
| App launcher | `src/wm/plugins/AppLauncherPlugin.cpp` | the in-compositor launcher |
| Workspace info bar | `src/wm/plugins/WorkspaceInfoBar.cpp` | the workspace overlay |
| Server-side decorations | `src/wm/plugins/ServerDecorationPlugin.cpp` | window borders and title bars drawn by the compositor |
| Fonts | `src/ui/font/Font.cpp` | FreeType: bitmap (BDF) and vector (TTF) faces |
| Lock screen | `src/ui/lock/ScreenLock.cpp` | the in-process lock screen (`lock_screen` / `unlock_screen` / `is_screen_locked` over IPC) |

These are configured from `config.hv` and from the plugin config store,
not from the Qt apps — see [CONFIG.md](CONFIG.md).

---

## 2. Qt 6 shell applications

All of them live in `src/shell/` and are built only when Qt 6 is found
(see [Building](#3-building)).

| Binary | Source | Qt modules | What it does | Talks to the compositor |
|---|---|---|---|---|
| `havel-panel` | `src/shell/panel/` | Core, Gui, Widgets, Network | taskbar: clock, app launcher, one button per open window, focus/minimize/maximize/restore/close per window | **yes** — IPC socket |
| `havel-filemanager` | `src/shell/filemanager/` | Core, Gui, Widgets, Concurrent | file browser: tabs, tree and list views, copy/cut/paste/rename/delete, thumbnails, file properties, file associations | no |
| `havel-terminal` | `src/shell/terminal/` | Core, Gui, Widgets | runs a shell in a `QProcess` and renders the output in a text widget (merged stdout/stderr — a line-based shell, not a PTY terminal), tabs, font/colour/opacity settings | no |
| `havel-screenshot` | `src/shell/screenshot/` | Core, Gui, Widgets | capture: full screen, active window, selected region, one monitor, all monitors; save to file or copy to the clipboard | no |
| `havel-texteditor` | `src/shell/texteditor/` | Core, Gui, Widgets, PrintSupport | plain-text editor: open/save, find and replace, print | no |
| `havel-settings` | `src/shell/settings/` | Core, Gui, Widgets | seven pages (appearance, behaviour, keybindings, windows, workspace, display, input) stored in its own `QSettings` file | no |
| `havel-lock` | `src/shell/lockscreen/` | Core, Gui, Widgets | fullscreen lock screen, authenticates through `pamtester` (or `checkpassword`) | no |
| `havel-repl` | `src/shell/repl/` | none — plain stdio + nlohmann/json | interactive interpreter on the compositor IPC socket | **yes** — IPC socket |

The panel is the only Qt application that drives the compositor: it is
the taskbar, so it reads the window list and moves windows around.
`havel-repl` is the same idea without a GUI — it speaks the same socket
protocol from a terminal.

The file manager, terminal, screenshot tool, text editor and settings
window are standalone: they use the filesystem and their own settings.
They do not read or write the compositor's settings store
(`~/.config/havel-wm/settings.json`) — the compositor's configuration
path is `config.hv` plus the plugin config, documented in
[CONFIG.md](CONFIG.md).

---

## 3. Building

Qt 6 is **optional for the compositor** and **required for the shell
applications**:

```cmake
find_package(Qt6 COMPONENTS Core Gui Widgets QUIET)
if(Qt6_FOUND)
    set(PANEL_ENABLED ON)
```

* `PANEL_ENABLED` gates `src/shell/panel`, `filemanager`, `terminal`,
  `screenshot`, `texteditor`, `settings` and `lockscreen`.
* Without Qt 6 the build still produces `havel-wm` and `havel-repl`; the
  shell applications are simply not built.
* Extra Qt components: `Network` for the panel, `Concurrent` for the
  file manager, `PrintSupport` for the text editor.

```bash
./build.sh 6 build          # fast debug build (no LLVM)
./build.sh 0 build          # debug build with LLVM
```

The binaries land in `build-debug/` (`havel-panel`, `havel-filemanager`,
…) and are installed into `bin/`.

---

## 4. Running

The compositor and the applications talk over a unix socket. Its path
comes from `HAVEL_IPC_SOCKET`, otherwise from
`$XDG_RUNTIME_DIR/havel-wm.sock`:

```bash
havel-wm &                          # compositor
havel-panel --socket "$XDG_RUNTIME_DIR/havel-wm.sock"
```

`havel-panel` accepts `--socket <path>` (default `/tmp/havel-wm.sock`).
The other applications take their own arguments; `havel-repl` takes the
socket path as well.

The applications are ordinary Wayland clients: they need a Wayland
display (`WAYLAND_DISPLAY`) to show their windows.

---

## 5. The panel's protocol

The panel speaks JSON-RPC 2.0 over the IPC socket — one request per
line, one answer per line:

```json
{"jsonrpc":"2.0","id":1,"method":"get_windows","params":{}}
{"id":1,"jsonrpc":"2.0","result":[]}
```

Methods the panel uses:

| Method | Params | Effect |
|---|---|---|
| `get_windows` | — | the window list (`id`, `appId`, `title`, `workspace`, `floating`, `minimized`, `maximized`, `fullscreen`, `opacity`) |
| `get_focused` | — | the id of the focused window |
| `focus` | `{"id": N}` | focus a window |
| `minimize` | `{"id": N}` | minimize a window |
| `maximize` | `{"id": N}` | maximize a window |
| `restore` | `{"id": N}` | restore a window |
| `close` | `{"id": N}` | close a window |

The panel polls the window list and the focused window every two
seconds. The full command set is in [IPC_API.md](../IPC_API.md).

---

## 6. Verification

What is checked automatically:

* `test-panel-ipc` (`tests/test_panel_ipc.cpp`) drives the panel's own
  client against a **live compositor**: it connects, receives the window
  list, finds the probe window, and its focus, minimize and close calls
  are verified through the compositor's own state. The harness runs it
  in phase 7f (`tests/runtime/run_runtime_tests.sh`).
* The harness run that produced this documentation:
  `=== runtime verification: 141 passed, 0 failed, 0 skipped ===`.

What is **not** covered by the harness: the interactive behaviour of the
file manager, terminal, screenshot tool, text editor, settings window
and lock screen. They are compiled and installed, but no automated
check drives their windows.
