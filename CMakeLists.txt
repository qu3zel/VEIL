cmake_minimum_required(VERSION 3.20)
project(VEIL VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(VEIL_SOURCES
    src/main.cpp
    src/core/manifest.cpp
    src/core/window_tracker.cpp
    src/core/desktop_ops.cpp
    src/core/selftest.cpp
    src/ui/d2d_renderer.cpp
    src/ui/shield_overlay.cpp
    src/ui/themed_dialogs.cpp
    src/ui/floating_pill.cpp
    src/ui/tray_icon.cpp
    src/ui/main_window.cpp
)

if(MSVC)
    list(APPEND VEIL_SOURCES res/app.rc)
else()
    enable_language(RC)
    list(APPEND VEIL_SOURCES res/icon.rc)
endif()

add_executable(VEIL WIN32 ${VEIL_SOURCES})
target_include_directories(VEIL PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/res)

target_compile_definitions(VEIL PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    set_property(TARGET VEIL PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(VEIL PRIVATE /W4 /WX /utf-8 /Os /O2 /EHsc)
    target_link_options(VEIL PRIVATE /OPT:REF /OPT:ICF)
else()
    target_compile_options(VEIL PRIVATE
        -Os
        -fno-rtti
        -ffunction-sections
        -fdata-sections
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Werror
    )
    target_link_options(VEIL PRIVATE
        -s
        -municode
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--gc-sections
        -Wl,--as-needed
    )
endif()

target_link_libraries(VEIL PRIVATE
    user32
    gdi32
    dwmapi
    d2d1
    dwrite
    windowscodecs
    shell32
    advapi32
    ole32
    uuid
)
