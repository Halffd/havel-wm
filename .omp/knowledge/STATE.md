# Current state

Updated: 2026-12-16 (Phase One native acceptance; pointer visual proof pending)
Branch: `master` (tracks `origin/master`)
HEAD: `661baea` - fix(server): own screen lock lifetime
Last runtime verification: working tree after `ec0d3eb0b4` - XWayland 10/10;
committed-size restore fixed; workspace/state transitions passed; abrupt SIGKILL
removes the client and restores focus to the surviving dialog without assertions.
Scroll protocol trace confirms wheel and frame delivery; visual scroll acceptance
is INCONCLUSIVE after repeated startup/IPC timeouts.
Repository: `/mnt/nfs-repos/havel/havel-wm`

## Ground truth

- This repository is `havel-wm`, not the Havel monorepo. The real build is
  CMake; `./build.sh` is a thin `cmake -B build` wrapper. See
  `.omp/knowledge/BUILD.md`.
- Root `AGENTS.md` contains stale Havel-monorepo build and `src/havel-lang/`
  instructions. It is preserved, not followed for havel-wm. See `BUGS.md`.
- `ctest --test-dir build -N` reported **0 tests** on 2026-12-12. Do not claim a
  ctest suite pass. The README's test entry points are `bash tests/run_tests.sh`
  and the unit binaries under `build/`.
- The working tree contains user-owned uncommitted work. Do not revert or
  overwrite it.

## Uncommitted work (observed 2026-12-13, user-owned)

`git diff --stat`: 3 source/build files changed, 94 insertions(+), 1 deletion(-).

Modified:

- `CMakeLists.txt` - Havel runtime backport patch, module build-id and plugin
  path/link changes.
- `src/wm/core/Server.cpp` - 5 added lines.
- `src/wm/havel/HavelHost.cpp` - 39 added lines.

Untracked (selected):

- `docs/UI.md`
- `bug.png`, `screenshot.png`, `wm-log`
- `tests/runtime/__pycache__/` and generated wlr-data-control protocol files.

The knowledge base itself is tracked in `3bbaaf8`; `.omp/knowledge/` remains
the place to update state, decisions and session summaries.

The previous uncommitted `bridge.cpp` / `HavelHost.hpp` / `Server.hpp` work and
the `HavelCapiStringLifetime.patch` -> `HavelRuntimeBackports.patch` change were
committed in `df3ea6b` while this knowledge base was being verified. The hook's
session summary `sessions/2026-12-12-01a252aa-*.md` captured that work session.

## Active work

- Phase Zero recovery map `docs/ARCHITECTURE_MAP.md` was approved by the owner
  on 2026-12-14. Active scope remains Phase One native stability only.
- XWayland programmatic activation, keyboard press/release and resized-buffer
  rendering are fixed and verified. Decoration teardown passed without a code
  change. Two-output startup/geometry also passed. xdg-decoration-v1 and the
  KDE default now prevent duplicate CSD/SSD titlebars in `foot` and `nemo`.
  Virtual XKB modifiers now reach native and X clients: Firefox Ctrl+T opens a
  new tab and exits 0, and the X regression reports ControlMask. Native commits
  now synchronize model geometry; maximize/restore no longer requests 0x0.
  Workspace/state transitions, mpv playback and Zenity dialog also passed.
  Abrupt client destruction now restores focus to a mapped survivor.
  Injected wheel events reach `wl_pointer` and complete a frame, but the browser
  does not visually scroll and the minimal callback probe was blocked by timeouts.
  Do not call pointer acceptance complete until that probe passes.
  Runtime/API/plugin architectural migrations remain paused.
- `df3ea6b` integrated the existing VM Scheduler/ExecutionEngine and persistent
  hotkey callbacks. `ce5ff96` added a partial 14-primitive `wm.*` adapter for the
  dual-backend `modules/app/window.hv`; this is not a completed Window migration.
- The uncommitted `CMakeLists.txt`, `Server.cpp`, and `HavelHost.cpp` module
  loading changes were independently verified by `module-load-proof` on
  2026-12-14: default and override builds passed, module imports resolved, and
  the listed unit binaries passed. See `.omp/knowledge/verification/`.

## Next proof required

1. Complete a minimal Wayland pointer callback probe before claiming scroll
   acceptance, then continue real-DRM output, hotplug, scanout and cursor checks.
2. Keep Phase One compositor stability ahead of further adapter expansion.
3. Preserve the independent module-load verification record; rerun its focused
   checks after any later module-loading changes.
4. Run real Wayland/DRM and application interaction acceptance tests where
   available; historical headless harness totals are not current daily-driver proof.

## Knowledge base

The shared knowledge base was added on 2026-12-12:

- `.omp/AGENTS.md`, `.omp/RULES.md`, `.omp/skills/project-knowledge/`
- `.omp/hooks/pre/kb.ts` - bootstrap injection, journal, handoff, conflict checks
- `.omp/scripts/kb.mjs` + `kb-core.mjs` - CLI and shared implementation
- `.omp/knowledge/` - state, decisions, bugs, tasks, sessions, handoff

Cross-session verification (2026-12-13):

- PASS: separate OMP sessions A recorded a decision, B retrieved it and recorded
  an update, C saw B's update. Evidence:
  `.omp/knowledge/verification/2026-12-13-cross-session.md` and `evidence/`.
- PASS: 20 concurrent claims for one file produced exactly one winner.
- PASS: a hard conflict blocked a real OMP `edit` tool call and left the file
  unchanged. Fixed two integration bugs found while testing: hashline
  `@@:open` payloads were not parsed, and the hook passed `sessionId` where
  conflict code read `session`.
- PASS: after the knowledge base was committed, a new OMP session loaded the
  committed state from its injected brief with no tool calls and could quote
  `Last verified commit: 3bbaaf8`.
- Shutdown journal/handoff/index writes moved to `agent_end`; the 2s
  `session_shutdown` handler now only fires a non-awaited ownership release.
- Still unverified: subagent warning-only behavior and interactive TUI `/exit`
  handoff. OMP startup on this host can exceed two minutes; D3/D4 test attempts
  aborted before the model ran and are recorded as failures, not passes.

