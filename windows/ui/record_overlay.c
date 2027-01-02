#include "record_overlay.h"
#include "toolbar.h"
#include "toolbar_style.h"
#include "language.h"
#include "app_messages.h"
#include "capture/selection.h"

static HWND recordBar, recordTips, recordEdges[4];
static BYTE borderAlpha;
static DWORD recordingStart;
static Recording *recording;

// Only the action buttons intercept clicks. The clock lets clicks reach the recorded app.
static int recordButton(RECT r, POINT point, BOOL confirming) {
    if (!PtInRect(&r, point))
        return 0;
    if (confirming)
        return point.x < r.right / 2 ? 1 : 2;
    if (point.x < r.right - 3 * r.bottom)
        return 0;
    if (point.x < r.right - 2 * r.bottom)
        return 3;
    return point.x < r.right - r.bottom ? 1 : 2;
}

// Switch the timer in place so requesting confirmation never interrupts the writer.
static LRESULT CALLBACK recordBarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static int hot, pressed;
    static BOOL confirming;
    static HFONT clockFont, choiceFont, audioFont;
    RECT r;
    GetClientRect(hwnd, &r);
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    switch (msg) {
    case WM_CREATE:
        confirming = FALSE;
        hot = pressed = 0;
        clockFont = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH, L"Consolas");
        choiceFont = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        audioFont = CreateFontW(-19, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe MDL2 Assets");
        SetTimer(hwnd, 1, 100, NULL);
        return 0;
    case WM_NOTIFY: {
        NMHDR *header = (NMHDR *)lp;
        if (header->hwndFrom != recordTips)
            break;
        if (header->code == TTN_SHOW)
            return positionToolbarTip(hwnd, recordTips, NULL, MulDiv(TOOLBAR_GAP, r.bottom, TOOLBAR_HEIGHT));
        if (header->code == TTN_GETDISPINFOW) {
            BOOL enabled = InterlockedCompareExchange(&recording->audio, 0, 0) & 1;
            ((NMTTDISPINFOW *)lp)->lpszText = enabled ? UI(STOP_RECORDING_AUDIO) : UI(START_RECORDING_AUDIO);
            return 0;
        }
        break;
    }
    case WM_NCHITTEST:
        ScreenToClient(hwnd, &p);
        return recordButton(r, p, confirming) ? HTCLIENT : HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        int next = recordButton(r, p, confirming);
        if (hot != next) {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            hot = next;
            redrawBar(hwnd);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        hot = FALSE;
        redrawBar(hwnd);
        return 0;
    case WM_LBUTTONDBLCLK:
        return 0; // A double-click on the cross must not confirm the discard.
    case WM_LBUTTONDOWN:
        SendMessageW(recordTips, TTM_POP, 0, 0);
        pressed = recordButton(r, p, confirming);
        if (pressed)
            SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) {
            int hit = recordButton(r, p, confirming);
            ReleaseCapture();
            if (!hit || hit != pressed)
                return 0;
            if (hit == 3) {
                InterlockedIncrement(&recording->audio);
                redrawBar(hwnd);
                return 0;
            }
            if (!confirming && hit == 1)
                return SendMessageW(recording->toolbar, WM_COMMAND, RECORD, 0);
            if (confirming && hit == 2)
                return SendMessageW(recording->toolbar, WM_COMMAND, DISCARD_RECORDING, 0);
            confirming = !confirming;
            SendMessageW(recordTips, TTM_ACTIVATE, !confirming, 0);
            hot = 0;
            redrawBar(hwnd);
        }
        return 0;
    case WM_TIMER:
        if (!confirming)
            redrawBar(hwnd);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(hwnd, &ps);
        HDC dc = CreateCompatibleDC(target);
        HBITMAP bitmap = CreateCompatibleBitmap(target, TIMER_WIDTH * 4, TOOLBAR_HEIGHT * 4);
        SelectObject(dc, bitmap);
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 1, 1, NULL);
        SetViewportExtEx(dc, 4, 4, NULL);
        fillToolbar(dc, TIMER_WIDTH);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, barColor(BAR_TEXT));
        UINT format = DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
        if (confirming) {
            SelectObject(dc, choiceFont);
            int mid = TIMER_WIDTH / 2;
            if (hot == 1) {
                SetDCBrushColor(dc, barColor(BAR_HOVER));
                RoundRect(dc, 5, 5, mid - 1, 33, 24, 24);
            }
            RECT left = {5, 0, mid, TOOLBAR_HEIGHT}, right = {mid, 0, TIMER_WIDTH - 5, TOOLBAR_HEIGHT};
            DrawTextW(dc, UI(CONTINUE_RECORDING), -1, &left, format);
            SetDCBrushColor(dc, hot == 2 ? RGB(87, 44, 60) : barColor(BAR_DANGER));
            RoundRect(dc, mid + 1, 5, TIMER_WIDTH - 5, 33, 24, 24);
            SetTextColor(dc, RGB(255, 152, 146));
            DrawTextW(dc, UI(DISCARD), -1, &right, format);
        } else {
            DWORD elapsed = GetTickCount() - recordingStart;
            int phase = abs((int)(elapsed % 1600) - 800);
            SetDCBrushColor(dc, RGB(175 + phase / 10, 58 + phase / 20, 53 + phase / 20));
            Ellipse(dc, 14, 14, 24, 24);
            WCHAR time[24];
            DWORD seconds = elapsed / 1000;
            wsprintfW(time, L"%02u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
            RECT label = {28, 0, TIMER_WIDTH - 3 * TOOLBAR_HEIGHT, TOOLBAR_HEIGHT};
            SelectObject(dc, clockFont);
            DrawTextW(dc, time, -1, &label, format);
            RECT sound = {label.right, 0, label.right + TOOLBAR_HEIGHT, TOOLBAR_HEIGHT};
            if (hot == 3) {
                SetDCBrushColor(dc, barColor(BAR_HOVER));
                RoundRect(dc, sound.left + 5, 5, sound.right - 5, 33, 18, 18);
            }
            BOOL enabled = InterlockedCompareExchange(&recording->audio, 0, 0) & 1;
            SelectObject(dc, audioFont);
            SetTextColor(dc, barColor(enabled || hot == 3 ? BAR_TEXT : BAR_MUTED));
            DrawTextW(dc, enabled ? L"\xE995" : L"\xE74F", 1, &sound, format);
            int x = TIMER_WIDTH - 3 * TOOLBAR_HEIGHT / 2;
            if (hot == 1) {
                SetDCBrushColor(dc, barColor(BAR_DANGER));
                Ellipse(dc, x - 14, 5, x + 14, 33);
            }
            SetDCBrushColor(dc, barColor(BAR_RED));
            RoundRect(dc, x - 6, 13, x + 6, 25, 6, 6);
            drawToolbarClose(dc, x + TOOLBAR_HEIGHT, hot == 2);
        }
        presentToolbar(hwnd, dc, TOOLBAR_HEIGHT / 2);
        DeleteDC(dc);
        DeleteObject(bitmap);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        DeleteObject(clockFont);
        DeleteObject(choiceFont);
        DeleteObject(audioFont);
        recordBar = recordTips = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Blink all four strips together without repainting the two-color dashes.
static LRESULT CALLBACK recordEdgeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_TIMER) {
        borderAlpha = borderAlpha == 255 ? 255 * BORDER_DIM_PERCENT / 100 : 255;
        for (int i = 0; i < ARRAYSIZE(recordEdges); ++i)
            if (recordEdges[i])
                SetLayeredWindowAttributes(recordEdges[i], 0, borderAlpha, LWA_ALPHA);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        SetDCBrushColor(dc, RGB(23, 35, 59));
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, barColor(BAR_MINT));
        const int length = 8;
        for (int i = 0; i < max(r.right, r.bottom); i += 2 * length) {
            RECT dash = r;
            if (r.right > r.bottom) {
                dash.left = i;
                dash.right = i + length;
            } else {
                dash.top = i;
                dash.bottom = i + length;
            }
            FillRect(dc, &dash, GetStockObject(DC_BRUSH));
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
    const int t = 2;
    RECT edges[] = {
        {r.left - t, r.top - t, r.right + t, r.top},
        {r.left - t, r.bottom, r.right + t, r.bottom + t},
        {r.left - t, r.top, r.left, r.bottom},
        {r.right, r.top, r.right + t, r.bottom}
    };
    WNDCLASSW wc = {.lpfnWndProc = recordEdgeProc, .hInstance = GetModuleHandleW(NULL),
                    .lpszClassName = L"TiCapRecordEdge"};
    RegisterClassW(&wc);
    borderAlpha = 255;
    for (int i = 0; i < ARRAYSIZE(edges); ++i) {
        RECT edge = edges[i];
        HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            wc.lpszClassName, NULL, WS_POPUP, edge.left, edge.top, 1, 1, NULL, NULL, wc.hInstance, NULL);
        if (!hwnd)
            continue;
        recordEdges[i] = hwnd;
        SetLayeredWindowAttributes(hwnd, 0, borderAlpha, LWA_ALPHA);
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
        SetTimer(recordEdges[0], 1, BORDER_BLINK_MS, NULL);
}

// If no floating stop button is available, the tray offers one.
BOOL recordBarVisible(void) {
    return recordBar != NULL;
}

// Exclude the bar before showing it, or keep it outside the recorded area.
void showRecordBar(Recording *job, DWORD start) {
    recording = job;
    recordingStart = start;
    if (!job->stop || WaitForSingleObject(job->stop, 0) != WAIT_TIMEOUT)
        return;
    if (recordBar) {
        SetWindowPos(recordBar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }
    RECT area = job->area;
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(captureMonitor(area), &info))
        return;
    RECT screen = info.rcMonitor;
    WNDCLASSW wc = {.style = CS_DBLCLKS, .lpfnWndProc = recordBarProc, .hInstance = GetModuleHandleW(NULL),
                    .hCursor = LoadCursorW(NULL, IDC_HAND), .lpszClassName = L"TiCapRecordBar"};
    RegisterClassW(&wc);
    LONG style = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
    recordBar = CreateWindowExW(style, wc.lpszClassName, L"TiCap", WS_POPUP, screen.left, screen.top,
                                1, 1, NULL, NULL, wc.hInstance, NULL);
    if (!recordBar)
        return;
    UINT (WINAPI *windowDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    int scale = windowDpi ? (int)windowDpi(recordBar) : toolbarDpi();
    int w = MulDiv(TIMER_WIDTH, scale, 96), h = MulDiv(TOOLBAR_HEIGHT, scale, 96), gap = MulDiv(16, scale, 96);
    int x = (screen.left + screen.right - w) / 2, y = screen.top + gap;
    // Apply display affinity before switching to a per-pixel layered surface.
    BOOL excluded = excludeFromCapture(recordBar);
    if (!SetWindowLongW(recordBar, GWL_EXSTYLE, style | WS_EX_LAYERED)) {
        DestroyWindow(recordBar);
        return;
    }
    if (!excluded) {
        RECT bar = {x, y, x + w, y + h}, overlap;
        if (IntersectRect(&overlap, &bar, &area)) {
            y = area.bottom + gap;
            if (y + h > screen.bottom) {
                DestroyWindow(recordBar);
                return;
            }
        }
    }
    SetWindowPos(recordBar, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    redrawBar(recordBar);

    // Keep the excluded popup layered so repeated shows don't leave black rectangles in the recording.
    recordTips = createToolbarTips(recordBar);
    if (!recordTips || !excludeFromCapture(recordTips) ||
        !SetWindowLongW(recordTips, GWL_EXSTYLE, GetWindowLongW(recordTips, GWL_EXSTYLE) | WS_EX_LAYERED) ||
        !SetLayeredWindowAttributes(recordTips, 0, 255, LWA_ALPHA))
        return;
    WCHAR *labels[] = {LPSTR_TEXTCALLBACKW, UI(STOP_AND_SAVE), UI(CANCEL_RECORDING)};
    TOOLINFOW tip = {.cbSize = TTTOOLINFOW_V2_SIZE, .uFlags = TTF_SUBCLASS, .hwnd = recordBar};
    for (int i = 0; i < (int)ARRAYSIZE(labels); ++i) {
        int left = w - (3 - i) * h;
        tip.uId = i + 1;
        tip.lpszText = labels[i];
        SetRect(&tip.rect, left, 0, left + h, h);
        SendMessageW(recordTips, TTM_ADDTOOLW, 0, (LPARAM)&tip);
    }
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
