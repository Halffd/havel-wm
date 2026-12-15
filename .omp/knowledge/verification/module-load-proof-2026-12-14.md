# Verification: Havel module loading in the compositor embed

Date: 2026-12-13/14. Task: module-load-proof (agent omp-01a17202).

Proves the uncommitted CMakeLists.txt / Server.cpp / HavelHost.cpp changes
(havel module source paths + native module-plugin loading).

## Build

Tree: current working tree incl. uncommitted changes.
Configure: `cmake -B build -S . -DHAVEL_SOURCE_DIR=/host/havel
            -DHAVEL_ARCHIVE_DIR=/host/havel/build-debug
            -DHAVEL_ALLOW_UNVERIFIED_DEPENDENCY=ON` rc=0.
Build: `make havel-wm` (build/) rc=0, `Built target havel-wm`.
(build-debug selected over build-native: build-native's plugin .so files
link libffi.so.7 which no longer exists on this host.)

## Unit binaries (all rc=0)

- test-havel-embed: `embed test PASS`
- test-keybinding: `All keybinding parser tests passed!`
- test-window-rules: `window rules: all checks passed`
- test-scene-graph: `ALL TESTS PASSED`
- test-keybinding-manager: `All keybinding manager tests passed!`
- test-renderer-selection: `All renderer selection tests passed!`
- test-app-icons: `25 passed, 0 failed, 25 run`
- test-font: `18 passed, 0 failed, 18 run`

## Runtime module proof (headless compositor, WLR_RENDERER=pixman)

Evaluated via havel_eval over IPC:

| Statement | Result |
|---|---|
| `use compositor; compositor.detect()` | "havel-wm" |
| `use sys; sys.env("HOME")` | "/home/agent" |
| `use shell; shell.exec("echo ok").stdout.trim()` | "ok" |
| `use ffi; "ffi loaded"` | "ffi loaded" |
| `use window; window.getInterface().compositorName()` | "havel-wm" |

Both previously-broken cases now resolve: `use compositor` (module source
paths) and `use ffi` / `use window` (native plugin loading).

## Dependency rebuild required (do once per header change)

`make havel_mod_ffi` in /host/havel/build-debug - the checked-in plugin was
stale (plugin build id 0x7d27ddf3 vs host 0x8eab3987) and fails
`build id mismatch` at dlopen. Host id is the MD5 of the ABI headers listed
in CMakeLists.txt at the `ustrip()` for HAVEL_MODULE_BUILD_ID.

## Note

ctest still registers 0 tests; these are the harness unit binaries, not ctest.

## Follow-up 2026-12-14: default configuration path verified

Advisory concern: the earlier proof used a local cache override
(`-DHAVEL_ARCHIVE_DIR=/host/havel/build-debug`), so the default
configuration was still unverified and pointed at a stale plugin tree.

Fresh tree with defaults only (`cmake -S . -B /tmp/fresh-cfg` +
`-DHAVEL_ALLOW_UNVERIFIED_DEPENDENCY=ON`; a fresh clone uses
`HAVEL_FETCH_DEPENDENCY=ON` and needs no flag):

- resolved `../build-debug/libhavel_core.a` (sibling loop, first hit)
- plugin dir `../build-debug/modules` — plugins link the system
  `libffi.so.8`, all dlopen
- `make havel-wm` rc=0
- runtime havel_eval: `use compositor` -> "havel-wm", `use sys` ->
  "/home/agent", `use shell` -> "ok", `use ffi` -> "ffi loaded",
  `use window` -> "havel-wm". Same five checks as the override run,
  from a default-configured binary.

## CMakeLists.txt hardening (committed with this proof)

New configure-time check on the selected plugin dir reads each
`havel_mod_ffi.so`'s NEEDED libffi SONAME and warns when this host
lacks it, naming the exact rebuild command. Verified both directions:

- default/build-debug selection: silent (good)
- `-DHAVEL_ARCHIVE_DIR=/host/havel/build-native`: warns
  "libffi.so.7, not present on this host ... Rebuild the plugin against
  the system libffi"

## Prior confusion cleared

The broken `build-native` selection was never the default: it came from
a stale local cache entry. The default sibling loop has always chosen
build-debug, whose plugins are loadable on this host.
