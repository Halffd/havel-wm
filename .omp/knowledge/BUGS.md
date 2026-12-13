# Bugs and blockers

Only include observed problems with evidence. Fix the root cause; do not hide
failures by weakening tests or deleting checks.

## Open

### B-001 - Root `AGENTS.md` is stale Havel-monorepo text

- Evidence: `AGENTS.md` documents `./build.sh [mode] [command]`,
  `build-debug/`, `src/havel-lang/`, `src/core/`, and `src/host/`. This repo's
  `build.sh` is a thin CMake wrapper for `build/`, and those source
  directories do not exist here.
- Impact: agents following it run the wrong commands and look in the wrong
  places.
- Mitigation in place: `.omp/AGENTS.md` and `.omp/RULES.md` explicitly correct
  it; `.omp/knowledge/BUILD.md` has the real commands. The root file is
  preserved because it still carries shared git-safety/evidence/Havel-syntax
  rules.
- Root fix: owner should decide whether to split/replace the root file. Do not
  delete it silently.

### B-002 - No CTest tests registered in the existing `build/` tree

- Evidence (2026-12-12): `ctest --test-dir build -N` -> `Total Tests: 0`.
- Impact: `ctest` is not a valid verification signal for that build tree.
  Unit binaries exist, but they are not registered with CTest.
- Root fix: register the unit tests with `add_test(...)` / `enable_testing()` in
  CMake (or document that CTest is intentionally unused and use the binaries).
  Until then, verification must name the exact binaries/scripts that ran.

### B-003 - OMP global extensions fail to load in this environment

- Evidence: `omp models list` and `omp render-system` print load errors for
  `~/.omp/plugins/node_modules/@gotgenes/pi-permission-system` and
  `pi-web-access`: both import `@earendil-works/pi-tui`, which OMP 19.x no
  longer provides.
- Impact: noisy startup warnings; those two user extensions do not run. OMP
  itself still starts and project-local hooks load.
- Scope: user OMP installation, not this repository. Do not patch OMP internals
  or the user's extensions from this repo. Fix by updating/removing the user
  extensions if desired.

## Verification gaps

- No current build result is recorded in this knowledge base for the uncommitted
  `HavelHost`/`CMakeLists.txt` work. Record exact commands and output before
  claiming it works.
- Runtime probes under `tests/runtime/` require a live Wayland session and were
  not run here.
