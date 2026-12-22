# [ZeroLabs] 2026-11-26 - Turret Control, native version: C++17, Dear ImGui over SDL3's renderer (the same stack
# as the Dirge of Cerberus launcher), Win32 for the tray, HID, hooks and raw input. One static exe, no runtime.
cmake_minimum_required(VERSION 3.24)
project(TurretControl LANGUAGES C CXX)

# Static C runtime, so the exe runs on a PC without the Visual C++ runtime installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
# [ZeroLabs] 2026-11-26 - Source archives of the release tags, not git clones: a clone leaves a .git folder in
# build\_deps, and VS Code listed those as repositories in Source Control.
FetchContent_Declare(sdl3
    URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.18.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(sdl3 imgui)

add_library(turret_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(turret_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(turret_imgui PUBLIC SDL3::SDL3-static)

# [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget and its manifest
add_executable(TurretControl WIN32
    src/main.cpp
    src/log.cpp
    src/settings.cpp
    src/hid.cpp
    src/spectrum.cpp
    src/input_bridge.cpp
    src/device.cpp
    src/tray.cpp
    src/widget.cpp
    src/ui.cpp
    src/panel.cpp
    res/TurretControl.manifest
    res/TurretControl.rc)
target_compile_features(TurretControl PRIVATE cxx_std_17)
target_compile_definitions(TurretControl PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(TurretControl PRIVATE turret_imgui hid setupapi gdiplus shell32 ole32 oleaut32 dwrite uuid advapi32 user32
    comctl32 dwmapi)
