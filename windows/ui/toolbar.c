#include "toolbar.h"
#include <commctrl.h>
#include <dwmapi.h>
#include "toolbar_style.h"
#include "app_messages.h"
#include "language.h"
#include "resources/resource.h"
#include "settings/settings.h"

enum { GRIP_END = 21, SHOT_X = GRIP_END + 6, RECORD_X = SHOT_X + 36, WIDTH = RECORD_X + 36, HEIGHT = TOOLBAR_HEIGHT };
static int dpi;
static int hover;
static HWND tooltip;
static POINT grip;
static int gripDpi;

// Convert logical dimensions to the monitor's physical pixels.
static int px(int n) {
    return MulDiv(n, dpi, 96);
}

// Keep the entire toolbar inside one monitor's work area, excluding the taskbar.
static void placeToolbar(HWND hwnd, HMONITOR monitor, int x, int y) {
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info))
        return;
    int w = px(WIDTH), h = px(HEIGHT);
    ToolbarPoint p = toolbarFit(toolbarRect(info.rcWork), x, y, w, h);
    SetWindowPos(hwnd, NULL, (int)p.x, (int)p.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Match the native tooltip rectangles to the button hit areas at each DPI.
static void layoutTips(HWND hwnd) {
    BOOL create = !tooltip;
    if (create) {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
        InitCommonControlsEx(&controls);
        tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOFADE,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            hwnd, NULL, GetModuleHandleW(NULL), NULL);
        SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 350);
    }
    const struct { int left, right; WCHAR *text; } tools[] = {
        {0, GRIP_END, TICAP_DESCRIPTION},
        {SHOT_X, RECORD_X, UI("截图", "Screenshot")},
        {RECORD_X, WIDTH, UI("录屏", "Record")}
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

// Give the floating toolbar rounded edges at the current scale.
static void shape(HWND hwnd) {
    int r = px(TOOLBAR_CORNER);
    HRGN region = CreateRoundRectRgn(0, 0, px(WIDTH) + 1, px(HEIGHT) + 1, r, r);
    if (!SetWindowRgn(hwnd, region, TRUE))
        DeleteObject(region);
    layoutTips(hwnd);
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
    const COLORREF background = toolbarFill, highlight = RGB(70, 87, 110);
    const COLORREF mint = toolbarMint;
    drawToolbarFrame(dc, WIDTH);
    SetDCBrushColor(dc, RGB(188, 201, 219));
    for (int y = 13; y <= 23; y += 5)
        for (int x = 9; x < GRIP_END; x += 5)
            Ellipse(dc, x, y, x + 2, y + 2);
    if (hover) {
        int x = (hover == 1 ? SHOT_X : RECORD_X) + 3;
        SetDCBrushColor(dc, highlight);
        RoundRect(dc, x, 4, x + 30, 34, 16, 16);
    }

    SetDCBrushColor(dc, mint);
    int cx = SHOT_X + 18;
    RoundRect(dc, cx - 10, 12, cx + 10, 27, 7, 7);
    RoundRect(dc, cx - 5, 10, cx + 5, 16, 5, 5);
    SetDCBrushColor(dc, hover == 1 ? highlight : background);
    RoundRect(dc, cx - 8, 14, cx + 8, 25, 4, 4);
    RoundRect(dc, cx - 3, 12, cx + 3, 16, 3, 3);
    SetDCBrushColor(dc, mint);
    Ellipse(dc, cx - 4, 16, cx + 4, 24);
    SetDCBrushColor(dc, hover == 1 ? highlight : background);
    Ellipse(dc, cx - 2, 18, cx + 2, 22);

    SetDCBrushColor(dc, mint);
    cx = RECORD_X + 18;
    Ellipse(dc, cx - 9, 10, cx + 9, 28);
    SetDCBrushColor(dc, hover == 2 ? highlight : background);
    Ellipse(dc, cx - 7, 12, cx + 7, 26);
    SetDCBrushColor(dc, mint);
    Ellipse(dc, cx - 5, 14, cx + 5, 24);
    SetStretchBltMode(target, HALFTONE);
    SetBrushOrgEx(target, 0, 0, NULL);
    StretchBlt(target, 0, 0, px(WIDTH), px(HEIGHT), dc, 0, 0, WIDTH, HEIGHT, SRCCOPY);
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

// Restore the toolbar position before making the window visible.
HWND createToolbar(HINSTANCE instance, WNDPROC proc) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    UINT (WINAPI *windowDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(user32, "GetDpiForWindow");
    HDC screen = GetDC(NULL);
    dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    WNDCLASSW wc = { .lpfnWndProc = proc, .hInstance = instance, .lpszClassName = L"TiCap",
                     .hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_TICAP)) };
    if (!RegisterClassW(&wc))
        return NULL;
    RECT area;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    POINT position;
    DWORD positionSize = sizeof(position);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"ToolbarPosition", RRF_RT_REG_BINARY,
                     NULL, &position, &positionSize) != ERROR_SUCCESS || positionSize != sizeof(position)) {
        position.x = area.right - px(WIDTH + 24);
        position.y = (area.top + area.bottom - px(HEIGHT)) / 2;
    }
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"TiCap", WS_POPUP, position.x, position.y, px(WIDTH), px(HEIGHT),
        NULL, NULL, instance, NULL);
    if (!hwnd)
        return NULL;
    if (windowDpi)
        dpi = (int)windowDpi(hwnd);
    placeToolbar(hwnd, MonitorFromPoint(position, MONITOR_DEFAULTTONEAREST), position.x, position.y);
    return hwnd;
}

// Apply the initial shape and honor the tray-only startup option.
void showToolbar(HWND hwnd, BOOL trayOnly) {
    BOOL disable = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
    shape(hwnd);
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
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        dpi = LOWORD(wp);
        placeToolbar(hwnd, MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), r->left, r->top);
        shape(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (wp != SPI_SETWORKAREA)
            return DefWindowProcW(hwnd, msg, wp, lp);
        // Fall through when the taskbar changes the usable desktop.
    case WM_DISPLAYCHANGE: {
        RECT r;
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
            InvalidateRect(hwnd, NULL, FALSE);
        }
        SetCursor(LoadCursorW(NULL, next ? IDC_HAND : (x < px(GRIP_END) ? IDC_SIZEALL : IDC_ARROW)));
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
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        if (LOWORD(lp) < px(GRIP_END)) {
            SendMessageW(tooltip, TTM_POP, 0, 0);
            gripDpi = dpi;
            grip.x = LOWORD(lp);
            grip.y = HIWORD(lp);
            SetCapture(hwnd);
            return 0;
        }
        if (LOWORD(lp) < px(SHOT_X))
            return 0;
        return SendMessageW(hwnd, WM_COMMAND, LOWORD(lp) >= px(RECORD_X) ? RECORD : REGION, 0);
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
