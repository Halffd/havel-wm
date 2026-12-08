# Scripting gaps — Havel host functions still missing

> NOTE: the items below are **band-aids on the current API shape**.
> The redesign charter (docs/REDESIGN.md) supersedes the naming: the
> dotted module surface (`window.moveToDesktop`, `mouse.warp`,
> `display.getMonitors`, ...) replaces the snake_case functions listed
> here. The work items remain useful as a capability inventory; the
> names follow docs/REDESIGN.md when implemented there.

Derived from the CONFIG.md verification pass. **2026-12-05: batches 1+2 landed; 2026-12-07: batch 3
(window_at, window_geometry, begin_drag, close_notification)
landed** — window ops by id (`move_to_workspace`, `set_window_opacity`,
`set_window_fullscreen`, `set_window_always_on_top`), input injection
(`warp_cursor`, `click_pointer`, `scroll_pointer`, `pointer_position`),
per-output display (`set_output_gamma/brightness/temperature`) and
session queries (`unlock_screen`, `is_screen_locked`, `set_idle_lock`,
`get_stats`). Batch 2: workspace metadata and switching
(`get_workspaces`, `set_workspace_name/tag/hidden`,
`switch_to_workspace_named`, `switch_to_last_empty_workspace`,
`move_window_relative`) and introspection (`get_version`,
`get_compositing`, `get_display_settings`, `get_keybindings`). All
verified live; harness 108 passed (the OpenGL smoke remains
environment-blocked: no DRM render node here). Also verified and added
to the doc traps: `x.toString()` on int/bool is `nil` — `str(x)` or
`"${x}"` instead. every capability the
compositor already has (C bridge function, IPC command, or C++-only
path) that a config.hv script cannot reach today. Ordering is by
expected script-author value; each entry names the existing native
piece so the implementation is a thin `hf_*` wrapper.

Legend: **native** = bridge function or C++ path that already works and
only needs a host-function wrapper; **new** = compositor work needed
too.

## Window operations

- [x] `move_to_workspace(id, ws)` — **native**:
      `WindowManager` action → `reparentViewWorkspace`
      (`havel_wlr_reparent_view_workspace`). IPC twin exists
      (`move_to_workspace`).
- [x] `set_window_opacity(id, alpha)` — **native**:
      `havel_wlr_set_view_opacity` (Server::setViewOpacity). IPC twin
      exists. Verified working for XDG and X windows.
- [x] `set_window_fullscreen(id, on)` — **native**:
      `havel_wlr_set_view_fullscreen` (CoreWindowManager::fullscreen-
      Window, verified: `_NET_WM_STATE_FULLSCREEN` lands).
- [x] `set_window_always_on_top(id, on)` — **native**: IPC verified
      (model flag flips). Note: it is model-level only today — the flag
      survives, but no re-raise keeps the window above newly mapped
      windows; that keep-on-top behavior is **new** work when scripted.
- [x] `window_at(x, y)` → id — **native**: `wlr_scene_node_at` hit test
      already used for click-to-focus (`seat_surface_at`); returns the
      view, so the id is one lookup away.
- [x] `window_geometry(id)` → {x, y, w, h} — **native** (also fixed
      windowGeometryById to read getViewScreenGeometry: it used
      getViewGeometry, the MODEL rect, which never hears about
      compositor-side moves — a script drag moved the node to (850,560)
      while the read stayed at (300,200); observed live):
      `havel_wlr_get_view_geometry` (already the source for
      get_window).
- [x] `move_window_relative(id, dx, dy)` — **native**: geometry read +
      move. IPC twin exists.

## Input

- [x] `warp_cursor(x, y)` — **native**: `havel_wlr_warp_pointer`
      (IPC twin verified: decorations and focus react).
- [x] `click_pointer(button, pressed)` — **native**:
      `havel_wlr_click_pointer` (full plugin dispatch chain runs).
- [ ] `inject_key(keycode)` — already exposed as `io.injectKey`; also
      add `inject_key_combo("ctrl+shift+s")` sugar that maps names →
      evdev codes (the mapping table already exists in keybind's spec
      parser).
- [x] `pointer_position()` → {x, y} — **native**:
      `havel_wlr_get_pointer` / `Server::cursorX/Y`.
- [x] `begin_drag(id, mode)` — **native**:
      `havel_wlr_begin_view_drag` (compositor-driven move/resize used
      by decorations).
- [x] `scroll_pointer(direction, amount)` — **native**:
      `havel_wlr_scroll_pointer` (IPC twin exists).

## Screenshots and capture

- [ ] `screenshot(output?)` → path — **native**: the IPC `screenshot`
      command shells to grim and is async (returns `result_file`; the
      path arrives later in
      `$XDG_RUNTIME_DIR/havel-screenshot-result.json`, currently
      `~/screenshot.png` fixed). A wrapper should poll that file and
      return the path; a `path` parameter to override the fixed
      destination would be a small native addition.
- [ ] `window_screenshot(id)` → path — **native**:
      `havel_wlr_capture_view_pixels` / `capture_view_texture`
      (thumbnail pipeline proves both work for XDG and X windows);
      needs a PNG encode + temp-file step.
- [ ] `region_screenshot(x, y, w, h)` — **new**: crop on top of the
      output capture (no crop path exists yet).

## Outputs

- [x] `set_output_gamma(index, gamma)` / `set_output_brightness` /
      `set_output_temperature` — **native**: the `*_for_output` bridge
      variants exist (`havel_wlr_set_gamma_for_output` etc.) and are
      currently unreachable from any layer.
- [ ] `place_output(name, x, y)` — **native**:
      `havel_wlr_place_output` (live placement verified). `monitor_rule`
      covers the rule form; a direct per-call form is still useful for
      transient layouts. Optionally `remove_monitor_rule(name)` —
      **new** (rules are add-only today).
- [ ] `set_output_scale(index, scale)` — **new**: wlroots supports it;
      the old `set_output_scale` IPC was removed in the honesty pass
      and nothing replaced it.
- [ ] `enumerate `get_outputs` as a host fn — **native**: same data the
      IPC `get_outputs` command returns (per-output name, geometry,
      primary); `get_monitors` already covers most of it, but the IPC
      form carries the scale/refresh fields.

## Workspaces

- [x] `set_workspace_name(ws, name)` / `set_workspace_tag(ws, tag)` /
      `set_workspace_hidden(ws, on)` — **native**: IPC twins exist and
      are verified (`get_workspaces` reflects name/tag/hidden).
- [x] `switch_to_workspace_named(name)` — **native**: IPC twin exists
      (error message "No workspace matching..." verified).
- [x] `switch_to_last_empty_workspace()` — **native**: IPC twin exists
      (returns the workspace id).
- [ ] `get_workspaces()` → full list (id, name, tag, hidden,
      window_count, windows[]) — **native**: same source as the IPC
      command; `get_workspace()` only returns the active id today.

## Session and notifications

- [x] `unlock_screen()` — **native**: IPC twin exists; lock_screen has
      a host fn but unlock does not (a locked script session cannot
      unlock itself).
- [x] `close_notification(id)` — **native**: IPC twin exists.
- [x] `set_idle_lock(seconds)` — **native**: IPC twin exists.
- [ ] `notification_count()` / live notification list — **new**: the
      NotificationsPlugin tracks toasts internally; no query exists.

## Events (the biggest gap)

- [ ] `on_window(cb)` / `on_workspace(cb)` / `on(key, cb)` — **new**:
      the IPC `subscribe` stream already carries WindowCreated,
      WindowDestroyed, WindowFocused, WindowTitleChanged, WindowMoved,
      WindowResized, WorkspaceChanged; Havel has goroutines/channels
      (modules/std/coroutine.hv), so the natural shape is a host fn
      that pushes each event into a channel the script reads from.
      Until this exists, scripts cannot react to anything.
- [ ] `subscribe` parity check: the IPC event stream has no
      WorkspaceName/Tag/Hidden or notification events — add them when
      the scripting bridge lands.

## Introspection

- [x] `get_stats()` → {uptime_ms, windows, fps, ...} — **native**: IPC
      twin exists.
- [x] `get_version()` → {name, version, wlroots} — **native**: IPC twin
      exists.
- [x] `get_keybindings()` → list — **native**: IPC twin exists (used by
      the verification suite).
- [ ] `get_plugins()` → list — **native**: IPC twin exists.
- [ ] `is_screen_locked()` → bool — **native**: IPC twin exists
      (lock_screen has a host fn; its query does not).
- [x] `get_compositing()` → bool — **native**: IPC twin exists
      (`toggle_compositing` has a host fn; the query does not).
- [x] `get_display_settings()` → {brightness, gamma, temperature} —
      **native**: IPC twin exists.

## Files

- [ ] `file_list(path)` / `file_info(path)` — **native**: IPC twins
      exist (hidden flag, is_directory, mime type included). Havel's
      stdlib has its own file APIs (`modules/std/fsuv.hv`), but those
      run with the script process's full permissions — the IPC twins
      additionally enforce the compositor's `$HOME`/`/tmp` confinement,
      which is the point of routing through them.
- [ ] `file_copy` / `file_move` / `file_rename` / `file_delete` /
      `file_mkdir` — **native**: IPC twins exist and are verified.

## Session control

- [ ] `quit()` — **native**: IPC twin exists (`havel_wlr_quit`).
      Deliberate last: a script typo shutting the compositor down is
      the worst-case failure mode, so gate it (e.g. require an explicit
      `allow_quit(true)` first) when it gets a host fn.

## Verified non-gaps (reachable today)

For completeness: `spawn`, `focus`, `close_window`, `minimize`,
`maximize`, `restore`, `move`, `resize`, `set_floating`, `set_gamma`,
`set_temperature`, `set_brightness`, `set_wallpaper`,
`set_compositing`/`toggle_compositing`, `lock_screen`, `notify`, `log`,
`zoom` (all verbs + output index), `workspace(n)`/`workspace_next`/
`workspace_prev`, `open_path`, `reload_config`, `gaps`, `border_size`,
`animations`, `workspace_count`, `default_layout`, `floating_rule`,
`monitor_rule`, `keybind`, `plugin_config`, `settings`,
`get_monitors`, `get_windows`, `get_workspace`, `io.injectKey`,
`cursor_mode`.
