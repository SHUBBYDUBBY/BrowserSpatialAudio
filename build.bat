@echo off
setlocal
cd /d "%~dp0"

echo Building BrowserSpatialAudio.exe (Native Win32 C++17, zero external DLL dependencies)...
g++ -std=c++17 -Os -s -municode -mwindows -Wall -Wextra ^
    -static -static-libgcc -static-libstdc++ ^
    src\main.cpp src\config.cpp src\smtc_helper.cpp src\window_tracker.cpp src\audio_engine.cpp ^
    -o BrowserSpatialAudio.exe ^
    -lole32 -luuid -ldwmapi -lshell32 -luser32 -lgdi32 -ladvapi32

if %ERRORLEVEL% NEQ 0 (
    echo Build FAILED!
    exit /b %ERRORLEVEL%
)

for %%A in (BrowserSpatialAudio.exe) do echo Build OK: %%~nxA (%%~zA bytes)
endlocal
