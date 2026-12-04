# havel-wm configuration, plugins and scripting

One file, the whole surface. Everything here is live-applied where the
section says so — no restart needed unless stated.

Three layers, in dependency order:

| Layer | File | Reloaded by |
|---|---|---|
| Settings store | `~/.config/havel-wm/settings.json` | written continuously as settings change |
| Plugins | `~/.config/havel-wm/plugins.json` | `reload_config` |
| Scripts | `~/.config/havel-wm/config.hv` | `reload_config`, or `havel_run` snippets |

`reload_config` refreshes plugins.json AND re-runs config.hv in one shot.
A missing config.hv is a normal state (first boot), not an error. A broken
config.hv re-run restores the previously registered keybindings instead of
leaving the desktop half-configured.

Paths honour `$XDG_CONFIG_HOME` (default `~/.config`).

---

## 1. Declarative scripting: config.hv

config.hv is a Havel script run at boot and re-run by `reload_config`.
Declarative statements are just host-function calls; the idiomatic style
is one statement per line, grouped by concern, no semicolons.

```havel
// ---- appearance ----
gaps(10)                          // tiling gap, px
border_size(2)                    // decoration border, px
animations(true)                  // window open/close animation
settings("background_color", "0.1,0.1,0.15")   // r,g,b floats

// ---- workspaces ----
workspace_count(10)               // 1..10; shrinking rehomes windows
default_layout("master_stack")    // "master" or a custom-layouts name

// ---- windows ----
floating_rule("foot")             // app-id spawns floating
floating_rule("pavucontrol")

// ---- monitors ----
monitor_rule("HEADLESS-1", 0, 720)   // name, x, y — applied live to
                                     // already-running outputs too;
                                     // outputs without a rule auto-place
                                     // side-by-side and keep their position

// ---- keys ----
keybind("^+Return", fn() { spawn("foot") })        // ^ = Ctrl, + = Shift
keybind("#q", fn() { close_window() })             // # = Meta/Super
keybind("!Tab", fn() { workspace_next() })         // ! = Alt
keybind("Meta+w", fn() { workspace(2) })
```

Modifier prefixes accepted by `keybind` (mirrors havel-lang hotkey syntax):

| Prefix | Modifier |
|---|---|
| `^` | Ctrl |
| `+` | Shift |
| `#` | Meta/Super |
| `!` | Alt |

`Meta+X`-style names work equally: `keybind("Meta+Return", ...)`.

### Statements reference

| Call | Effect |
|---|---|
| `gaps(px)` | tiling gap; `0` opts workspaces into tiling |
| `border_size(px)` | decoration border width (runtime theme value) |
| `animations(bool)` | window animation on/off |
| `workspace_count(n)` | 1–10; shrink rehomes windows off removed workspaces |
| `default_layout(name)` | `master` or custom-layouts name (`master-stack`, `horizontal`, `vertical`, `grid`, `monocle`) |
| `floating_rule(app_id)` | windows with this XDG app-id spawn floating |
| `monitor_rule(name, x, y)` | pin an output at a layout position; live-applied |
| `keybind(spec, fn)` | register a hotkey; re-registration refuses duplicates (reload drops script bindings first) |
| `plugin_config(plugin, key, value)` | live plugin setting, same namespace as plugins.json |

### Query functions

```havel
m = get_monitors()
// [{name, x, y, width, height, enabled, primary}, ...]
for mon in m { log("${mon.name} @ ${mon.x},${mon.y}") }

w = get_windows()
// [{id, app_id, title, workspace}, ...]

ws = get_workspace()      // current workspace number
```

### Actions

```havel
spawn("foot")                       // run a command
focus("title-fragment")             // focus window by title match
close_window()
minimize()  maximize()  restore()
move(x, y)  resize(w, h)
set_floating(true)                  // re-tiles on unfloat
set_gamma(1.1)  set_temperature(3500)  set_brightness(0.8)
set_wallpaper("~/Pictures/wall.png")
set_compositing(true)  toggle_compositing()
lock_screen()
notify("summary", "body")
log("message")                      // -> compositor log, [Havel] prefix
zoom("in")  zoom("out")  zoom("reset")  zoom("toggle")
zoom("push_start")  zoom("push_end")    // hold-to-zoom
zoom("mode", "lens")                    // lens | strip | custom | fullscreen
workspace(n)  workspace_next()  workspace_prev()
open_path("/home/me/file.txt")      // xdg-open
reload_config()                     // re-read plugins.json + config.hv
```

### Settings read/write from scripts

`settings(key)` reads, `settings(key, value)` writes (returns `false` when
the value is rejected). Typed keys validate before storing — a bad value
never reaches the live map or the persisted store.

```havel
settings("gamma", "1.2")            // float in (0,10]
settings("brightness", "0.9")       // float in [0,1]
settings("temperature", "4000")     // int in [1000,10000]
settings("animations", "true")      // bool-ish
settings("background_color", "0.09,0.09,0.14")
settings("plugin.workspace_info_bar.height", "32")   // plugin.<name>.<key>
g = settings("gamma")               // read back
```

`settings.json` is the persisted key/value store behind this: written on
every change, re-applied at boot, and `reload_config` restores bindings on
failure rather than persisting a broken state.

---

## 2. Plugins: plugins.json

Copy `plugins.json.example` to `~/.config/havel-wm/plugins.json` and edit.
Every plugin honours `"enabled"`. Colors are `"r,g,b,a"` floats 0–1
(wallpaper solid color omits alpha). Reload with `reload_config`.

| Plugin | Purpose | Notable keys |
|---|---|---|
| `scale` | present-windows overview | `keybinding`, `scaleFactor`, `gridSpacing`, `showWorkspaceStrip`, `highlightColor` |
| `alt_tab` | Alt-Tab switcher | `keybinding`, `thumbnailWidth/Height`, `maxVisibleWindows`, colors |
| `app_launcher` | launcher | `keybinding`, `maxResults`, `searchPaths` (comma-separated) |
| `wallpaper` | background | `mode` (`solid`/slideshow), `color`, `imagePaths` |
| `window_snap` | edge/quarter snapping | `snapThreshold`, per-direction `keybindings` |
| `hot_corners` | corner actions | `topLeft`/`topRight`/`bottomLeft`/`bottomRight` → `overview`, `app_launcher`, `scale`, `none`; `triggerDelay` ms |
| `gamma` | display gamma/night mode | `defaultGamma`, `defaultTemperature`, `nightModeTemperature`, `nightModeSchedule` `"22:00-06:00"` |
| `server_decoration` | CSD/SDD titlebars | `titleBarHeight`, `borderWidth`, `fontSize`, colors, `shadow*`, `buttons` |
| `draw` | screen annotation | `keybinding`, `brushSize`, `brushColor` |
| `fps` | FPS overlay | `position`, `refreshRate` |
| `zoom` | magnifier | `keybinding`, `zoomStep`, `maxZoom`, `minZoom` |
| `workspace_info_bar` | workspace bar | `keybinding`, `barHeight`, colors |
| `notifications` | toasts | `position`, `maxVisible`, `timeout`, colors |
| `custom_layouts` | tiling layouts | `defaultLayout` (`master_stack`/`horizontal`/`vertical`/`grid`/`monocle`), `masterRatio`, `gaps` |
| `overview` | workspace overview | `keybinding`, `workspaceCount`, `thumbnailScale` |

Per-plugin settings are reachable from scripts and IPC under the
`plugin.<name>.<key>` settings namespace:

```havel
settings("plugin.workspace_info_bar.height", "30")
```

---

## 3. IPC

The compositor listens on `$XDG_RUNTIME_DIR/havel-wm.sock` (JSON-RPC,
newline-delimited). Build the interactive interpreter with
`cmake --build build --target havel-repl`; it connects to the socket and
prints each `havel_eval` result. `havel_eval` evaluates an expression and
returns the serialized value, `havel_run` executes statements.

```sh
# everything config.hv can do, live from a shell:
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"havel_eval","params":{"source":"return get_monitors()"}}' \
  | socat - UNIX-CONNECT:$XDG_RUNTIME_DIR/havel-wm.sock
```

Command groups (59 registered):

- **query** — `ping`, `get_version`, `get_stats`, `get_config`, `get_outputs`, `get_workspaces`, `get_workspace`, `get_window`, `get_windows_by_app`, `get_keybindings`, `get_plugins`, `get_display_settings`, `get_compositing`, `get_last_empty_workspace`, `is_screen_locked`, `debug_info`
- **windows** — `move_to_workspace`, `move_window_relative`, `set_window_always_on_top`, `set_window_fullscreen`, `set_window_opacity`, `zoom`, `scroll_pointer`, `set_cursor_mode`
- **display** — `set_gamma`, `set_temperature`, `set_brightness`, `set_wallpaper`, `set_wallpaper_slideshow`
- **workspaces** — `switch_to_workspace_named`, `switch_to_last_empty_workspace`, `set_workspace_name`, `set_workspace_tag`, `set_workspace_hidden`, `workspace_next`, `workspace_prev`
- **settings/scripts** — `settings`, `reload_config`, `havel_eval`, `havel_run`, `subscribe`/`unsubscribe`
- **files** — `open_path`, `file_list`, `file_info`, `file_copy`, `file_move`, `file_rename`, `file_delete`, `mkdir` (all paths confined to `$HOME`/`/tmp`)
- **notifications** — `notify`, `close_notification`
- **session** — `lock_screen`, `unlock_screen`, `set_idle_lock`, `set_compositing`, `toggle_compositing`, `plugin_command`, `quit`

---

## 4. Havel script style

Language rules that matter for config files (the compiler rejects the rest):

```havel
x = 10                  // python-style declaration, no let/const
name = "havel"          // string interpolation with ${...}: "hi ${name}"
fn add(a, b) { a + b }  // implicit return; explicit return also works
class Point {
    fn init(x, y) {
        @x = x
        @y = y         // @ = this (ruby-style)
    }
}
p = Point(1, 2)         // colon-free class call
if x > 5 { ... }        // && || ! for logic — not and/or
// comments like this    — not #
[1, 2, 3]               // arrays; {a: 1} objects; {1, 2} sets
```

Common Havel traps for config authors:

- no `f"{...}"` strings — use `"${var}"` interpolation
- no `parseInt` — use `int()` / `num()`
- statement-position host calls discard values; wrap in `return` when the
  REPL should print them
- string concatenation with `+` works on strings, but prefer interpolation
- postfix chains after a call are unreliable (`fn()[0]` returns the whole
  array, `fn()[0].field` the same) — bind first, then index:
  `m = get_monitors()` → `m[0].name` works; a live repro exists against
  the parser in havel-lang

Full language docs: the havel-lang repo (`/host/havel`), `modules/std/`
for the standard library.

---

## 5. Current shipped defaults

What this repo boots with out of the box (no user files present):

- 10 workspaces, master layout, gaps/border/animations per settings store
- background color `0.1,0.1,0.15` (25,25,38 in 8-bit), solid wallpaper
- plugins.json defaults = `plugins.json.example`: scale `Meta+S`,
  launcher `Meta+D`, overview `Meta+W`, alt-tab `Alt+Tab`, snap
  `Meta+Arrows`, zoom `Meta+Ctrl+Z`, draw `Meta+Shift+D`,
  night-mode 22:00–06:00
- settings.json starts nearly empty; the live map fills as you change
  things (gamma etc. shown above are examples, not pre-seeded)
- config.hv is optional; absent means defaults only
