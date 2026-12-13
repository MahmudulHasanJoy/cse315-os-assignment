@echo off
REM Problem B: Screen Edge Cursor Prison (Win32 API)
REM Build with MinGW-w64 on Windows:
REM   gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
REM
REM Cross-compile from Linux (Kali):
REM   x86_64-w64-mingw32-gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows

gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
if errorlevel 1 (
    echo Build failed. Make sure MinGW-w64 gcc is installed.
    pause
    exit /b 1
)
echo Build successful: cursor_prison.exe