# Architecture (verified map)

This file is a short index into the repository's real architecture docs; it
does not replace them. Evidence comes from the checked-out source, not names.

## Layers

| Layer | Location | Notes |
|---|---|---|
| wlroots C ABI seam | `wlr_bridge.c`, `include/` | display, input, shells, outputs |
| Compositor core | `src/wm/core/`, `src/wm/include/wm/` | `Server`, window managers, bridge |
| Scene graph / render | `src/wm/scene/`, `src/wm/render/` | wlroots scene wrappers, overlays, icon loader |
| Built-in plugins | `src/wm/plugins/` | 14-15 plugins; native vs Havel-migratable split decided |
| Overlay UI | `src/wm/overlay/` | Alt-Tab, Overview, App Launcher (C++, no Qt) |
| Havel host | `src/wm/havel/` | embeds the Havel language; `config.hv`, `havel_run` IPC |
| Qt shell apps | `src/shell/` | separate Wayland clients: panel, terminal, file manager, settings, lockscreen, screenshot, text editor, REPL |
| Utilities | `src/utils/` | Logger, Common.h, file/JSON helpers |

The compositor itself never links Qt. Qt is only used by the shell applications.

## Cross-cutting docs

- `docs/ARCHITECTURE_MAP.md` - Phase Zero recovery map, capability inventory,
  signed-off Phase Two decisions. Authoritative for the Havel migration.
- `docs/UI.md` - the two UI layers (compositor overlays vs Qt shell apps).
- `README.md` - user-facing features, build, IPC examples, protocol support.
- `IPC_API.md` - IPC command surface.
- `PROTOCOLS.md` - Wayland protocol support.
- `docs/DEBUG_PATCH.md`, `docs/PORTALS.md`, `docs/REDESIGN.md`,
  `docs/XWAYLAND_CHECKLIST.md`, `docs/CONFIG.md` - topic notes.

## Data flow (compositor, high level)

```
Wayland clients / XWayland
        |
        v
  wlr_bridge.c  <---->  src/wm/core (Server, window managers)
        |                       |
        |                       +--> src/wm/plugins
        v                       |
  wlroots scene  <----  src/wm/scene / src/wm/render (overlays)
        |
        v
   outputs / scan-out / damage
```

Havel scripts do not run the compositor loop. `src/wm/havel/HavelHost` owns a
`HavelState` and registers compositor operations as host functions; scripts run
synchronously on the frame thread (config-style quick operations; a forever
loop hangs the compositor).

## Known architectural direction

The signed-off Phase Two decisions in `docs/ARCHITECTURE_MAP.md` are binding:

- `window.hv` option (a): one API, `wm.*` primitives behind
  `display.isWayland`, flat `window_*` host functions deleted as methods migrate.
- Keep the IPC socket but shrink it to `havel_eval` plus a small debug surface.
- Native-required plugins: anything touching the scene graph, output damage,
  input device lifecycle, or protocols. Havel-migratable list is in the doc.
- `window.hv` stays dual-backend (Wayland + X11 FFI for standalone apps).
- Committed-size flow staged: subscribe to compositor commits, delete the model
  rect after adapter verification.

Do not re-decide these without an explicit owner decision recorded in
`.omp/knowledge/DECISIONS.md`.
