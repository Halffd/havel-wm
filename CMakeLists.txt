cmake_minimum_required(VERSION 3.16)
project(havel-wm C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find required packages
find_package(PkgConfig REQUIRED)
set(CMAKE_CXX_FLAGS_DEBUG "-O0 -g")

# Find Wayland and wlroots
pkg_check_modules(WAYLAND_SERVER REQUIRED wayland-server)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_check_modules(WLROOTS REQUIRED wlroots-0.20)
pkg_check_modules(XKB REQUIRED xkbcommon)
pkg_check_modules(PIXMAN REQUIRED pixman-1)
pkg_check_modules(FMT REQUIRED fmt)
pkg_check_modules(FREETYPE REQUIRED freetype2)
pkg_check_modules(PAM REQUIRED pam)
pkg_check_modules(PNG REQUIRED libpng)

# PipeWire, for the portal backend's ScreenCast streams (declared at the
# top level so tools/portal can use it).
pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)

# librsvg rasterizes SVG app icons (alacritty ships only an SVG; themes
# keep their scalable icons under <theme>/scalable/apps). Optional: without
# it the loader keeps its placeholder fallback for SVG.
pkg_check_modules(RSVG librsvg-2.0)
if(RSVG_FOUND)
    message(STATUS "librsvg found - SVG app icons will be rasterized")
else()
    message(STATUS "librsvg not found - SVG app icons fall back to placeholders")
endif()
pkg_check_modules(CURL REQUIRED libcurl)

# Find nlohmann/json for JSON parsing. Some distributions (including Void)
# ship the header without the CMake package files, so provide a header-only
# imported target when find_package cannot find the config package.
find_package(nlohmann_json CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    find_path(NLOHMANN_JSON_INCLUDE_DIR
        NAMES nlohmann/json.hpp
        PATH_SUFFIXES include
    )
    if(NOT NLOHMANN_JSON_INCLUDE_DIR)
        message(FATAL_ERROR "nlohmann/json.hpp not found")
    endif()
    add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
    set_target_properties(nlohmann_json::nlohmann_json PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${NLOHMANN_JSON_INCLUDE_DIR}"
    )
    message(STATUS
        "nlohmann_json CMake package not found; using header at ${NLOHMANN_JSON_INCLUDE_DIR}")
endif()

# OpenCV is only needed when the monorepo archives were built WITH it
# (HAVE_OPENCV); archives rebuilt without it carry no cv:: references and
# link fine with no opencv at all. Link only what pkg-config can find
# (OpenCV 5 ships opencv5.pc, 4 ships opencv4.pc).
pkg_check_modules(OPENCV opencv4)
if(NOT OPENCV_FOUND)
    pkg_check_modules(OPENCV opencv5)
endif()

# Find GLib/GIO for D-Bus (notifications, IPC)
pkg_check_modules(GLIB gio-2.0 gio-unix-2.0)
if(GLIB_FOUND)
    set(GLIB_ENABLED ON)
    message(STATUS "GLib/GIO found - xdg-desktop-portal integration enabled")
else()
    set(GLIB_ENABLED OFF)
    message(STATUS "GLib/GIO not found - xdg-desktop-portal integration disabled")
endif()

# Find Qt6 for panel
find_package(Qt6 COMPONENTS Core Gui Widgets QUIET)
if(Qt6_FOUND)
    set(PANEL_ENABLED ON)
else()
    set(PANEL_ENABLED OFF)
    message(STATUS "Qt6 not found - panel will not be built")
endif()

# Get wayland-protocols datadir for protocol files
execute_process(
    COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=pkgdatadir wayland-protocols
    OUTPUT_VARIABLE WAYLAND_PROTOCOLS_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Generate protocol headers
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTOCOL_HEADERS_DIR ${CMAKE_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${PROTOCOL_HEADERS_DIR})

# Generate xdg-shell protocol
execute_process(
    COMMAND ${WAYLAND_SCANNER} server-header
    ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml
    ${PROTOCOL_HEADERS_DIR}/xdg-shell-protocol.h
)

# Generate virtual-keyboard CLIENT protocol (self-injection keyboard;
# XML lives in tests/runtime - it's the unstable upstream protocol)
execute_process(
    COMMAND ${WAYLAND_SCANNER} client-header
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime/virtual-keyboard-unstable-v1.xml
    ${PROTOCOL_HEADERS_DIR}/virtual-keyboard-unstable-v1-client-protocol.h
)

execute_process(
    COMMAND ${WAYLAND_SCANNER} private-code
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime/virtual-keyboard-unstable-v1.xml
    ${PROTOCOL_HEADERS_DIR}/virtual-keyboard-unstable-v1-protocol.c
)
# (compiled into the WM via PROTOCOL_SOURCES below - a stray list(APPEND)
# here was dead code, overwritten by the later set())

execute_process(
    COMMAND ${WAYLAND_SCANNER} private-code
    ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml
    ${PROTOCOL_HEADERS_DIR}/xdg-shell-protocol.c
)

# Generate layer-shell protocol (unstable) - download from wlroots if not present
if(NOT EXISTS ${WAYLAND_PROTOCOLS_DIR}/unstable/wlr-layer-shell/unstable-v1/wlr-layer-shell-unstable-v1.xml)
    file(DOWNLOAD
        https://gitlab.freedesktop.org/wlroots/wlroots/-/raw/master/protocol/wlr-layer-shell-unstable-v1.xml
        ${CMAKE_BINARY_DIR}/wlr-layer-shell-unstable-v1.xml
        SHOW_PROGRESS
    )
    set(LAYER_SHELL_XML ${CMAKE_BINARY_DIR}/wlr-layer-shell-unstable-v1.xml)
else()
    set(LAYER_SHELL_XML ${WAYLAND_PROTOCOLS_DIR}/unstable/wlr-layer-shell/unstable-v1/wlr-layer-shell-unstable-v1.xml)
endif()

# Download text-input protocol if not present
if(NOT EXISTS ${WAYLAND_PROTOCOLS_DIR}/unstable/text-input/text-input-unstable-v3.xml)
    file(DOWNLOAD
        https://gitlab.freedesktop.org/wayland/wayland-protocols/-/raw/main/unstable/text-input/text-input-unstable-v3.xml
        ${CMAKE_BINARY_DIR}/text-input-unstable-v3.xml
        SHOW_PROGRESS
    )
    set(TEXT_INPUT_XML ${CMAKE_BINARY_DIR}/text-input-unstable-v3.xml)
else()
    set(TEXT_INPUT_XML ${WAYLAND_PROTOCOLS_DIR}/unstable/text-input/text-input-unstable-v3.xml)
endif()

execute_process(
    COMMAND ${WAYLAND_SCANNER} server-header
    ${LAYER_SHELL_XML}
    ${PROTOCOL_HEADERS_DIR}/wlr-layer-shell-unstable-v1-protocol.h
)

execute_process(
    COMMAND ${WAYLAND_SCANNER} private-code
    ${LAYER_SHELL_XML}
    ${PROTOCOL_HEADERS_DIR}/wlr-layer-shell-unstable-v1-protocol.c
)

# Generate text-input protocol headers
execute_process(
    COMMAND ${WAYLAND_SCANNER} server-header
    ${TEXT_INPUT_XML}
    ${PROTOCOL_HEADERS_DIR}/text-input-unstable-v3-protocol.h
)

execute_process(
    COMMAND ${WAYLAND_SCANNER} private-code
    ${TEXT_INPUT_XML}
    ${PROTOCOL_HEADERS_DIR}/text-input-unstable-v3-protocol.c
)

# Add the generated protocol source
# virtual-keyboard-unstable-v1: the bridge's self-injection keyboard is a
# wayland CLIENT - its protocol code must build into the WM itself, not
# ride on the monorepo's wayland-protos archive (undefined refs without
# the embed - observed in the no-embed link)
set(PROTOCOL_SOURCES
    ${PROTOCOL_HEADERS_DIR}/xdg-shell-protocol.c
    ${PROTOCOL_HEADERS_DIR}/wlr-layer-shell-unstable-v1-protocol.c
    ${PROTOCOL_HEADERS_DIR}/text-input-unstable-v3-protocol.c
    ${PROTOCOL_HEADERS_DIR}/virtual-keyboard-unstable-v1-protocol.c
)

# C++ WM core sources
set(WM_CORE_SOURCES
    src/wm/core/View.cpp
    src/wm/core/Workspace.cpp
    src/wm/core/Layout.cpp
    src/wm/core/Focus.cpp
    src/wm/core/Server.cpp
    src/wm/core/RendererSelection.cpp
    src/wm/core/DisplaySettings.cpp
    src/wm/core/bridge.cpp
    src/wm/core/Animation.cpp
    src/wm/core/Animator.cpp
    src/wm/core/NotificationDaemon.cpp
    src/wm/core/NotificationDaemon.hpp
    src/wm/core/WindowGroupManager.cpp
    src/wm/core/WindowGroupManager.hpp
    src/wm/core/Window.cpp
    src/wm/core/Window.hpp
    src/wm/core/CoreWindowManager.cpp
    src/wm/core/CoreWindowManager.hpp
    src/wm/core/WindowRuleManager.cpp
    src/wm/core/WindowRuleManager.hpp
    src/wm/scene/SceneGraph.hpp
    src/wm/scene/SceneGraph.cpp
    src/wm/scene/SceneGraphOps.cpp
    # XWaylandDnD - WIP, needs wlroots integration
    # src/wm/core/XWaylandDnD.cpp
    # src/wm/core/XWaylandDnD.hpp
    src/wm/core/LoadingScreen.c
    src/wm/core/LoadingScreen.h
    src/ui/font/Font.hpp
    src/ui/font/Font.cpp
    src/ui/lock/ScreenLock.hpp
    src/ui/lock/ScreenLock.cpp
    src/wm/render/render_c_wrappers.c
    src/wm/render/OverlayRenderer.cpp
    src/wm/render/OverlayRenderer.hpp
    src/wm/render/AppIconLoader.cpp
    src/wm/input/KeybindingManager.cpp
    src/wm/input/KeybindingManager.hpp
    src/wm/input/TextInputManager.cpp
    src/wm/desktop/DesktopManager.cpp
    src/wm/desktop/DesktopManager.hpp
    src/wm/desktop/NASAWallpaper.cpp
    src/wm/desktop/NASAWallpaper.hpp
    src/wm/desktop/NASAWallpaperTests.cpp
    src/wm/desktop/FileManager.cpp
    src/wm/desktop/FileManager.hpp
    src/wm/plugins/PluginManager.cpp
    src/wm/plugins/Plugin.cpp
    src/wm/plugins/ScalePlugin.cpp
    src/wm/plugins/WallpaperPlugin.cpp
    src/wm/plugins/NotificationsPlugin.cpp
    src/wm/plugins/CustomLayoutsPlugin.cpp
    src/wm/plugins/WindowSnapPlugin.cpp
    src/wm/plugins/HotCornersPlugin.cpp
    src/wm/plugins/GammaPlugin.cpp
    src/wm/plugins/AppLauncherPlugin.cpp
    src/wm/plugins/AltTabPlugin.cpp
    src/wm/plugins/OverviewPlugin.cpp
    src/wm/plugins/ServerDecorationPlugin.cpp
    src/wm/plugins/DrawPlugin.cpp
    src/wm/plugins/FPSPlugin.cpp
    src/wm/plugins/ZoomPlugin.cpp
    src/wm/plugins/WorkspaceInfoBar.cpp
)

# Scene graph test executable
add_executable(test-scene-graph
    src/wm/scene/SceneGraphTest.cpp
    src/wm/scene/SceneGraph.cpp
    src/utils/Logger.c
)
target_include_directories(test-scene-graph PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
)
target_link_libraries(test-scene-graph PRIVATE m)

# Keybinding parser test executable
add_executable(test-keybinding tests/test_keybinding.cpp)
target_include_directories(test-keybinding PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
)
target_link_libraries(test-keybinding PRIVATE xkbcommon)

# Keybinding manager test: shifted letter keysyms match base-letter
# registrations when the Shift modifier is active.
add_executable(test-keybinding-manager
    tests/test_keybinding_manager.cpp
    src/wm/input/KeybindingManager.cpp
    src/utils/Logger.c
)
target_include_directories(test-keybinding-manager PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
)
target_link_libraries(test-keybinding-manager PRIVATE xkbcommon)

# Renderer selection test: CLI aliases map to canonical wlroots values.
add_executable(test-renderer-selection
    tests/test_renderer_selection.cpp
    src/wm/core/RendererSelection.cpp
)
target_include_directories(test-renderer-selection PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
)

# App icon loader test: theme-dir resolution (hicolor size dirs), size
# normalization to the 32x32 display size, placeholder packing.
add_executable(test-app-icons tests/test_app_icon_loader.cpp
    src/wm/render/AppIconLoader.cpp
)
target_include_directories(test-app-icons PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
    ${PNG_INCLUDE_DIRS}
)
target_link_libraries(test-app-icons PRIVATE ${PNG_LIBRARIES})
target_sources(test-app-icons PRIVATE src/utils/Logger.c)
# The loader's SVG path is compiled in this target too, so it needs the
# same librsvg define and libraries as the compositor.
if(RSVG_FOUND)
    target_compile_definitions(test-app-icons PRIVATE HAVE_LIBRSVG)
    target_include_directories(test-app-icons SYSTEM PRIVATE ${RSVG_INCLUDE_DIRS})
    target_link_libraries(test-app-icons PRIVATE ${RSVG_LIBRARIES})
endif()

# Window rules test: matching a window by app id, title, class and role,
# the forced settings and the remembered per-window settings.
add_executable(test-window-rules
    tests/test_window_rules.cpp
    src/wm/core/WindowRuleManager.cpp
    src/wm/core/View.cpp
)
target_include_directories(test-window-rules PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
)

# Shell/panel sources (Phase 1 - window manager integration)
set(SHELL_SOURCES
    src/shell/WindowManager.cpp
    src/shell/IPCServer.cpp
)

# Utility sources
set(UTIL_SOURCES
    src/utils/Logger.c
)

# Wlroots C bridge library (isolates wlroots headers from C++)
# Modular backend structure - C for performance-critical wlroots integration
set(WLR_BRIDGE_SOURCES
    wlr_bridge.c
)

add_library(wlr_bridge STATIC ${WLR_BRIDGE_SOURCES})
target_include_directories(wlr_bridge PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/backend
    ${CMAKE_CURRENT_SOURCE_DIR}/src/shell/include
    ${PROTOCOL_HEADERS_DIR}
)
target_include_directories(wlr_bridge PRIVATE
    ${WLROOTS_INCLUDE_DIRS}
    ${PROTOCOL_HEADERS_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
)
target_compile_definitions(wlr_bridge PRIVATE WLR_USE_UNSTABLE)
target_link_libraries(wlr_bridge
    ${WLROOTS_LIBRARIES}
    dl
)
set_target_properties(wlr_bridge PROPERTIES
    LINKER_LANGUAGE C
)

# Add executable
# Havel language embedding (scripts as compositor commands). Detection
# runs before add_executable so the embed-only sources can join
# WM_CORE_SOURCES: HavelHost.cpp includes the monorepo's capi headers,
# so it only builds when the language actually links.
option(ENABLE_HAVEL_LANG "Embed the Havel language (config.hv, havel_run IPC)" ON)

# The Havel language dependency: the compositor links the language archives
# of the Havel monorepo. The dependency is pinned to a fixed commit, so a
# build always uses the same language implementation.
#
#   HAVEL_DEPENDENCY_REPOSITORY - where the monorepo comes from
#   HAVEL_DEPENDENCY_COMMIT     - the pinned commit
#   HAVEL_FETCH_DEPENDENCY      - fetch and build the pinned dependency
#   HAVEL_ARCHIVE_DIR           - use a prebuilt archive dir instead
#   HAVEL_SOURCE_DIR            - the monorepo source dir (the C API headers)
set(HAVEL_DEPENDENCY_REPOSITORY "https://github.com/Halffd/Havel.git"
    CACHE STRING "Repository the Havel language dependency is fetched from")
set(HAVEL_DEPENDENCY_COMMIT "5de2aee20cae3537884af6d3f0e47ba1744ea941"
    CACHE STRING "Commit of the Havel monorepo the language dependency is pinned to")
option(HAVEL_FETCH_DEPENDENCY
    "Fetch and build the pinned Havel language dependency" OFF)
option(HAVEL_ALLOW_UNVERIFIED_DEPENDENCY
    "Allow prebuilt archives or C API headers that cannot be matched to the pinned commit" OFF)
set(HAVEL_ARCHIVE_DIR "" CACHE PATH
    "Monorepo build dir providing the Havel static archives (default: search)")
set(HAVEL_SOURCE_DIR "" CACHE PATH
    "Havel monorepo source dir providing the C API headers")

set(HAVEL_EMBED_AVAILABLE OFF)
set(HAVEL_RUNTIME_LIB "")
set(HAVEL_COMPILER_LIB "")
set(HAVEL_MODULES_LIB "")
set(HAVEL_CORE_LIB "")
set(HAVEL_LANG_LIB "")
set(HAVEL_WAYLAND_PROTOS_LIB "")
set(HAVEL_CAPI_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/havel-lang/capi")

# Prebuilt archives otherwise make the declared pin informational only. Check
# both the archive build identity and the C API header checkout. Legacy dirty
# build trees require an explicit override instead of failing elsewhere on an
# ABI mismatch or being papered over by compatibility symbols.
function(havel_validate_prebuilt_dependency archive_dir source_dir)
    set(_problems "")
    set(_identity "${archive_dir}/generated/BuildIdentity.generated.hpp")
    if(EXISTS "${_identity}")
        file(STRINGS "${_identity}" _commit_line
            REGEX "^#define HAVEL_BUILD_COMMIT ")
        string(REGEX REPLACE
            "^#define HAVEL_BUILD_COMMIT \"([^\"]*)\".*$" "\\1"
            _archive_commit "${_commit_line}")
        if(NOT _archive_commit STREQUAL HAVEL_DEPENDENCY_COMMIT)
            list(APPEND _problems
                "archive commit ${_archive_commit} != pin ${HAVEL_DEPENDENCY_COMMIT}")
        endif()
        file(STRINGS "${_identity}" _dirty_line
            REGEX "^#define HAVEL_BUILD_DIRTY \"dirty\"")
        if(_dirty_line)
            list(APPEND _problems "archives were built from a dirty source tree")
        endif()
    else()
        list(APPEND _problems "missing ${_identity}")
    endif()

    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${source_dir}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${source_dir}"
                -C "${source_dir}" rev-parse HEAD
            OUTPUT_VARIABLE _source_commit
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _source_rev_result)
        if(NOT _source_rev_result EQUAL 0)
            list(APPEND _problems "cannot read the C API source revision in ${source_dir}")
        elseif(NOT _source_commit STREQUAL HAVEL_DEPENDENCY_COMMIT)
            list(APPEND _problems
                "C API source commit ${_source_commit} != pin ${HAVEL_DEPENDENCY_COMMIT}")
        endif()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${source_dir}"
                -C "${source_dir}" status --porcelain -- src/havel-lang/capi
            OUTPUT_VARIABLE _capi_status
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _capi_status_result)
        if(NOT _capi_status_result EQUAL 0 OR NOT _capi_status STREQUAL "")
            list(APPEND _problems "C API headers in ${source_dir} have uncommitted changes")
        endif()
    else()
        list(APPEND _problems "C API source ${source_dir} is not a verifiable Git checkout")
    endif()

    if(_problems)
        string(JOIN "\n  - " _details ${_problems})
        string(CONCAT _message
            "Havel dependency provenance mismatch:\n  - ${_details}\n"
            "Use HAVEL_FETCH_DEPENDENCY=ON, provide matching HAVEL_ARCHIVE_DIR "
            "and HAVEL_SOURCE_DIR trees, or explicitly set "
            "HAVEL_ALLOW_UNVERIFIED_DEPENDENCY=ON.")
        if(HAVEL_ALLOW_UNVERIFIED_DEPENDENCY)
            message(WARNING "${_message} Continuing with unverified inputs.")
        else()
            message(FATAL_ERROR "${_message}")
        endif()
    endif()
endfunction()

# ON when the dependency's archives are produced by the build itself:
# fetched dependency): they do not exist at configure time.
set(HAVEL_DEPENDENCY_BUILT_AT_BUILD_TIME OFF)
if(ENABLE_HAVEL_LANG)
    # The dependency sources: the monorepo checkout the archives and the C
    # API headers come from.
    set(_havel_source_dir "${HAVEL_SOURCE_DIR}")
    if(NOT _havel_source_dir)
        set(_havel_source_dir "${CMAKE_CURRENT_SOURCE_DIR}/..")
    endif()
    set(HAVEL_CAPI_INCLUDE_DIR "${_havel_source_dir}/src/havel-lang/capi")

    set(_havel_archive_dirs "")
    if(HAVEL_FETCH_DEPENDENCY AND NOT HAVEL_ARCHIVE_DIR)
        # The pinned dependency: clone the monorepo at the pinned commit and
        # build the language archives from it. The archives are produced at
        # build time, so the embed is enabled without a configure-time
        # filesystem check.
        set(_havel_dep_source "${CMAKE_BINARY_DIR}/_deps/havel-src")
        set(_havel_dep_build "${CMAKE_BINARY_DIR}/_deps/havel-build")
        include(ExternalProject)
        find_package(Git REQUIRED)
        # safe.directory is protected Git configuration: clone --config does
        # not make ExternalProject's later checkout honor it. The fetch
        # script applies the command-scoped setting to every Git operation.
        ExternalProject_Add(havel_lang_dependency
            DOWNLOAD_COMMAND "${CMAKE_COMMAND}"
                -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
                -DHAVEL_FETCH_REPOSITORY=${HAVEL_DEPENDENCY_REPOSITORY}
                -DHAVEL_FETCH_COMMIT=${HAVEL_DEPENDENCY_COMMIT}
                -DHAVEL_FETCH_SOURCE_DIR=${_havel_dep_source}
                -DHAVEL_FETCH_PATCH=${CMAKE_CURRENT_SOURCE_DIR}/cmake/HavelRuntimeBackports.patch
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/FetchHavel.cmake"
            UPDATE_COMMAND ""
            SOURCE_DIR "${_havel_dep_source}"
            BINARY_DIR "${_havel_dep_build}"
            CMAKE_ARGS
                -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
                -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                -DCMAKE_BUILD_TYPE=Debug
                -DENABLE_QT=OFF
                -DENABLE_QT_UI_BACKEND=OFF
                -DENABLE_LLVM=OFF
                -DENABLE_TESTS=OFF
                -DENABLE_HVTEST=OFF
                -DENABLE_HVDB=OFF
                -DENABLE_HAVEL_DAP=OFF
                -DENABLE_ASAN=OFF
                -DENABLE_UBSAN=OFF
            BUILD_BYPRODUCTS
                "${_havel_dep_build}/libhavel_runtime.a"
                "${_havel_dep_build}/libhavel_compiler.a"
                "${_havel_dep_build}/libhavel_modules.a"
                "${_havel_dep_build}/libhavel_core.a"
                "${_havel_dep_build}/libwayland-protos.a"
            BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR>
                --target havel_runtime havel_compiler havel_modules
                         havel_core wayland-protos
            INSTALL_COMMAND ""
            USES_TERMINAL_DOWNLOAD ON
            USES_TERMINAL_CONFIGURE ON
            USES_TERMINAL_BUILD ON
        )
        list(APPEND _havel_archive_dirs "${_havel_dep_build}")
        set(_havel_source_dir "${_havel_dep_source}")
        set(HAVEL_CAPI_INCLUDE_DIR "${_havel_source_dir}/src/havel-lang/capi")
        set(HAVEL_RUNTIME_LIB "${_havel_dep_build}/libhavel_runtime.a")
        set(HAVEL_COMPILER_LIB "${_havel_dep_build}/libhavel_compiler.a")
        set(HAVEL_MODULES_LIB "${_havel_dep_build}/libhavel_modules.a")
        set(HAVEL_CORE_LIB "${_havel_dep_build}/libhavel_core.a")
        set(HAVEL_WAYLAND_PROTOS_LIB "${_havel_dep_build}/libwayland-protos.a")
        set(HAVEL_EMBED_AVAILABLE ON)
        set(HAVEL_DEPENDENCY_BUILT_AT_BUILD_TIME ON)
    elseif(HAVEL_ARCHIVE_DIR)
        # A prebuilt archive tree: the developer builds the monorepo
        # separately and points the compositor at it.
        list(APPEND _havel_archive_dirs "${HAVEL_ARCHIVE_DIR}")
    else()
        # The sibling monorepo build trees (the compositor lives inside the
        # monorepo checkout).
        list(APPEND _havel_archive_dirs
            "${CMAKE_CURRENT_SOURCE_DIR}/../build-debug"
            "${CMAKE_CURRENT_SOURCE_DIR}/../build-release"
            "${CMAKE_CURRENT_SOURCE_DIR}/../build")
    endif()

    if(NOT HAVEL_EMBED_AVAILABLE)
        foreach(_archive_dir IN LISTS _havel_archive_dirs)
            if(EXISTS "${_archive_dir}/libhavel_runtime.a"
                    AND EXISTS "${_archive_dir}/libhavel_compiler.a"
                    AND EXISTS "${_archive_dir}/libhavel_core.a")
                set(HAVEL_RUNTIME_LIB "${_archive_dir}/libhavel_runtime.a")
                set(HAVEL_COMPILER_LIB "${_archive_dir}/libhavel_compiler.a")
                # Plugin builds expose havel_modules as an INTERFACE target and
                # deliberately produce no archive. Do not fall back to a stale
                # monolithic libhavel_lang.a merely because that file is absent.
                if(EXISTS "${_archive_dir}/libhavel_modules.a")
                    set(HAVEL_MODULES_LIB "${_archive_dir}/libhavel_modules.a")
                endif()
                set(HAVEL_CORE_LIB "${_archive_dir}/libhavel_core.a")
                set(HAVEL_WAYLAND_PROTOS_LIB "${_archive_dir}/libwayland-protos.a")
                set(HAVEL_EMBED_AVAILABLE ON)
                break()
            endif()
        endforeach()
    endif()

    if(NOT HAVEL_EMBED_AVAILABLE)
        foreach(_archive_dir IN LISTS _havel_archive_dirs)
            if(EXISTS "${_archive_dir}/libhavel_lang.a"
                    AND EXISTS "${_archive_dir}/libhavel_core.a")
                set(HAVEL_LANG_LIB "${_archive_dir}/libhavel_lang.a")
                set(HAVEL_CORE_LIB "${_archive_dir}/libhavel_core.a")
                set(HAVEL_WAYLAND_PROTOS_LIB "${_archive_dir}/libwayland-protos.a")
                set(HAVEL_EMBED_AVAILABLE ON)
                break()
            endif()
        endforeach()
    endif()
endif()

if(HAVEL_EMBED_AVAILABLE AND NOT HAVEL_DEPENDENCY_BUILT_AT_BUILD_TIME)
    get_filename_component(_havel_selected_archive_dir "${HAVEL_CORE_LIB}" DIRECTORY)
    havel_validate_prebuilt_dependency(
        "${_havel_selected_archive_dir}" "${_havel_source_dir}")

endif()

if(HAVEL_EMBED_AVAILABLE)
    list(APPEND WM_CORE_SOURCES
        src/wm/havel/HavelHost.cpp
        src/wm/havel/HavelHost.hpp
    )
endif()

add_executable(${PROJECT_NAME}
    src/main.cpp
    ${WM_CORE_SOURCES}
    ${SHELL_SOURCES}
    ${UTIL_SOURCES}
    ${PROTOCOL_SOURCES}
)

# Set include directories for main executable
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/wm/backend
    ${CMAKE_CURRENT_SOURCE_DIR}/src/shell/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
    ${PROTOCOL_HEADERS_DIR}
    ${WLROOTS_INCLUDE_DIRS}
    ${WAYLAND_SERVER_INCLUDE_DIRS}
    ${XKB_INCLUDE_DIRS}
    ${PIXMAN_INCLUDE_DIRS}
    ${FMT_INCLUDE_DIRS}
    ${FREETYPE_INCLUDE_DIRS}
    ${PNG_INCLUDE_DIRS}
    ${CURL_INCLUDE_DIRS}
    ${GLIB_INCLUDE_DIRS}
    ${RSVG_INCLUDE_DIRS}
)

# Enable unstable wlroots features
target_compile_definitions(${PROJECT_NAME} PRIVATE WLR_USE_UNSTABLE)

# ============================================================================
# Havel language embedding (scripts as compositor commands)
# ============================================================================
# Link the sibling monorepo's static archives. Current sibling builds use
# the split runtime/compiler/modules/core layout; older builds used the
# monolithic libhavel_lang.a plus libhavel_core.a pair.

if(HAVEL_EMBED_AVAILABLE)
    if(HAVEL_RUNTIME_LIB)
        message(STATUS "Havel language embedding: ${HAVEL_RUNTIME_LIB}")
        message(STATUS "Havel compiler archive: ${HAVEL_COMPILER_LIB}")
        message(STATUS "Havel modules archive: ${HAVEL_MODULES_LIB}")
        message(STATUS "Havel host bridges: ${HAVEL_CORE_LIB}")
        set(_havel_link_archives
            "${HAVEL_RUNTIME_LIB}"
            "${HAVEL_COMPILER_LIB}"
            "${HAVEL_CORE_LIB}")
        if(HAVEL_MODULES_LIB)
            list(APPEND _havel_link_archives "${HAVEL_MODULES_LIB}")
        endif()
    else()
        message(STATUS "Havel language embedding: ${HAVEL_LANG_LIB}")
        message(STATUS "Havel host bridges: ${HAVEL_CORE_LIB}")
        set(_havel_link_archives
            "${HAVEL_LANG_LIB}"
            "${HAVEL_CORE_LIB}")
    endif()

    set(_havel_archive_dir_for_plugins "${_havel_selected_archive_dir}/modules")
    if(NOT EXISTS "${_havel_archive_dir_for_plugins}")
        # Sibling builds put the plugin .so files in <build>/modules.
        set(_havel_archive_dir_for_plugins "${_havel_selected_archive_dir}")
    endif()
    # A plugin .so built against a different libffi SONAME (or any other
    # absent dependency) dlopens fine but fails to load at runtime with a
    # confusing "Failed to load native extension". Check the NEEDED
    # libffi SONAME against what this host actually has and warn with the
    # exact rebuild command.
    foreach(_plugin "${_havel_archive_dir_for_plugins}/havel_mod_ffi.so")
        if(EXISTS "${_plugin}")
            execute_process(
                COMMAND readelf -d "${_plugin}"
                OUTPUT_VARIABLE _plugin_dyn
                RESULT_VARIABLE _readelf_rc)
            if(_readelf_rc EQUAL 0)
                string(REGEX MATCH "libffi\\.so\\.[0-9]+" _plugin_soname "${_plugin_dyn}")
                if(_plugin_soname)
                    string(REPLACE "libffi.so." "" _plugin_ver "${_plugin_soname}")
                    find_library(HAVEL_PLUGIN_LIBFFI NAMES "libffi.so.${_plugin_ver}")
                    if(NOT HAVEL_PLUGIN_LIBFFI)
                        message(WARNING
                            "Havel-native-plugin-libffi-mismatch: ${_plugin} needs "
                            "libffi.so.${_plugin_ver}, not present on this host "
                            "(${FFI_LIBRARY_DIR}/libffi.so.*). The ffi module "
                            "plugin will fail to load at runtime. Rebuild the "
                            "plugin against the system libffi:\n"
                            "  make -C ${_havel_selected_archive_dir} havel_mod_ffi\n"
                            "or point HAVEL_ARCHIVE_DIR at a build tree whose "
                            "plugins match this host's libffi (for example a "
                            "build-debug tree built from source, not a copied "
                            "build-native tree).")
                    endif()
                endif()
            endif()
        endif()
    endforeach()
    # The native module plugins validate the loading host against the
    # HAVEL_MODULE_BUILD_ID the dependency's build stamped into them
    # (MD5 of its ABI headers, CMakeLists.txt of the monorepo). The embed
    # host must compute the SAME id from the SAME headers or every
    # havel_mod_*.so is rejected as stale (sys/env/ffi all fail to load).
    set(_havel_abi_headers
        "${_havel_source_dir}/src/havel-lang/compiler/vm/VM.hpp"
        "${_havel_source_dir}/src/havel-lang/compiler/vm/VMApi.hpp"
        "${_havel_source_dir}/src/havel-lang/compiler/vm/VMInternals.hpp"
        "${_havel_source_dir}/src/havel-lang/compiler/vm/CallFrame.hpp"
        "${_havel_source_dir}/src/havel-lang/core/Value.hpp"
        "${_havel_source_dir}/src/havel-lang/compiler/runtime/RuntimeSupport.hpp"
        "${_havel_source_dir}/src/c/ModulePlugin.h"
    )
    set(_havel_abi_src "")
    foreach(_hdr ${_havel_abi_headers})
        if(EXISTS "${_hdr}")
            file(READ "${_hdr}" _hdr_content)
            string(APPEND _havel_abi_src "${_hdr_content}")
        endif()
    endforeach()
    string(MD5 _havel_abi_md5 "${_havel_abi_src}")
    string(SUBSTRING "${_havel_abi_md5}" 0 8 _havel_module_build_id)
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        HAVE_HAVEL_LANG
        # The embed VM resolves script modules (use compositor, use
        # window, ...) against the monorepo's modules tree. The
        # dependency's own build defines this relative to its source;
        # here it points at the selected dependency's source root.
        "HAVEL_MODULES_PATH=\"${_havel_source_dir}/modules\""
        "HAVEL_MODULES_SO_PATH=\"${_havel_archive_dir_for_plugins}\""
        "HAVEL_MODULE_BUILD_ID=0x${_havel_module_build_id}"
    )
    # The shell projection is ShellWindowManager, distinct from the
    # monorepo's havel::WindowManager. Duplicate definitions are link errors.
    # Release sibling archives contain LLVM ThinLTO bitcode. GNU ld cannot
    # consume those archive members; Clang's lld driver handles them through
    # the matching LLVM plugin.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_link_options(${PROJECT_NAME} PRIVATE -fuse-ld=lld)
    endif()
    # The embed loads the dependency's native module plugins
    # (havel_mod_<name>.so, HAVEL_MODULES_SO_PATH). They resolve VM
    # symbols from the main executable at dlopen time - same recipe as
    # the monorepo's own `havel` target (ENABLE_EXPORTS +
    # --export-dynamic + --no-gc-sections; visibility=hidden +
    # gc-sections strips exactly the symbols the plugins need).
    set_target_properties(${PROJECT_NAME} PROPERTIES ENABLE_EXPORTS ON)
    target_link_options(${PROJECT_NAME} PRIVATE
        -Wl,--export-dynamic
        -Wl,--no-gc-sections
    )
    target_include_directories(${PROJECT_NAME} PRIVATE
        "${HAVEL_CAPI_INCLUDE_DIR}"
        "${_havel_source_dir}/src"
        "${_havel_source_dir}/src/include"
        "${_havel_source_dir}/src/havel-lang"
    )
    # The fetched dependency builds its archives at build time: the
    # compositor waits for them before it links.
    if(TARGET havel_lang_dependency)
        add_dependencies(${PROJECT_NAME} havel_lang_dependency)
    endif()

    # Keep all Havel archives in one group. Their dependency graph contains
    # cycles (core's EventBridge references runtime EventRuntime, while
    # runtime host functions reference core services), and a single-pass
    # archive scan otherwise drops members pulled late.
    # The fetched dependency's archives only exist after the dependency
    # build ran, so the file check cannot gate them there.
    if(HAVEL_WAYLAND_PROTOS_LIB
            AND (EXISTS "${HAVEL_WAYLAND_PROTOS_LIB}"
                 OR HAVEL_DEPENDENCY_BUILT_AT_BUILD_TIME))
        list(APPEND _havel_link_archives "${HAVEL_WAYLAND_PROTOS_LIB}")
    endif()
    target_link_libraries(${PROJECT_NAME} PRIVATE
        -Wl,--start-group
        ${_havel_link_archives}
        -Wl,--end-group
        pthread
        dl
        m
        crypto
        ssl
        readline
        X11
        Xrandr
        Xinerama
        Xext
        Xi
        Xtst
        Xcomposite
        Xdamage
        Xfixes
        SM
        ICE
        ffi
        wayland-client
        dbus-1
        asound
        pcre2-8
        pcre2-16
    )
    if(PIPEWIRE_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::PIPEWIRE)
    endif()

    # Match the selected archives' own dependency builds before consulting
    # host packages: a different OpenCV/YAML major is not ABI-compatible.
    get_filename_component(_havel_archive_dir_for_links "${HAVEL_CORE_LIB}" DIRECTORY)
    set(_havel_dependency_link
        "${_havel_archive_dir_for_links}/CMakeFiles/havel.dir/link.txt")
    set(_havel_dependency_link_line "")
    if(EXISTS "${_havel_dependency_link}")
        file(STRINGS "${_havel_dependency_link}" _havel_dependency_link_line)
    endif()

    string(REGEX MATCHALL "/[^ \"]*libyaml-cpp\\.so[^ \"]*"
        _havel_yaml_candidates "${_havel_dependency_link_line}")
    set(_havel_yaml_libraries "")
    foreach(_library IN LISTS _havel_yaml_candidates)
        if(EXISTS "${_library}")
            list(APPEND _havel_yaml_libraries "${_library}")
        endif()
    endforeach()
    if(_havel_yaml_libraries)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${_havel_yaml_libraries})
    else()
        find_package(yaml-cpp QUIET)
        if(TARGET yaml-cpp::yaml-cpp)
            target_link_libraries(${PROJECT_NAME} PRIVATE yaml-cpp::yaml-cpp)
        elseif(TARGET yaml-cpp)
            target_link_libraries(${PROJECT_NAME} PRIVATE yaml-cpp)
        else()
            find_library(HAVEL_YAML_LIBRARY NAMES yaml-cpp)
            if(HAVEL_YAML_LIBRARY)
                target_link_libraries(${PROJECT_NAME} PRIVATE "${HAVEL_YAML_LIBRARY}")
            endif()
        endif()
    endif()

    # ZIP support is optional in the sibling build. Link the available
    # implementation when the selected archives were built with it.
    find_library(HAVEL_ZIP_LIBRARY NAMES zip minizip)
    if(HAVEL_ZIP_LIBRARY)
        target_link_libraries(${PROJECT_NAME} PRIVATE "${HAVEL_ZIP_LIBRARY}")
    endif()

    # The sibling's core archive uses desktop OpenGL for its rendering and
    # capture paths. The compositor itself may otherwise build without GL.
    find_package(OpenGL QUIET)
    if(TARGET OpenGL::GL)
        target_link_libraries(${PROJECT_NAME} PRIVATE OpenGL::GL)
    else()
        message(WARNING "OpenGL not found - Havel archive GL references may fail to link")
    endif()

    # cv:: symbols only appear when the linked archives were built with
    # HAVE_OPENCV; absent that, linking opencv would be dead weight (and
    # fails outright on systems without the libs installed). Link only
    # the modules the monorepo's own link uses (core/imgproc/imgcodecs) -
    # ${OPENCV_LIBRARIES} wholesale drags in opencv_viz and its VTK
    # dependency (351 unresolved vtk:: symbols - observed).
    string(REGEX MATCHALL
        "/[^ \"]*libopencv_(core|imgproc|imgcodecs)\\.so[^ \"]*"
        _havel_opencv_candidates "${_havel_dependency_link_line}")
    set(_havel_opencv_libraries "")
    foreach(_library IN LISTS _havel_opencv_candidates)
        if(EXISTS "${_library}")
            list(APPEND _havel_opencv_libraries "${_library}")
        endif()
    endforeach()
    if(_havel_opencv_libraries)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${_havel_opencv_libraries})
    elseif(OPENCV_FOUND)
        foreach(_cvlib opencv_core opencv_imgproc opencv_imgcodecs)
            if(";${OPENCV_LIBRARIES};" MATCHES ";${_cvlib};")
                target_link_libraries(${PROJECT_NAME} PRIVATE ${_cvlib})
            endif()
        endforeach()
    endif()
    # Same conditional logic for OCR: archives built with HAVE_TESSERACT
    # reference tesseract::/leptonica symbols (the monorepo's own link
    # carries -ltesseract -lleptonica).
    pkg_check_modules(TESSERACT tesseract)
    pkg_check_modules(LEPTONICA leptonica)
    if(TESSERACT_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE tesseract)
    endif()
    if(LEPTONICA_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE leptonica)
    endif()
    # The monorepo's language archive embeds the ORC JIT when its tree is
    # configured with ENABLE_LLVM=ON; pulled archive members reference
    # llvm:: symbols (847 unresolved refs - observed). Mirror the
    # monorepo's own link: llvm-config --libs all + --system-libs.
    find_program(LLVM_CONFIG_EXE llvm-config)
    if(LLVM_CONFIG_EXE)
        execute_process(COMMAND ${LLVM_CONFIG_EXE} --libdir
            OUTPUT_VARIABLE _llvm_libdir OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND ${LLVM_CONFIG_EXE} --libs all
            OUTPUT_VARIABLE _llvm_libs OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND ${LLVM_CONFIG_EXE} --system-libs
            OUTPUT_VARIABLE _llvm_syslibs OUTPUT_STRIP_TRAILING_WHITESPACE)
        separate_arguments(_llvm_libs)
        separate_arguments(_llvm_syslibs)
        if(_llvm_libdir)
            target_link_directories(${PROJECT_NAME} PRIVATE ${_llvm_libdir})
        endif()
        target_link_libraries(${PROJECT_NAME} PRIVATE ${_llvm_libs} ${_llvm_syslibs})
    else()
        message(STATUS "llvm-config not found - archive LLVM refs, if any, stay unresolved")
    endif()
else()
    if(ENABLE_HAVEL_LANG)
        message(STATUS
            "Havel language embedding: compatible sibling archives not found - "
            "building without script support")
    endif()
endif()

# Phase Two embed test (signed off 2026-12-08): HavelEngine must work
# from an arbitrary embedding host - no compositor, no C API, no stubs.
# This is the gate for every Phase Two adapter. Re-run after any change
# to the Havel dependency (fetch, pin bump, archive rebuild).
if(HAVEL_EMBED_AVAILABLE)
    add_executable(test-havel-embed tests/embed/test_havel_engine_embed.cpp)
    # The Havel archives are C++23; a C++17 TU including their headers
    # fails on std::span and the fmt formatter specialization.
    set_target_properties(test-havel-embed PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
    target_compile_definitions(test-havel-embed PRIVATE
        ENABLE_HAVEL_LANG
        ENABLE_MODULE_PLUGINS
        HAVE_LIBFFI
        HAVE_OPENCV
        HAVE_READLINE
    )
    target_include_directories(test-havel-embed PRIVATE
        "${HAVEL_SOURCE_DIR}/src"
        "${HAVEL_SOURCE_DIR}/src/include"
        "${HAVEL_SOURCE_DIR}/include"
        "${HAVEL_SOURCE_DIR}/src/havel-lang"
    )
    target_link_libraries(test-havel-embed PRIVATE
        -Wl,--start-group
        "${HAVEL_CORE_LIB}"
        "${HAVEL_RUNTIME_LIB}"
        "${HAVEL_COMPILER_LIB}"
        $<$<BOOL:${HAVEL_WAYLAND_PROTOS_LIB}>:${HAVEL_WAYLAND_PROTOS_LIB}>
        -Wl,--end-group
        pthread dl m crypto ssl readline
        X11 Xrandr Xinerama Xext Xi Xtst SM ICE
        ffi wayland-client dbus-1 asound pcre2-8 pcre2-16
    )
    # Mirror the archive-matching dependency links (yaml/zip/opencv/
    # tesseract/fmt/archive/xkbcommon) from the dependency's own link line.
    get_filename_component(_embed_havel_dir "${HAVEL_CORE_LIB}" DIRECTORY)
    set(_embed_dep_link "${_embed_havel_dir}/CMakeFiles/havel.dir/link.txt")
    set(_embed_dep_line "")
    if(EXISTS "${_embed_dep_link}")
        file(STRINGS "${_embed_dep_link}" _embed_dep_line)
    endif()
    foreach(_pat "libyaml-cpp[.]so" "libopencv_(core|imgproc|imgcodecs)[.]so" "libfmt[.]so" "libzip[.]so")
        string(REGEX MATCHALL "/[^ \"]*${_pat}[^ \"]*" _cand "${_embed_dep_line}")
        foreach(_lib IN LISTS _cand)
            if(EXISTS "${_lib}")
                target_link_libraries(test-havel-embed PRIVATE "${_lib}")
            endif()
        endforeach()
    endforeach()
    find_library(HAVEL_EMBED_TESSERACT NAMES tesseract)
    if(HAVEL_EMBED_TESSERACT)
        target_link_libraries(test-havel-embed PRIVATE "${HAVEL_EMBED_TESSERACT}")
    endif()
    find_library(HAVEL_EMBED_ARCHIVE NAMES archive)
    if(HAVEL_EMBED_ARCHIVE)
        target_link_libraries(test-havel-embed PRIVATE "${HAVEL_EMBED_ARCHIVE}")
    endif()
    find_library(HAVEL_EMBED_XKBCOMMON NAMES xkbcommon)
    if(HAVEL_EMBED_XKBCOMMON)
        target_link_libraries(test-havel-embed PRIVATE "${HAVEL_EMBED_XKBCOMMON}")
    endif()
    find_library(HAVEL_EMBED_FMT NAMES fmt)
    if(HAVEL_EMBED_FMT)
        target_link_libraries(test-havel-embed PRIVATE "${HAVEL_EMBED_FMT}")
    endif()
    if(TARGET havel_lang_dependency)
        add_dependencies(test-havel-embed havel_lang_dependency)
    endif()
endif()

# Link with wlroots bridge library and other libraries
# wayland-client: the bridge's persistent self-injection keyboard is a
# wayland CLIENT of the compositor's own socket (wl_display_connect) -
# needed whether or not the language embed links.
pkg_check_modules(WAYLAND_CLIENT REQUIRED wayland-client)
target_link_libraries(${PROJECT_NAME} PRIVATE
    wlr_bridge
    ${WAYLAND_SERVER_LIBRARIES}
    ${WAYLAND_CLIENT_LIBRARIES}
    ${XKB_LIBRARIES}
    ${PIXMAN_LIBRARIES}
    ${FMT_LIBRARIES}
    ${FREETYPE_LIBRARIES}
    ${PAM_LIBRARIES}
    ${PNG_LIBRARIES}
    ${CURL_LIBRARIES}
    ${GLIB_LIBRARIES}
    nlohmann_json::nlohmann_json
)
# HAVE_LIBRSVG gates the SVG rasterization branch in AppIconLoader.
if(RSVG_FOUND)
    target_compile_definitions(${PROJECT_NAME} PRIVATE HAVE_LIBRSVG)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${RSVG_LIBRARIES})
endif()

# Set library directories
target_link_directories(${PROJECT_NAME} PRIVATE
    ${WAYLAND_SERVER_LIBRARY_DIRS}
    ${WLROOTS_LIBRARY_DIRS}
    ${XKB_LIBRARY_DIRS}
    ${PIXMAN_LIBRARY_DIRS}
    ${FMT_LIBRARY_DIRS}
)

# Compiler flags
target_compile_options(${PROJECT_NAME} PRIVATE
    ${WAYLAND_SERVER_CFLAGS_OTHER}
    ${WLROOTS_CFLAGS_OTHER}
    ${XKB_CFLAGS_OTHER}
    ${PIXMAN_CFLAGS_OTHER}
    ${FMT_CFLAGS_OTHER}
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-c99-extensions
)

# Set output directory
set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME "havel-wm"
)
# Sanitizers are Debug-only (see also: build.sh modes). Toggled off via
# -DENABLE_ASAN=OFF: the sandbox's exec layer has been observed placing
# sanitizer-linked PIEs at 0x100000000 - inside ASan's fixed shadow range
# [0x7fff7000,0x10007fff7fff] - which aborts at ASan init before main
# (sanitizers issue #856, "shadow range interleaves"). Non-sanitized
# builds are placement-immune.
option(ENABLE_ASAN "Enable address+undefined sanitizers" ON)
if(ENABLE_ASAN)
    target_compile_options(${PROJECT_NAME}  PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${PROJECT_NAME} PRIVATE -fsanitize=address,undefined)
endif()
# The embed test links the sibling's Debug archives, which carry the same
# sanitizer runtime as the compositor itself.
if(ENABLE_ASAN AND TARGET test-havel-embed)
    target_compile_options(test-havel-embed PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(test-havel-embed PRIVATE -fsanitize=address,undefined)
endif()
# Install targets
install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION bin
)

# Install session file
install(FILES havel-wm.desktop
    DESTINATION share/wayland-sessions
)

# REPL: plain stdio binary, no Qt dependency
add_subdirectory(src/shell/repl)
install(TARGETS havel-repl
    RUNTIME DESTINATION bin
)

# Build panel if Qt6 is available
if(PANEL_ENABLED)
    add_subdirectory(src/shell/panel)

    # Install panel target
    install(TARGETS havel-panel
        RUNTIME DESTINATION bin
    )

    # Build file manager
    add_subdirectory(src/shell/filemanager)

    # Build terminal
    add_subdirectory(src/shell/terminal)

    # Build screenshot
    add_subdirectory(src/shell/screenshot)

    # Build text editor
    add_subdirectory(src/shell/texteditor)

    # REMOVED: Broken agent-generated apps that don't work
    # - gamelauncher (deleted)
    # - dictionary (deleted) 
    # - updater (deleted)
    # - videoplayer (deleted)

    # Build and install settings
    add_subdirectory(src/shell/settings)

    # Build and install lock screen
    add_subdirectory(src/shell/lockscreen)

    # xdg-desktop-portal backend (standalone process; see its own
    # CMakeLists for why it must not live inside the compositor).
    if(WAYLAND_PROTOCOLS_DIR)
        add_subdirectory(tools/portal)
    endif()

    # Font module test: bitmap (generated BDF) + vector (installed TTF)
    # faces through the one FreeType path, plus honest-failure checks.
    add_executable(test-font tests/test_font.cpp src/ui/font/Font.cpp)
    target_include_directories(test-font PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
        ${FREETYPE_INCLUDE_DIRS}
    )
    target_link_libraries(test-font PRIVATE ${FREETYPE_LIBRARIES})
    # Font.cpp uses the logger for its one-time face/failure reports.
    target_sources(test-font PRIVATE src/utils/Logger.c)

    # Build utilities test
    add_executable(test-utilities tests/test_utilities.c)
    target_include_directories(test-utilities PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
    )
    target_link_libraries(test-utilities m)
endif()
