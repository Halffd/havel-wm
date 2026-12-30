# Tasks and file ownership

Generated from `.omp/knowledge/tasks.json` by `node .omp/scripts/kb.mjs render`.
Updated: 2026-12-18T21:44:44.416Z

Statuses: `active` (claimed, fresh), `blocked`, `open` (released), `done`, `stale`.
A live claim older than the TTL is ignored by conflict checks and can be reclaimed.

## Active

_None._

## Blocked

| Task | Owner | Reason |
|---|---|---|
| lifecycle-resize | omp-01a17202 | blocked: BLOCKED: verifying the 4px resize shortfall requires a bootable headless compositor. Every direct boot attempt aborts with a pre-existing ASAN heap-buffer-overflow inside the language VM (VM::getServiceRegistry / VMApi::VMApi / registerDefaultHostFunctions, VM ctor) unrelated to the resize path and to any file I edited; it reproduces with an empty config too. The acceptance harness boots the same binary fine (160 PASS in run 2), so the abort is specific to the isolated-HOME boot path. Cause of the 4px shortfall (window_geometry reports the committed buffer, which the server-side decoration inset shrinks vs the requested toplevel size) is traced but NOT confirmed end-to-end. Recommend investigating via the harness environment, or accepting that window_geometry reports client-buffer geometry by design. |
| window-rule-position | omp-01a17202 | blocked: FIX WRITTEN, UNVERIFIED. src/wm/core/Server.cpp applyWindowRules +11 lines: window->setGeometry(x,y,w,h) via m_coreWindowManager.getWindow(view) so the core model the probe reads (ipcGetWindow -> Window::geometry()) sees the rule's forced position. Root cause proven by source: the rule path wrote only View::setGeom + scene node. Verification blocked: every havel-wm rebuild now links /host/havel/build-debug/{runtime,compiler,core}.a whose VM class layout drifted from the live headers, so the VM aborts with heap-buffer-overflow in VM::getServiceRegistry before config load. The 13:05 binary that passed acceptance run 2 (160 checks) was linked against the since-deleted hand-merged libhavel_lang.a. Verify by: (1) rebuild monorepo language archives from current headers OR restore a matching libhavel_lang.a, (2) cmake --build build --target havel-wm, (3) bash tests/runtime/run_runtime_tests.sh capturing rc, (4) assert phase 7d 'the rule forces the position' PASS and 7e PASS. |
| ws3-visibility | omp-01a17202 | blocked: FIX WRITTEN, COMPILES, UNVERIFIED. src/shell/IPCServer.cpp handleGetWindows now reports {"visible": workspace==getCurrentWorkspace() && !Minimized}; tests/runtime/run_runtime_tests.sh ws-3 check switched from 'not minimized' to 'visible' (get_windows has no visibility field, so the old assertion counted a correctly parked window as visible - a projection gap, not a compositor defect). Verification blocked by the same VM header/archive drift as window-rule-position: every havel-wm link now uses /host/havel/build-debug/{runtime,compiler,core}.a whose VM layout predates the live VM.hpp (edited 12-16 08:01); VM::VM aborts with heap-buffer-overflow in getServiceRegistry before config load. Verify after the archives are rebuilt from current headers: boot compositor, spawn window, move_to_workspace 3, workspace 0, assert get_windows shows visible=false for it, then workspace 3 -> visible=true. |

## Closed / released (last 30)

| Task | Status | Files | Summary |
|---|---|---|---|
| xwayland-regression-docs | done | docs/XWAYLAND_CHECKLIST.md, tests/runtime/README.md | Documented verified fixes, focused regression usage, current evidence and real-DRM limits. |
| xwayland-critical-regressions | done | src/wm/plugins/ServerDecorationPlugin.cpp, src/wm/render/OverlayRenderer.cpp, tests/runtime/run_runtime_tests.sh, tests/runtime/xwayland_regression.c, tests/runtime/xwayland_regression.py, wlr_bridge.c | Fixed XWayland activation, keyboard capabilities and frame-done delivery; focused regression 9/9 plus keybinding/window-rule tests and scene graph 11/11 passed. |
| xdg-decoration-native | done | wlr_bridge.c | xdg-decoration-v1 SSD negotiation implemented with initialization-safe first commit handling. foot renders one titlebar and tears down without assertions. |
| xdg-decoration-docs | open | PROTOCOLS.md | released |
| virtual-modifier-docs | open | .omp/knowledge/BUGS.md, docs/XWAYLAND_CHECKLIST.md | released |
| virtual-keyboard-modifiers-tests | open | tests/runtime/xwayland_regression.c, tests/runtime/xwayland_regression.py | released |
| virtual-keyboard-modifiers | open | wlr_bridge.c | released |
| scroll-axis-delivery | open | wlr_bridge.c | released |
| phase-zero-refresh | open | .omp/knowledge/STATE.md, docs/ARCHITECTURE_MAP.md | released |
| phase-one-native-stability | open | .omp/knowledge/STATE.md, docs/ARCHITECTURE_MAP.md | released |
| phase-one-acceptance | open | tests/runtime/ipc_probe.py, tests/runtime/run_runtime_tests.sh | session 01a17202-6c32-7096-882d-a06f548118aa ended; claim released |
| native-acceptance-docs | open | .omp/knowledge/BUGS.md, PROTOCOLS.md | released |
| module-load-proof | open | CMakeLists.txt, src/wm/core/Server.cpp, src/wm/havel/HavelHost.cpp | committed b7849bb and pushed: module search paths + plugin loading + stale-plugin configure check. Default configure verified rc=0, all five module loads proven over havel_eval. |
| kde-decoration-default | open | wlr_bridge.c | released |
| ipc-geometry-fix | open | src/shell/IPCServer.cpp, src/shell/include/shell/IPCServer.hpp | session 01a17202-6c32-7096-882d-a06f548118aa ended; claim released |
| destroy-focus-restoration | open | src/wm/core/Server.cpp | released |
| committed-size-model | open | src/wm/core/Server.cpp, src/wm/core/bridge.cpp, src/wm/include/wm/Server.hpp, src/wm/include/wm/bridge.h, wlr_bridge.c | released |
