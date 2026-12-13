/*
 * Problem B: Screen Edge Cursor Prison (Win32 API)
 * CSE315 / CSC413 Design of Operating Systems, Programming Assignment Autumn 2026
 *
 * Background Windows utility that confines the mouse cursor inside a centered
 * safe-zone rectangle (50% of primary monitor) when a target application window
 * is active. Ctrl+Shift+Q unlocks the cursor and exits.
 *
 * Cross-compile from Linux (Kali):
 *   x86_64-w64-mingw32-gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
 *
 * Build on Windows (MinGW):
 *   gcc cursor_prison.c -o cursor_prison.exe -luser32 -lgdi32 -mwindows
 */

#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define HOTKEY_ID 1
#define POLL_MS   10   /* loop sleep to avoid 100% CPU */

/* Target application: partial match on window title. Edit as needed. */
#define TARGET_TITLE "Notepad"

/* Safe zone: centered box = 50% of primary monitor width/height. */
static RECT g_safe_zone;
static BOOL g_confining = FALSE;
static volatile BOOL g_running = TRUE;

/* Hidden message-only window so RegisterHotKey has a window handle. */
static HWND g_hwnd = NULL;

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_HOTKEY && wParam == HOTKEY_ID) {
        g_running = FALSE;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* Compute the centered 50% bounding box on the primary monitor. */
static void update_safe_zone(void)
{
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int w = sw / 2;
    int h = sh / 2;
    g_safe_zone.left   = (sw - w) / 2;
    g_safe_zone.top    = (sh - h) / 2;
    g_safe_zone.right  = g_safe_zone.left + w;
    g_safe_zone.bottom = g_safe_zone.top + h;
}

/* Return TRUE if the foreground window title contains TARGET_TITLE. */
static BOOL target_active(void)
{
    HWND fg = GetForegroundWindow();
    if (!fg) return FALSE;
    char title[256] = {0};
    GetWindowTextA(fg, title, sizeof(title) - 1);
    return strstr(title, TARGET_TITLE) != NULL;
}

/* Push the cursor back inside the safe zone by 10 pixels if it crossed out. */
static void nudge_cursor_inward(void)
{
    POINT pt;
    if (!GetCursorPos(&pt)) return;

    int nx = pt.x, ny = pt.y;
    int moved = 0;

    if (pt.x < g_safe_zone.left) { nx = g_safe_zone.left + 10; moved = 1; }
    if (pt.x > g_safe_zone.right) { nx = g_safe_zone.right - 10; moved = 1; }
    if (pt.y < g_safe_zone.top) { ny = g_safe_zone.top + 10; moved = 1; }
    if (pt.y > g_safe_zone.bottom) { ny = g_safe_zone.bottom - 10; moved = 1; }

    if (moved) SetCursorPos(nx, ny);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
    /* Register a window class for our message-only window. */
    WNDCLASSEXA wc = {0};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = "CursorPrisonClass";
    if (!RegisterClassExA(&wc)) {
        fprintf(stderr, "RegisterClassEx failed\n");
        return 1;
    }

    /* Create a message-only window (no UI). */
    g_hwnd = CreateWindowExA(0, "CursorPrisonClass", "CursorPrison",
                             0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInstance, NULL);
    if (!g_hwnd) {
        fprintf(stderr, "CreateWindowEx failed\n");
        return 1;
    }

    /* Register global hotkey: Ctrl + Shift + Q. */
    if (!RegisterHotKey(g_hwnd, HOTKEY_ID, MOD_CONTROL | MOD_SHIFT, 'Q')) {
        fprintf(stderr, "RegisterHotKey failed (Ctrl+Shift+Q may already be taken)\n");
    }

    update_safe_zone();
    printf("Cursor Prison running. Target window: '%s'. Press Ctrl+Shift+Q to exit.\n", TARGET_TITLE);

    /* Main loop: pump messages + monitor foreground window. */
    while (g_running) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_running = FALSE; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        if (target_active()) {
            if (!g_confining) {
                ClipCursor(&g_safe_zone);   /* confine */
                g_confining = TRUE;
            }
            nudge_cursor_inward();          /* belt-and-suspenders push-back */
        } else {
            if (g_confining) {
                ClipCursor(NULL);           /* release */
                g_confining = FALSE;
            }
        }

        Sleep(POLL_MS);   /* prevents 100% CPU on one core */
    }

    /* Clean exit: always release the cursor and unregister the hotkey. */
    ClipCursor(NULL);
    UnregisterHotKey(g_hwnd, HOTKEY_ID);
    if (g_hwnd) DestroyWindow(g_hwnd);

    printf("Cursor Prison exited cleanly.\n");
    return 0;
}