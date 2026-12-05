@echo off
setlocal enabledelayedexpansion

set "MODE=auto"
set "RUN_SELFTEST=0"
for %%A in (%*) do (
    if /I "%%~A"=="msvc" set "MODE=msvc"
    if /I "%%~A"=="mingw" set "MODE=mingw"
    if /I "%%~A"=="selftest" set "RUN_SELFTEST=1"
    if /I "%%~A"=="clean" (
        if exist build rmdir /s /q build
        if exist VEIL.exe del /q VEIL.exe
        echo [VEIL] Cleaned build artifacts.
        exit /b 0
    )
)

if not exist build mkdir build

set "SOURCES=src\main.cpp src\core\manifest.cpp src\core\window_tracker.cpp src\core\desktop_ops.cpp src\core\selftest.cpp src\ui\d2d_renderer.cpp src\ui\shield_overlay.cpp src\ui\themed_dialogs.cpp src\ui\floating_pill.cpp src\ui\tray_icon.cpp src\ui\main_window.cpp"

if "%MODE%"=="auto" (
    where cl >nul 2>&1
    if !errorlevel! equ 0 (
        set "MODE=msvc"
    ) else (
        where g++ >nul 2>&1
        if !errorlevel! equ 0 (
            set "MODE=mingw"
        ) else (
            echo [VEIL] ERROR: Neither cl.exe ^(MSVC^) nor g++.exe ^(MinGW-w64^) was found in PATH.
            exit /b 1
        )
    )
)

if "%MODE%"=="msvc" (
    echo [VEIL] Building with MSVC ^(cl.exe + rc.exe^)...
    rc /nologo /fo build\app.res res\app.rc
    if errorlevel 1 exit /b 1

    cl /nologo /std:c++17 /O2 /Os /GL /MT /EHsc /W4 /WX /utf-8 ^
       /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 ^
       /Isrc %SOURCES% build\app.res ^
       /Fe:VEIL.exe /Fo:build\ ^
       /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF ^
       user32.lib gdi32.lib dwmapi.lib d2d1.lib dwrite.lib windowscodecs.lib shell32.lib advapi32.lib ole32.lib uuid.lib
    if errorlevel 1 exit /b 1
) else (
    echo [VEIL] Building with MinGW-w64 ^(g++ + windres^)...
    windres -I res res\icon.rc -O coff -o build\icon.res
    if errorlevel 1 exit /b 1

    g++ -std=c++17 -Os -s -fno-rtti -ffunction-sections -fdata-sections ^
        -Wall -Wextra -Wpedantic -Wshadow -Werror ^
        -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 ^
        -Isrc %SOURCES% build\icon.res ^
        -mwindows -municode -static -static-libgcc -static-libstdc++ ^
        -Wl,--gc-sections -Wl,--as-needed ^
        -luser32 -lgdi32 -ldwmapi -ld2d1 -ldwrite -lwindowscodecs -lshell32 -ladvapi32 -lole32 -luuid ^
        -o VEIL.exe
    if errorlevel 1 exit /b 1
)

for %%F in (VEIL.exe) do echo [VEIL] Build succeeded: VEIL.exe ^(%%~zF bytes^)

if "%RUN_SELFTEST%"=="1" (
    echo [VEIL] Running --selftest...
    VEIL.exe --selftest
    exit /b !errorlevel!
)
exit /b 0
