cmake_minimum_required(VERSION 3.20)
project(VortexScripting LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Point this at an existing Luau checkout to skip the download, e.g.
#   cmake -DLUAU_SOURCE_DIR=C:/src/luau ..
# Pin VORTEX_LUAU_TAG to the exact Luau version Vortex.exe ships with.
set(LUAU_SOURCE_DIR "" CACHE PATH "Path to an existing Luau source checkout (optional)")
set(VORTEX_LUAU_TAG "0.745" CACHE STRING "Luau git tag or commit to fetch when LUAU_SOURCE_DIR is empty")
set(JSON_SOURCE_DIR "" CACHE PATH "Path to an existing nlohmann/json checkout (optional)")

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

# nlohmann/json 3.11.3 for the IPC protocol.
if(JSON_SOURCE_DIR)
    FetchContent_Declare(nlohmann_json SOURCE_DIR ${JSON_SOURCE_DIR})
else()
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
endif()
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

add_library(vortex_scripting STATIC
    src/scripting/VMManager.cpp
    src/scripting/BindingRegistry.cpp
    src/bindings/CoreBindings.cpp
    src/plugins/PluginBinding.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginConfig.cpp
    src/ipc/LineChannel.cpp
    src/ipc/Session.cpp
)
# include/ holds the public plugin ABI (vortex/plugin_api.h) for plugin authors.
target_include_directories(vortex_scripting PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(vortex_scripting PUBLIC Luau.VM Luau.Compiler nlohmann_json::nlohmann_json)

set(HOST_SOURCES
    src/main.cpp
    src/SelfTest.cpp
    src/Console.cpp
    src/ServeMode.cpp
)

if(WIN32)
    list(APPEND HOST_SOURCES src/gui/GuiApp.cpp src/ipc/PipeServer.cpp)
    # WIN32 builds a windowed app (no console window on double-click).
    add_executable(vortex_script_host WIN32 ${HOST_SOURCES})
    target_link_libraries(vortex_script_host PRIVATE vortex_scripting comctl32 comdlg32 gdi32 user32 bcrypt)

    # Sample plugin: copied to <exe folder>/plugins/ after each build.
    add_library(vortex_sample_plugin SHARED plugins/sample/sample_plugin.cpp)
    target_include_directories(vortex_sample_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_dependencies(vortex_script_host vortex_sample_plugin)
    add_custom_command(TARGET vortex_script_host POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:vortex_script_host>/plugins
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:vortex_sample_plugin>
                $<TARGET_FILE_DIR:vortex_script_host>/plugins/)
else()
    add_executable(vortex_script_host ${HOST_SOURCES})
    target_link_libraries(vortex_script_host PRIVATE vortex_scripting)
endif()
