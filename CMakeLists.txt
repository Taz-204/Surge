cmake_minimum_required(VERSION 3.20)
project(VortexScripting LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Point this at an existing Luau checkout to skip the download, e.g.
#   cmake -DLUAU_SOURCE_DIR=C:/src/luau ..
# Pin VORTEX_LUAU_TAG to the exact Luau version Vortex.exe ships with.
set(LUAU_SOURCE_DIR "" CACHE PATH "Path to an existing Luau source checkout (optional)")
set(VORTEX_LUAU_TAG "0.745" CACHE STRING "Luau git tag or commit to fetch when LUAU_SOURCE_DIR is empty")

include(FetchContent)
if(LUAU_SOURCE_DIR)
    FetchContent_Declare(luau SOURCE_DIR ${LUAU_SOURCE_DIR})
else()
    FetchContent_Declare(luau
        GIT_REPOSITORY https://github.com/luau-lang/luau.git
        GIT_TAG        ${VORTEX_LUAU_TAG}
        GIT_SHALLOW    TRUE)
endif()

# Only the VM and compiler are needed; skip Luau's own CLI and tests.
set(LUAU_BUILD_CLI   OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(luau)

add_library(vortex_scripting STATIC
    src/scripting/VMManager.cpp
    src/scripting/BindingRegistry.cpp
    src/bindings/CoreBindings.cpp
)
target_include_directories(vortex_scripting PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(vortex_scripting PUBLIC Luau.VM Luau.Compiler)

set(HOST_SOURCES
    src/main.cpp
    src/SelfTest.cpp
    src/Console.cpp
)

if(WIN32)
    list(APPEND HOST_SOURCES src/gui/GuiApp.cpp)
    # WIN32 builds a windowed app (no console window on double-click).
    add_executable(vortex_script_host WIN32 ${HOST_SOURCES})
    target_link_libraries(vortex_script_host PRIVATE vortex_scripting comctl32 comdlg32 gdi32 user32)
else()
    add_executable(vortex_script_host ${HOST_SOURCES})
    target_link_libraries(vortex_script_host PRIVATE vortex_scripting)
endif()
