@echo off
setlocal
cd /d "%~dp0"

echo [1/2] Compiling IWBTGR PSP Win32 Preview (MinGW g++ C++14)...
g++ -O2 -std=c++14 -Wall -Wextra -DIWBTGR_PLATFORM_WIN32 ^
    src\main.cpp ^
    src\core\assets.cpp ^
    src\core\bosses.cpp ^
    src\core\bot.cpp ^
    src\core\collision.cpp ^
    src\core\engine.cpp ^
    src\core\tas.cpp ^
    src\core\tas_solver.cpp ^
    src\platform\win32_platform.cpp ^
    -lgdi32 -luser32 -lwinmm ^
    -o iwbtgr_psp_preview.exe

if errorlevel 1 (
    echo BUILD FAILED!
    exit /b 1
)

echo [2/2] Build succeeded: iwbtgr_psp_preview.exe
echo Run iwbtgr_psp_preview.exe to play, or iwbtgr_psp_preview.exe --headless-test to verify.
