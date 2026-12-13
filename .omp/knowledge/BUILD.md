# Build and test

Verified against the repository files on 2026-12-12. Do not follow the stale
mode table in the root `AGENTS.md`; this is not the Havel monorepo.

## Quick build

```bash
./build.sh
```

`build.sh` configures `build/` with CMake (Debug by default) and builds with
`-j2` to avoid OOM on this host. Extra arguments are passed to CMake:

```bash
./build.sh -DENABLE_TESTS=ON
```

The binary is `build/bin/havel-wm`.

## Explicit CMake

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

The build directory currently uses Makefiles; both generators work. The
repository requires C++23 in the current uncommitted `CMakeLists.txt`.

## Havel language dependency

`ENABLE_HAVEL_LANG` is ON by default. Two modes:

1. Fetch and build the pinned monorepo commit with the compositor:

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DHAVEL_FETCH_DEPENDENCY=ON
cmake --build build
```

The dependency lands in `build/_deps/havel-src` and `build/_deps/havel-build`.
`HAVEL_DEPENDENCY_COMMIT` is pinned in `CMakeLists.txt`/README; update it only
with an owner decision.

2. Use a separately built monorepo tree:

```bash
cmake -B build -G Ninja -DENABLE_HAVEL_LANG=ON \
  -DHAVEL_ARCHIVE_DIR=/path/to/havel/build-debug \
  -DHAVEL_SOURCE_DIR=/path/to/havel
```

Required archives: `libhavel_runtime.a`, `libhavel_compiler.a`,
`libhavel_modules.a`, `libhavel_core.a`.

## Tests

```bash
# Repository test script: build check, binary check, environment probes
bash tests/run_tests.sh

# Unit binaries already built under build/
./build/test-utilities
./build/test-scene-graph
./build/test-keybinding
./build/test-keybinding-manager
./build/test-renderer-selection
./build/test-window-rules
./build/test-font
./build/test-panel-ipc
./build/test-app-icons
./build/test-havel-embed
```

Observed on 2026-12-12: `ctest --test-dir build -N` reports **0 tests**. The
existing build tree has unit binaries but no registered CTest tests. Do not
report "ctest passed" for this tree.

Runtime probes live in `tests/runtime/` and need a live Wayland session; do not
run them headless. The brightness hardware test (`brightness_test`) is not in
CTest and must be run manually with a visible monitor.

## Dependencies

Required via pkg-config/CMake (see `CMakeLists.txt`):

- `wayland-server`, `wayland-protocols`, `wayland-client`, `wlroots-0.20`
- `xkbcommon`, `pixman-1`, `fmt`, `freetype2`, `pam`, `libpng`, `libcurl`
- `nlohmann_json` (header fallback supported)
- `wayland-scanner` at configure time

Optional:

- `pipewire-0.3` (screencast portal)
- `librsvg-2.0` (SVG app icons)
- `opencv4`/`opencv5` (only when the Havel archives were built with OpenCV)
- GLib/GIO (xdg-desktop-portal integration)
- Qt6 Core/Gui/Widgets (shell apps)
- yaml-cpp, minizip, OpenGL, tesseract, leptonica (Havel language embed)
- LLVM (JIT, optional)

## Caveats

- The current tree has a user-owned uncommitted `CMakeLists.txt` change
  (C++23, Havel runtime backports, module build-id). Build results must name the
  tree they were produced from.
- `build.sh` caps jobs at 2 because larger parallelism has OOM-killed `cc1plus`
  on this machine. Override with `HAVEL_BUILD_JOBS=<n>` only if RAM allows.
- Do not run compositor/UI/runtime probes from a headless shell; they wait for a
  display or user input.
