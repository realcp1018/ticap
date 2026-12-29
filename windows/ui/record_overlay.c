#include "record_overlay.h"
#include "toolbar.h"
#include "toolbar_style.h"
#include "app_messages.h"
#include "capture/selection.h"

static HWND recordBar, recordEdges[4];
static DWORD recordingStart;
static HWND recordOwner;

// Render a non-activating timer, accepting clicks only on the stop button.
static LRESULT CALLBACK recordBarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static BOOL hot;
    static HFONT font;
    RECT r;
    GetClientRect(hwnd, &r);
    int split = r.right - r.bottom;
    switch (msg) {
    case WM_CREATE:
        hot = FALSE;
        font = CreateFontW(-48, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH, L"Consolas");
        SetTimer(hwnd, 1, 100, NULL);
        return 0;
    case WM_NCHITTEST: {
        POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
        ScreenToClient(hwnd, &p);
        return p.x >= split ? HTCLIENT : HTTRANSPARENT;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (!hot) {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            hot = TRUE;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_MOUSELEAVE:
        hot = FALSE;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        if ((short)LOWORD(lp) >= split)
            SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) {
            ReleaseCapture();
            POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
            if (p.x >= split && PtInRect(&r, p))
                SendMessageW(recordOwner, WM_COMMAND, RECORD, 0);
        }
        return 0;
    case WM_TIMER:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(hwnd, &ps);
        HDC dc = CreateCompatibleDC(target);
        HBITMAP bitmap = CreateCompatibleBitmap(target, 450, 108);
        HBITMAP old = SelectObject(dc, bitmap);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, RGB(30, 34, 42));
        Rectangle(dc, 0, 0, 451, 109);
        DWORD elapsed = GetTickCount() - recordingStart;
        int phase = abs((int)(elapsed % 1600) - 800);
        SetDCBrushColor(dc, RGB(146 + phase / 8, 43 + phase / 18, 55 + phase / 20));
        Ellipse(dc, 36, 39, 66, 69);
        WCHAR time[24];
        DWORD seconds = elapsed / 1000;
        wsprintfW(time, L"%02u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
        RECT label = {74, 0, 332, 108};
        SelectObject(dc, font);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, time, -1, &label, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        SetDCBrushColor(dc, RGB(79, 84, 94));
        Rectangle(dc, 341, 27, 344, 81);
        if (hot) {
            SetDCBrushColor(dc, RGB(80, 46, 56));
            Ellipse(dc, 351, 13, 433, 95);
        }
        SetDCBrushColor(dc, hot ? RGB(255, 115, 118) : RGB(255, 86, 96));
        RoundRect(dc, 374, 36, 410, 72, 10, 10);
        SetStretchBltMode(target, HALFTONE);
        SetBrushOrgEx(target, 0, 0, NULL);
        StretchBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, 450, 108, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        DeleteObject(font);
        recordBar = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Older Windows builds black out excluded windows instead of omitting them.
static BOOL excludeFromCapture(HWND hwnd) {
    OSVERSIONINFOW version = {.dwOSVersionInfoSize = sizeof(version)};
    LONG (WINAPI *getVersion)(OSVERSIONINFOW *) = (LONG (WINAPI *)(OSVERSIONINFOW *))
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    return getVersion && !getVersion(&version) && version.dwBuildNumber >= 19041 &&
           SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
}

// Paint outlined dashes once and blink all four edges with one opacity timer.
static LRESULT CALLBACK recordEdgeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_TIMER) {
        BYTE alpha = ((GetTickCount() - recordingStart) / 500) % 2 ? 72 : 255;
        for (int i = 0; i < ARRAYSIZE(recordEdges); ++i)
            if (recordEdges[i])
                SetLayeredWindowAttributes(recordEdges[i], 0, alpha, LWA_COLORKEY | LWA_ALPHA);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
        SetDCBrushColor(dc, toolbarMint);
        for (int i = 0; i < max(r.right, r.bottom); i += 18) {
            RECT dash = r;
            if (r.right > r.bottom) {
                dash.left = i;
                dash.right = i + 12;
            } else {
                dash.top = i;
                dash.bottom = i + 12;
            }
            FillRect(dc, &dash, GetStockObject(DC_BRUSH));
            FrameRect(dc, &dash, GetStockObject(DKGRAY_BRUSH));
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Only count pixels on the recorded displays, including partially clipped strips.
static LONG visibleBorderArea(HDSA displays, RECT edge) {
    LONG area = 0;
    for (int i = 0; i < DSA_GetItemCount(displays); ++i) {
        MONITORINFOEXW *display = DSA_GetItemPtr(displays, i);
        RECT visible;
        if (IntersectRect(&visible, &edge, &display->rcMonitor))
            area += (visible.right - visible.left) * (visible.bottom - visible.top);
    }
    return area;
}

// Keep the strips outside the recording, moving offscreen edges inside only when excluded.
void showRecordBorder(RECT r, HDSA displays) {
    const int t = 4;
    RECT edges[] = {
        {r.left - t, r.top - t, r.right + t, r.top},
        {r.left - t, r.bottom, r.right + t, r.bottom + t},
        {r.left - t, r.top, r.left, r.bottom},
        {r.right, r.top, r.right + t, r.bottom}
    };
    WNDCLASSW wc = {.lpfnWndProc = recordEdgeProc, .hInstance = GetModuleHandleW(NULL),
                    .lpszClassName = L"TiCapRecordEdge"};
    RegisterClassW(&wc);
    for (int i = 0; i < ARRAYSIZE(edges); ++i) {
        RECT edge = edges[i];
        HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            wc.lpszClassName, NULL, WS_POPUP, edge.left, edge.top, 1, 1, NULL, NULL, wc.hInstance, NULL);
        if (!hwnd)
            continue;
        recordEdges[i] = hwnd;
        SetLayeredWindowAttributes(hwnd, 0, 255, LWA_COLORKEY | LWA_ALPHA);
        RECT outside = edge;
        if (i < 2) {
            outside.left = r.left;
            outside.right = r.right;
        }
        RECT inside = outside;
        OffsetRect(&inside, i == 2 ? t : i == 3 ? -t : 0, i == 0 ? t : i == 1 ? -t : 0);
        if (visibleBorderArea(displays, inside) > visibleBorderArea(displays, outside) && excludeFromCapture(hwnd))
            edge = inside;
        SetWindowPos(hwnd, HWND_TOPMOST, edge.left, edge.top, edge.right - edge.left, edge.bottom - edge.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (recordEdges[0])
        SetTimer(recordEdges[0], 1, 500, NULL);
}

// If no floating stop button is available, the tray offers one.
BOOL recordBarVisible(void) {
    return recordBar != NULL;
}

// Exclude the bar before showing it, or keep it outside the recorded area.
void showRecordBar(HWND owner, RECT area, HANDLE stop, DWORD start) {
    recordOwner = owner;
    recordingStart = start;
    if (!stop || WaitForSingleObject(stop, 0) != WAIT_TIMEOUT)
        return;
    if (recordBar) {
        SetWindowPos(recordBar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(captureMonitor(area), &info))
        return;
    RECT screen = info.rcMonitor;
    WNDCLASSW wc = {.lpfnWndProc = recordBarProc, .hInstance = GetModuleHandleW(NULL),
                    .hCursor = LoadCursorW(NULL, IDC_HAND), .lpszClassName = L"TiCapRecordBar"};
    RegisterClassW(&wc);
    recordBar = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        wc.lpszClassName, L"TiCap", WS_POPUP, screen.left, screen.top, 1, 1, NULL, NULL, wc.hInstance, NULL);
    if (!recordBar)
        return;
    UINT (WINAPI *windowDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    int scale = windowDpi ? (int)windowDpi(recordBar) : toolbarDpi();
    int w = MulDiv(150, scale, 96), h = MulDiv(36, scale, 96), gap = MulDiv(16, scale, 96);
    int x = (screen.left + screen.right - w) / 2, y = screen.top + gap;
    SetLayeredWindowAttributes(recordBar, 0, 245, LWA_ALPHA);
    if (!excludeFromCapture(recordBar)) {
        RECT bar = {x, y, x + w, y + h}, overlap;
        if (IntersectRect(&overlap, &bar, &area)) {
            y = area.bottom + gap;
            if (y + h > screen.bottom) {
                DestroyWindow(recordBar);
                return;
            }
        }
    }
    HRGN shape = CreateRoundRectRgn(0, 0, w + 1, h + 1, h, h);
    if (!SetWindowRgn(recordBar, shape, FALSE))
        DeleteObject(shape);
    SetWindowPos(recordBar, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// Remove the timer bar and border on a stop request or a recorder failure.
void hideRecordingControls(void) {
    if (recordBar)
        DestroyWindow(recordBar);
    for (int i = 0; i < ARRAYSIZE(recordEdges); ++i) {
        if (recordEdges[i]) {
            DestroyWindow(recordEdges[i]);
            recordEdges[i] = NULL;
        }
    }
}
