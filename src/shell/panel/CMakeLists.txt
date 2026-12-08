cmake_minimum_required(VERSION 3.16)
project(havel-panel CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Find Qt6
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

# Find IPC socket headers
set(HAVEL_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# Panel executable
add_executable(havel-panel
    main.cpp
    PanelWindow.cpp
    WindowButton.cpp
    IPCClient.cpp
    AppLauncher.cpp
    LauncherWindow.cpp
)

target_include_directories(havel-panel PRIVATE
    ${HAVEL_INCLUDE_DIR}/src/shell/include
)

target_link_libraries(havel-panel PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

# Install
install(TARGETS havel-panel RUNTIME DESTINATION bin)

# Panel IPC client test: the panel's own client against a live
# compositor (the panel talks to the compositor over this socket).
add_executable(test-panel-ipc
    ${CMAKE_SOURCE_DIR}/tests/test_panel_ipc.cpp
    IPCClient.cpp
    IPCClient.hpp
)
set_target_properties(test-panel-ipc PROPERTIES AUTOMOC ON)
target_include_directories(test-panel-ipc PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(test-panel-ipc PRIVATE
    Qt6::Core
    Qt6::Network
)

