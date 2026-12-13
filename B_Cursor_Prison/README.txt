# Problem B: Screen Edge Cursor Prison (Win32 API)
# Cannot compile or run on Linux natively.
#
# Cross-compile from Kali Linux terminal (produces Windows .exe):
#   sudo apt update
#   sudo apt install mingw-w64
#   x86_64-w64-mingw32-gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
#
# Build natively on Windows (MinGW-w64 or MSVC):
#   gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
#
# Usage:
#   cursor_prison.exe
#   - Confines cursor to centered 50% box when target window (default: Notepad) is active
#   - Ctrl + Shift + Q = emergency exit, unlocks cursor
#
# Edit TARGET_TITLE in cursor_prison.c to match your target app window title.
#
# NOTE: You can cross-compile the .exe on Linux, but you cannot truly test the
# cursor confinement (ClipCursor/GetCursorPos) on Linux. Test on Windows for the viva.