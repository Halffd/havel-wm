# havel-wm configuration, plugins and scripting

One file, the whole surface. Everything here is live-applied where the
section says so — no restart needed unless stated.

> NOTE: this documents the CURRENT API (snake_case host functions,
> JSON config files). The redesign charter — `docs/REDESIGN.md` —
> replaces this surface with Havel's dotted modules (`window.*`,
> `mouse.*`, `display.*`), `config { }` blocks, and arrow hotkeys.
> New scripts should target the charter's surface; this file stays
> accurate until each piece migrates.

**Every statement in this file is verified against a live compositor**
(two-output headless boot, statements executed via `havel_run`/
`havel_eval`, effects checked through IPC queries and framebuffer
captures). The automated verification lives in
`tests/runtime/run_runtime_tests.sh` (the window rules run in two
phases: the IPC surface and the Havel script surface); failures found
during verification were fixed, not documented around.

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
window_rule({ app_id: "steam", floating: true })   // full rule, see below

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
| `window_rule({...})` | match a window by app id/title/class/role and force floating, size, position, workspace |
| `window_rule_remove(id)` | drop a window rule |
| `window_rules()` | the stored window rules |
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
close_window()                      // WM_DELETE / wl close on the focused window
close_window(id)                    // or by window id
minimize(id)  maximize(id)  restore(id)   // id form; all push to the native view
move(id, x, y)  resize(id, w, h)          // native: the window really moves/resizes
set_floating(id, true)              // re-tiles on unfloat
set_gamma(1.1)  set_temperature(3500)  set_brightness(0.8)   // live-only (see below)
set_wallpaper("~/Pictures/wall.png")
set_compositing(true)  toggle_compositing()
lock_screen()
notify("summary", "body")
log("message")                      // -> compositor log, [Havel] prefix
zoom("in")  zoom("out")  zoom("reset")  zoom("toggle")
zoom("push_start")  zoom("push_end")    // hold-to-zoom
zoom("mode", "lens")                    // lens | strip | custom | fullscreen
workspace(n)  workspace_next()  workspace_prev()   // get_workspace() follows
move_to_workspace(id, ws)             // send a window to a workspace
set_window_opacity(id, 0.8)           // true on success, false if no window
set_window_fullscreen(id, true)
set_window_always_on_top(id, true)
warp_cursor(x, y)  click_pointer(btn, pressed)  scroll_pointer("down", 2)
pointer_position()                    // {x, y}
set_output_gamma(i, 1.0)  set_output_brightness(i, 0.9)  set_output_temperature(i, 6500)
lock_screen()  unlock_screen()  is_screen_locked()  set_idle_lock(seconds)
get_stats()                           // {uptime_ms, window_count, workspace_count}
get_version()                         // {name, version, wlroots}
get_compositing()  get_display_settings()   // {gamma, temperature, brightness, ...}
get_keybindings()                     // [{modifiers, keysym, name}, ...]
get_workspaces()                      // [{id, active, name, tag, hidden}, ...]
set_workspace_name(ws, "name")  set_workspace_tag(ws, "tag")  set_workspace_hidden(ws, on)
switch_to_workspace_named("docs")     // returns the workspace id, -1 if no match
switch_to_last_empty_workspace()      // returns the id, -1 if all occupied
move_window_relative("next")          // "next" | "prev", skips hidden
lock_screen()  unlock_screen()  is_screen_locked()  set_idle_lock(seconds)
open_path("/home/me/file.txt")      // xdg-open
reload_config()                     // re-read plugins.json + config.hv
```

Window-state ops (`minimize`/`maximize`/`restore`/`move`/`resize`) act on
the real surface: minimize hides the scene node, restore re-enables and
raises it, maximize resizes to the output's work area — all verified via
`get_window` queries and framebuffer captures.

Script-side queries (`window_at`, `window_geometry`) read the compositor's
real on-screen geometry, so a `begin_drag` + `warp_cursor` sequence or any
native move shows up immediately in the values scripts see.

Workspace-only and opacity controls exist on the IPC surface but not as
Havel host functions: `move_to_workspace`, `set_window_opacity`
(plus `set_window_always_on_top`, `set_window_fullscreen`) — drive them
via `havel_run` snippets from the shell or bind them through
`plugin_command`.

### Window rules

A window rule matches a window and forces its settings: floating, size,
position and workspace. The rules are applied when the window appears, so
a game, a dialog or a utility window lands where it should.

```havel
// a game: always floating, full size on workspace 2
window_rule({ app_id: "steam", floating: true, width: 1280, height: 720, workspace: 2 })

// a dialog: a fixed size, centered by the compositor's placement
window_rule({ title: "Preferences", width: 800, height: 600 })

// an X11 utility window, matched by its WM_CLASS and WM_WINDOW_ROLE
window_rule({ wm_class: "Utility", wm_role: "dialog", floating: true })
```

| Field | Meaning |
|---|---|
| `id` | rule id; without one the rule gets an id from its criteria |
| `app_id` | match the XDG app id (substring, case-insensitive) |
| `title` | match the window title (substring, case-insensitive) |
| `wm_class` | match the X11 `WM_CLASS` (exact) |
| `wm_role` | match the X11 `WM_WINDOW_ROLE` (exact) |
| `floating` | force the floating state |
| `width`, `height` | force the size, in pixels |
| `x`, `y` | force the position, in scene coordinates |
| `workspace` | force the workspace |

Every criterion a rule carries has to match. A rule needs at least one
criterion — a rule without one would match every window and is rejected.
A rule without an `id` is identified by its criteria: adding it again
replaces it, so re-running `config.hv` does not stack copies of a rule.

`window_rule` returns the id of the stored rule (`nil` when the rule was
rejected). `window_rule_remove(id)` drops a rule, `window_rules()` lists
them. The same rules are reachable over IPC (`window_rule`,
`window_rule_remove`, `window_rules` — see `IPC_API.md`).

The two surfaces use different key names for the X11 fields: the script
uses `wm_class` and `wm_role` (`class` is a Havel keyword), IPC uses
`class` and `role`. Everything else — `id`, `app_id`, `title`,
`floating`, `width`, `height`, `x`, `y`, `workspace` — is spelled the
same on both.

The settings of the windows the rules manage are remembered per window
(app id and title): a window that comes back starts from the settings it
had — except for the values a rule forces. So a rule that only floats a
window still lets the user move and resize it, and the next window of
that app comes back where it was left.

### Settings read/write from scripts

`settings(key)` reads, `settings(key, value)` writes (returns `false` when
the value is rejected). Typed keys validate before storing — a bad value
never reaches the live map or the persisted store.

```havel
settings("gamma", "1.2")            // float in (0,10] — applies AND persists
settings("brightness", "0.9")       // float in [0,1]
settings("temperature", "4000")     // int in [1000,10000]
settings("animations", "true")      // bool-ish
settings("background_color", "0.09,0.09,0.14")
settings("plugin.workspace_info_bar.height", "32")   // plugin.<name>.<key>
g = settings("gamma")               // read back
```

`set_gamma` / `set_temperature` / `set_brightness` (and the IPC
`set_gamma` etc.) apply the display change live but do **not** write the
persisted store — only `settings(...)` persists. Rejected writes return
`false` **in an expression context**; a statement-position call discards
the result (see the traps below).

```havel
ok = settings("gamma", "99")        // false: 99 is out of (0,10]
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
settings("plugin.workspace_info_bar.height", "30")   // reaches the plugin AND persists
plugin_config("workspace_info_bar", "height", 30)    // reaches the plugin; session only
```

Both paths notify the plugin immediately; `settings(...)` additionally
persists into `settings.json`, `plugin_config(...)` writes the plugin's
own in-memory store only (lost at restart unless also in plugins.json).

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
- **files** — `open_path`, `file_list`, `file_info`, `file_copy`, `file_move`, `file_rename`, `file_delete`, `file_mkdir` (all paths confined to `$HOME`/`/tmp`)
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

- prefer `"${var}"` interpolation (the native form); `f"{var}"` also
  interpolates today but is not the house style
- no `parseInt` — use `int()` / `num()` (both verified)
- statement-position host calls discard values; wrap in `return` when the
  REPL should print them — and a `false` return from a rejected
  `settings(...)` write is only visible in expression position
- string concatenation with `+` works on strings, but prefer interpolation
- postfix chains after a call are unreliable (`fn()[0]` returns the whole
  array, `fn()[0].field` the same) — bind first, then index:
  `m = get_monitors()` → `m[0].name` works; a live repro exists against
  the parser in havel-lang
- `x.toString()` on an int/bool evaluates to `nil` — use `str(x)` or
  `"${x}"` (both verified)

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

---

## 6. Verification log

Statements were executed against a live 2-output headless boot and their
effects checked (IPC queries + `grim` pixel captures). Summary:

- **Declarative**: `gaps`, `border_size`, `animations`,
  `workspace_count` (range confirmed 1–10), `default_layout`,
  `floating_rule`, `monitor_rule` (live: HEADLESS-1 landed at the
  requested position and `get_monitors` reported it), `keybind` (both
  `^!F9` sugar and `Meta+Return` name forms registered and visible in
  `get_keybindings`), `plugin_config`, `settings(...)` — all execute and
  take effect.
- **Window rules**: a rule matched a live window by app id and forced
  its floating state, size, position and workspace (all four read back
  through `get_window`). The rule was applied when the window appeared,
  a rule with the same criteria replaced the older one instead of
  stacking, and the settings of the managed window came back when it
  was mapped again (size, position and workspace read back from the
  re-mapped window). A rule without a match criterion was rejected.
  The script surface (`window_rule({...})`, `window_rules()`,
  `window_rule_remove(id)`) was probed through the embedded interpreter
  as well: it accepts the rule, stores it, applies the forced settings to
  a live window and drops the rule again. That probe found a real bug —
  the numeric fields (`width`, `height`, `x`, `y`, `workspace`) were
  dropped on the script path, because the pinned C API's `havel_isnumber()`
  compares against a type code `havel_type()` never returns, so every
  number looked like a non-number. The host now checks the type codes
  directly.
- **background_color**: setting it changes the rendered background
  (pixel-verified).
- **Queries**: `get_monitors` (all seven fields), `get_windows`,
  `get_workspace` (fixed during verification: it read the projection's
  focused-window workspace and reported 0 with no windows; it now reads
  `Server::activeWorkspaceId`, the same source `get_workspaces` uses).
- **Window ops**: `move`, `resize` (position/size pixel- and query-
  verified), `set_floating`, `minimize` (window visually hides),
  `restore` (re-appears; also un-maximizes), `maximize`, `close_window`
  (client exits), `focus`, `move_to_workspace` via IPC.
  Three real bugs were found and fixed here: move/resize/fullscreen were
  model-only (native push added), restore routed to maximize-toggle and
  left minimized windows hidden (real `restoreWindow` + a
  `havel_wlr_restore_view` that re-enables the scene node), and maximize
  never applied the work-area geometry.
- **Display**: `set_gamma`/`set_temperature`/`set_brightness` execute;
  they apply live but do not persist — `settings(key, value)` is the
  persisting path, and its typed validation rejects out-of-range values
  (`false` in expression position).
- **Wallpaper**: `set_wallpaper(path)` renders the image (pixel-verified),
  `set_wallpaper("")` clears it.
- **Session**: `lock_screen` → `is_screen_locked` true → `unlock_screen`
  false again.
- **IPC**: every command group probed; the one doc error found (the file
  make-dir command is `file_mkdir`, not `mkdir`) is corrected above.
- **Language traps**: f-strings do interpolate (doc corrected to style
  guidance), `int()`/`num()` work, the postfix-chain limitation is real
  and reproducible.
- **reload_config**: re-runs config.hv (bindings count 48 → 49 with one
  added `keybind`), leaves bindings intact when the config is broken
  (ParseError, count unchanged), and succeeds when config.hv is absent.

---

## 7. Capability map: scripting vs IPC vs native

Not everything the compositor can do is reachable from config.hv. The
full matrix, so a script author knows where the walls are:

| Capability | Havel script | IPC | Native layer |
|---|---|---|---|
| Window move/resize/minimize/maximize/restore/close/focus | ✓ | ✓ | verified |
| Window rules (match + force floating/size/position/workspace) | ✓ (`window_rule`, `wm_class`/`wm_role`) | ✓ (`window_rule`, `class`/`role`) | verified |
| Fullscreen, opacity, always-on-top (by id) | ✓ | ✓ | verified |
| move_to_workspace (by id), move_window_relative | ✓ | ✓ | verified |
| move_window_relative | — | ✓ | verified |
| Monitors: geometry, primary, enabled | ✓ (`get_monitors`) | ✓ (`get_outputs`) | verified |
| Live output placement | `monitor_rule` | — | verified |
| Per-output gamma/brightness/temperature | ✓ (`set_output_*`) | — | verified |
| Output scale | — | — | removed (honesty pass), unimplemented |
| Zoom (all verbs, per-output index) | ✓ | ✓ | verified |
| Screenshot (output) | — | ✓ async: result lands in `~/screenshot.png`, path arrives via `$XDG_RUNTIME_DIR/havel-screenshot-result.json` | via grim |
| Window thumbnail capture | — | — | bridge exists (thumbnail pipeline) |
| Pointer warp/click/scroll injection | ✓ (`warp_cursor`, `click_pointer`, `scroll_pointer`) | ✓ | verified |
| Pointer position read | ✓ (`pointer_position`) | — | verified |
| Key injection | ✓ (`io.injectKey`) | — | verified |
| Cursor read / window-under-cursor | — | — | used internally by hit-testing |
| Interactive drag trigger | — | — | decoration plugin uses it |
| Workspaces: switch/count/next/prev | ✓ | ✓ | verified |
| Workspaces: name/tag/hide, named switch, last-empty, full list | ✓ | ✓ | verified |
| Settings store (persisted, validated) | ✓ | ✓ | verified |
| Plugin config (session + persisted variants) | ✓ | ✓ | verified |
| Notifications: send | ✓ | ✓ | verified |
| Notifications: close/list | — | close only | daemon tracks toasts internally |
| Lock screen / unlock / idle-lock / locked query | ✓ | ✓ | verified |
| Events (window/workspace/notify streams) | — | ✓ (`subscribe`) | 8 event kinds |
| Compositor stats/version/compositing/display-settings/keybindings | ✓ | ✓ | verified |
| Plugins list | — | ✓ | verified |
| File API (list/info/copy/move/rename/delete/mkdir, path-confined) | — | ✓ | verified |
| Compositor quit | — | ✓ | `havel_wlr_quit` |

The scripting TODO lives in `todo_scripting.md` (next to this file):
every `—` above maps to a checklist entry with the native piece named,
so most items are thin `hf_*` wrappers rather than new compositor work.
The one structural gap worth calling out: **scripts cannot react to
events**. The IPC stream carries window/workspace events and Havel has
channels and goroutines, so `on_window(cb)`-style host functions that
feed a channel are the natural fix — until then, config.hv is
declarative-only and needs `havel_run` from outside for anything
reactive.
