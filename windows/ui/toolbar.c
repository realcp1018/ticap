#include "toolbar.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include "toolbar_style.h"
#include "app_messages.h"
#include "language.h"
#include "resources/resource.h"
#include "settings/settings.h"

enum { WIDTH = FLOAT_WIDTH, HEIGHT = TOOLBAR_HEIGHT, CENTER = WIDTH / 2, STEP = 31,
       SHOT_X = CENTER - STEP / 2, RECORD_X = SHOT_X + STEP, TASKBAR_GAP = 2 };
static int dpi;
static int hover;
static HWND tooltip;
static POINT grip;
static int gripDpi;
static HMONITOR taskbarDisplay;
static RECT taskbar;

// Convert logical dimensions to the monitor's physical pixels.
static int px(int n) {
    return MulDiv(n, dpi, 96);
}

// The shell reports the main taskbar. Look up the secondary bar on other displays.
static RECT taskbarRect(HMONITOR monitor, DWORD flags) {
    APPBARDATA data = {.cbSize = sizeof(data)};
    if (flags & MONITORINFOF_PRIMARY) {
        if (SHAppBarMessage(ABM_GETTASKBARPOS, &data))
            return data.rc;
    } else {
        HWND bar = NULL;
        while ((bar = FindWindowExW(NULL, bar, L"Shell_SecondaryTrayWnd", NULL)) != NULL)
            if (MonitorFromWindow(bar, MONITOR_DEFAULTTONULL) == monitor && GetWindowRect(bar, &data.rc))
                return data.rc;
    }
    return (RECT){0};
}

// Add a gap only along the taskbar, leaving other docked windows and edges alone.
static void placeToolbar(HWND hwnd, HMONITOR monitor, int x, int y) {
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info))
        return;
    if (taskbarDisplay != monitor) {
        taskbar = taskbarRect(monitor, info.dwFlags);
        taskbarDisplay = monitor;
    }
    int w = px(WIDTH), h = px(HEIGHT), gap = px(TASKBAR_GAP);
    if (!IsRectEmpty(&taskbar)) {
        if (taskbar.right <= info.rcWork.left)
            info.rcWork.left = max(info.rcWork.left, taskbar.right + gap);
        else if (taskbar.left >= info.rcWork.right)
            info.rcWork.right = min(info.rcWork.right, taskbar.left - gap);
        else if (taskbar.bottom <= info.rcWork.top)
            info.rcWork.top = max(info.rcWork.top, taskbar.bottom + gap);
        else if (taskbar.top >= info.rcWork.bottom)
            info.rcWork.bottom = min(info.rcWork.bottom, taskbar.top - gap);
    }
    ToolbarPoint p = toolbarFit(toolbarRect(info.rcWork), x, y, w, h);
    SetWindowPos(hwnd, NULL, (int)p.x, (int)p.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Give each toolbar its own native tooltip with the same hover delay.
HWND createToolbarTips(HWND hwnd) {
    HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOFADE, 0, 0, 0, 0,
        hwnd, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(tips, TTM_SETDELAYTIME, TTDT_INITIAL, 350);
    return tips;
}

// Match the native tooltip rectangles to the button hit areas at each DPI.
static void layoutTips(HWND hwnd) {
    BOOL create = !tooltip;
    if (create) {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
        InitCommonControlsEx(&controls);
        tooltip = createToolbarTips(hwnd);
    }
    const struct { int left, right; WCHAR *text; } tools[] = {
        {0, SHOT_X, UI(WIN_DESCRIPTION)},
        {SHOT_X, RECORD_X, UI(SCREENSHOT)},
        {RECORD_X, WIDTH, UI(RECORD)}
    };
    TOOLINFOW tip = {.cbSize = TTTOOLINFOW_V2_SIZE, .uFlags = TTF_SUBCLASS, .hwnd = hwnd};
    for (int i = 0; i < (int)ARRAYSIZE(tools); ++i) {
        tip.uId = i + 1;
        tip.lpszText = tools[i].text;
        SetRect(&tip.rect, px(tools[i].left), 0, px(tools[i].right), px(HEIGHT));
        SendMessageW(tooltip, create ? TTM_ADDTOOLW : TTM_NEWTOOLRECTW, 0, (LPARAM)&tip);
    }
}

// Center on the hovered button and keep the tip clear of both visible toolbar rows.
BOOL positionToolbarTip(HWND hwnd, HWND tips, HWND otherRow, int gap) {
    TOOLINFOW tool = {.cbSize = TTTOOLINFOW_V2_SIZE};
    MONITORINFO info = {.cbSize = sizeof(info)};
    RECT bar, other = {0};
    if (!SendMessageW(tips, TTM_GETCURRENTTOOLW, 0, (LPARAM)&tool) ||
        !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info) ||
        !GetWindowRect(hwnd, &bar))
        return FALSE;

    LRESULT size = SendMessageW(tips, TTM_GETBUBBLESIZE, 0, (LPARAM)&tool);
    int w = LOWORD(size), h = HIWORD(size);
    if (otherRow && IsWindowVisible(otherRow))
        GetWindowRect(otherRow, &other);
    POINT p = toolbarTipOrigin(info.rcWork, bar, other, tool.rect, w, h, gap);
    return SetWindowPos(tips, NULL, p.x, p.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Paint the grip, capture buttons and hover feedback offscreen.
static void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC target = BeginPaint(hwnd, &ps);
    HDC dc = CreateCompatibleDC(target);
    // Draw at 4x and downsample on repaint to smooth the small icon outlines.
    HBITMAP bitmap = CreateCompatibleBitmap(target, WIDTH * 4, HEIGHT * 4);
    HGDIOBJ old = SelectObject(dc, bitmap);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, WIDTH, HEIGHT, NULL);
    SetViewportExtEx(dc, WIDTH * 4, HEIGHT * 4, NULL);
    const COLORREF background = barColor(BAR_NAVY), highlight = barColor(BAR_HOVER), ink = barColor(BAR_TEXT);
    fillToolbar(dc, WIDTH);

    // The cat and record ring have the same visible width and outer inset.
    int cx = CENTER - STEP;
    SetDCBrushColor(dc, barColor(BAR_MINT));
    POINT ears[] = {{cx-9,18}, {cx-7,11}, {cx-6,11}, {cx-3,14}, {cx+3,14},
                    {cx+6,11}, {cx+7,11}, {cx+9,18}};
    Polygon(dc, ears, ARRAYSIZE(ears));
    RoundRect(dc, cx - 9, 14, cx + 9, 27, 10, 10);
    SetDCBrushColor(dc, background);
    Ellipse(dc, cx - 7, 17, cx - 1, 23);
    Ellipse(dc, cx + 1, 17, cx + 7, 23);
    SetDCBrushColor(dc, barColor(BAR_MINT));
    Ellipse(dc, cx + 2, 19, cx + 6, 23);
    Rectangle(dc, cx + 1, 20, cx + 7, 23);
    SetDCBrushColor(dc, barColor(BAR_RED));
    Ellipse(dc, cx - 6, 18, cx - 2, 22);

    if (hover) {
        int x = hover == 1 ? CENTER : CENTER + STEP;
        SetDCBrushColor(dc, highlight);
        RoundRect(dc, x - 15, 4, x + 15, 34, 20, 20);
    }

    SetDCBrushColor(dc, ink);
    cx = CENTER;
    RoundRect(dc, cx - 10, 12, cx + 10, 27, 7, 7);
    RoundRect(dc, cx - 5, 10, cx + 5, 16, 5, 5);
    SetDCBrushColor(dc, hover == 1 ? highlight : background);
    RoundRect(dc, cx - 8, 14, cx + 8, 25, 4, 4);
    RoundRect(dc, cx - 3, 12, cx + 3, 16, 3, 3);
    SetDCBrushColor(dc, ink);
    Ellipse(dc, cx - 4, 16, cx + 4, 24);
    SetDCBrushColor(dc, hover == 1 ? highlight : background);
    Ellipse(dc, cx - 2, 18, cx + 2, 22);

    SetDCBrushColor(dc, ink);
    cx = CENTER + STEP;
    Ellipse(dc, cx - 9, 10, cx + 9, 28);
    SetDCBrushColor(dc, hover == 2 ? highlight : background);
    Ellipse(dc, cx - 7, 12, cx + 7, 26);
    SetDCBrushColor(dc, ink);
    Ellipse(dc, cx - 5, 14, cx + 5, 24);
    presentToolbar(hwnd, dc, TOOLBAR_RADIUS);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

// Use the toolbar scale on systems without per-window DPI.
int toolbarDpi(void) {
    return dpi;
}

// Rebuild localized labels after a language change.
void refreshToolbarTips(HWND hwnd) {
    DestroyWindow(tooltip);
    tooltip = NULL;
    layoutTips(hwnd);
}

// Use the primary display's scale and work area for both first launch and reset.
static POINT defaultToolbarPosition(void) {
    HDC screen = GetDC(NULL);
    dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    RECT area;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    return (POINT){area.right - px(WIDTH + 24), (area.top + area.bottom - px(HEIGHT)) / 2};
}

// Forget the drag position so future launches follow the primary display again.
void resetToolbarPosition(HWND hwnd) {
    POINT p = defaultToolbarPosition();
    placeToolbar(hwnd, MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY), p.x, p.y);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, settingsKey, L"ToolbarPosition");
}

// Restore the toolbar position before making the window visible.
HWND createToolbar(HINSTANCE instance, WNDPROC proc) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    UINT (WINAPI *windowDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(user32, "GetDpiForWindow");
    WNDCLASSW wc = { .lpfnWndProc = proc, .hInstance = instance, .lpszClassName = L"TiCap",
                     .hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_TICAP)) };
    if (!RegisterClassW(&wc))
        return NULL;
    POINT position = defaultToolbarPosition(), saved;
    DWORD positionSize = sizeof(saved);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"ToolbarPosition", RRF_RT_REG_BINARY,
                     NULL, &saved, &positionSize) == ERROR_SUCCESS && positionSize == sizeof(saved))
        position = saved;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        wc.lpszClassName, L"TiCap", WS_POPUP, position.x, position.y, px(WIDTH), px(HEIGHT),
        NULL, NULL, instance, NULL);
    if (!hwnd)
        return NULL;
    if (windowDpi)
        dpi = (int)windowDpi(hwnd);
    placeToolbar(hwnd, MonitorFromPoint(position, MONITOR_DEFAULTTONEAREST), position.x, position.y);
    return hwnd;
}

// Initialize the tooltips and honor the tray-only startup option.
void showToolbar(HWND hwnd, BOOL trayOnly) {
    BOOL disable = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
    layoutTips(hwnd);
    if (!trayOnly)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
}

// Process toolbar painting, hit-testing, dragging and DPI changes.
LRESULT toolbarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NOTIFY:
        if (((NMHDR *)lp)->hwndFrom == tooltip && ((NMHDR *)lp)->code == TTN_SHOW)
            return positionToolbarTip(hwnd, tooltip, NULL, px(TOOLBAR_GAP));
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_SHOWWINDOW:
        if (tooltip)
            SendMessageW(tooltip, TTM_ACTIVATE, wp, 0);
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_WINDOWPOSCHANGED:
        if (((WINDOWPOS *)lp)->flags & SWP_SHOWWINDOW)
            redrawBar(hwnd);
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        dpi = LOWORD(wp);
        placeToolbar(hwnd, MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), r->left, r->top);
        layoutTips(hwnd);
        redrawBar(hwnd);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (wp != SPI_SETWORKAREA)
            return DefWindowProcW(hwnd, msg, wp, lp);
        // Fall through when the taskbar changes the usable desktop.
    case WM_DISPLAYCHANGE: {
        RECT r;
        taskbarDisplay = NULL;
        GetWindowRect(hwnd, &r);
        placeToolbar(hwnd, MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), r.left, r.top);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (GetCapture() == hwnd) {
            POINT cursor = {(short)LOWORD(lp), (short)HIWORD(lp)};
            ClientToScreen(hwnd, &cursor);
            placeToolbar(hwnd, MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST),
                         cursor.x - MulDiv(grip.x, dpi, gripDpi),
                         cursor.y - MulDiv(grip.y, dpi, gripDpi));
            return 0;
        }
        int x = LOWORD(lp);
        int next = x < px(SHOT_X) ? 0 : x < px(RECORD_X) ? 1 : 2;
        if (next != hover) {
            TRACKMOUSEEVENT event = {sizeof(event), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&event);
            hover = next;
            redrawBar(hwnd);
        }
        SetCursor(LoadCursorW(NULL, next ? IDC_HAND : IDC_SIZEALL));
        return 0;
    }
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED: {
        POINT position = {0, 0};
        if (ClientToScreen(hwnd, &position))
            RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"ToolbarPosition",
                            REG_BINARY, &position, sizeof(position));
        return 0;
    }
    case WM_MOUSELEAVE:
        hover = 0;
        redrawBar(hwnd);
        return 0;
    case WM_LBUTTONDOWN:
        if (LOWORD(lp) < px(SHOT_X)) {
            SendMessageW(tooltip, TTM_POP, 0, 0);
            gripDpi = dpi;
            grip.x = LOWORD(lp);
            grip.y = HIWORD(lp);
            SetCapture(hwnd);
            return 0;
        }
        return SendMessageW(hwnd, WM_COMMAND, LOWORD(lp) >= px(RECORD_X) ? RECORD : REGION, 0);
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
