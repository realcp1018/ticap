#include "tray.h"
#include <shellapi.h>
#include "record_overlay.h"
#include "app_messages.h"
#include "language.h"
#include "resources/resource.h"
#include "ticap_version.h"

static NOTIFYICONDATAW tray = { .cbSize = sizeof(NOTIFYICONDATAW) };
static UINT taskbarCreated;

// Use the app icon at taskbar scale and add a recording badge only while active.
static HICON trayIcon(BOOL active) {
    int size = GetSystemMetrics(SM_CXSMICON);
    HICON icon = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_TICAP),
                            IMAGE_ICON, size, size, 0);
    ICONINFO info;
    if (!active || !GetIconInfo(icon, &info))
        return icon;

    BITMAP bm;
    if (GetObjectW(info.hbmColor, sizeof(bm), &bm) && bm.bmBitsPixel == 32) {
        LONG bytes = bm.bmWidthBytes * bm.bmHeight;
        DWORD *pixels = HeapAlloc(GetProcessHeap(), 0, bytes);
        if (pixels && GetBitmapBits(info.hbmColor, bytes, pixels) == bytes) {
            int radius = max(3, size / 5);
            int border = max(1, size / 16);
            int center = size - radius - border;
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    int dx = x - center, dy = y - center;
                    int d = dx * dx + dy * dy;
                    if (d <= (radius + border) * (radius + border))
                        pixels[y * size + x] = d <= radius * radius ? 0xffff424b : 0xff071638;
                }
            }
            if (SetBitmapBits(info.hbmColor, bytes, pixels) == bytes) {
                HICON marked = CreateIconIndirect(&info);
                if (marked) {
                    DestroyIcon(icon);
                    icon = marked;
                }
            }
        }
        if (pixels)
            HeapFree(GetProcessHeap(), 0, pixels);
    }
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    return icon;
}

// Keep the tray description in sync with the UI language and recording state.
static void setTrayTip(BOOL active) {
    lstrcpynW(tray.szTip, active ? UI(RECORDING_TRAY_TIP) : UI(WIN_DESCRIPTION), ARRAYSIZE(tray.szTip));
}

// Keep the tray icon and tooltip in sync with recording state.
void updateTray(BOOL active) {
    HICON previous = tray.hIcon;
    tray.hIcon = trayIcon(active);
    setTrayTip(active);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
    DestroyIcon(previous);
}

// Install the notification icon and remember Explorer's restart message.
BOOL createTray(HWND hwnd) {
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    tray.hWnd = hwnd;
    tray.uID = 1;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = TRAY_MESSAGE;
    tray.hIcon = trayIcon(FALSE);
    setTrayTip(FALSE);
    return Shell_NotifyIconW(NIM_ADD, &tray);
}

// Restore the icon when Explorer recreates the taskbar.
void restoreTray(UINT msg) {
    if (taskbarCreated && msg == taskbarCreated)
        Shell_NotifyIconW(NIM_ADD, &tray);
}

// Release the notification icon on exit.
void removeTray(void) {
    Shell_NotifyIconW(NIM_DELETE, &tray);
    DestroyIcon(tray.hIcon);
}

// Update the localized tip without replacing the icon.
void refreshTrayTip(BOOL active) {
    setTrayTip(active);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

// Show the saved file location when clipboard access failed.
void notifyCopyFailure(const WCHAR *path, BOOL displayChanged) {
    tray.uFlags |= NIF_INFO;
    tray.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    lstrcpynW(tray.szInfoTitle, displayChanged ? UI(DISPLAY_CHANGED_COPY_FAILED) : UI(RECORDING_COPY_FAILED),
              ARRAYSIZE(tray.szInfoTitle));
    lstrcpynW(tray.szInfo, path, ARRAYSIZE(tray.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &tray);
    tray.uFlags &= ~NIF_INFO;
}

// Offer exit only when the menu was opened from the notification area.
void showMenu(HWND hwnd, BOOL fromTray, BOOL active) {
    POINT p;
    GetCursorPos(&p);
    HMENU popup = CreatePopupMenu();
    UINT disabled = active ? MF_GRAYED : 0;
    if (fromTray) {
        AppendMenuW(popup, MF_STRING | MF_GRAYED, 0, L"TiCap " TICAP_VERSION);
        AppendMenuW(popup, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(popup, MF_STRING | disabled, TOGGLE, IsWindowVisible(hwnd) ? UI(HIDE_TOOLBAR) : UI(SHOW_TOOLBAR));
    if (!fromTray)
        AppendMenuW(popup, MF_STRING | disabled, RESET_POSITION, UI(RESET_POSITION));
    else {
        HMENU language = CreatePopupMenu();
        for (int i = 0; i < TC_LANGUAGE_COUNT; ++i)
            AppendMenuW(language, MF_STRING, LANGUAGE_FIRST + i, tcStrings[i][TC_TEXT_LANGUAGE_NAME]);
        CheckMenuRadioItem(language, 0, TC_LANGUAGE_COUNT - 1, tcLanguage, MF_BYPOSITION);
        if (language && !AppendMenuW(popup, MF_POPUP | disabled, (UINT_PTR)language, UI(LANGUAGE)))
            DestroyMenu(language);
        AppendMenuW(popup, MF_STRING | disabled, SETTINGS, UI(SETTINGS));
        if (active && !recordBarVisible())
            AppendMenuW(popup, MF_STRING, RECORD, UI(WIN_STOP_AND_SAVE));
        AppendMenuW(popup, MF_SEPARATOR, 0, NULL);
        AppendMenuW(popup, MF_STRING, QUIT, UI(QUIT));
    }
    SetForegroundWindow(hwnd);
    TrackPopupMenu(popup, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, NULL);
    DestroyMenu(popup);
    PostMessageW(hwnd, WM_NULL, 0, 0);
}
