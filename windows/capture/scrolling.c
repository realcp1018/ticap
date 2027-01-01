#include "scrolling.h"
#include "screenshot_editor.h"
#include "ui/screenshot_tools.h"
#include "ui/toolbar_style.h"
#include "language.h"
#include "../../common/stitching.h"
#include <dwmapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <windowsx.h>

static struct {
    ScrollImage image;
    HWND overlay, target, info, shade;
    HHOOK wheelHook;
    HWINEVENTHOOK focusHook;
    RECT area, screen, work, targetRect, bar, card;
    POINT center;
    HDC dc;
    HBITMAP bitmap;
    uint32_t *pixels;
    const WCHAR *status;
    int dpi, previewWidth, previewHeight;
    BOOL excluded, escapeRegistered, enterRegistered, active, warning;
} scroll;

// Scale controls independently of the physical pixels in the captured image.
static int px(int value) {
    return MulDiv(value, scroll.dpi, 96);
}

// Consume outside clicks without activating the shade or moving keyboard focus.
static LRESULT CALLBACK shadeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE)
        return MA_NOACTIVATEANDEAT;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Paint behind the frozen desktop before layout opens the live selection.
static BOOL showShade(HWND hwnd) {
    if (!IsWindowVisible(hwnd))
        return TRUE;
    if (!SetWindowPos(scroll.shade, hwnd, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW))
        return FALSE;
    UpdateWindow(scroll.shade);
    return TRUE;
}

// Block clicks outside the live selection, below the border, preview and tools.
static BOOL createShade(HWND hwnd) {
    WNDCLASSW wc = {.lpfnWndProc = shadeProc, .hInstance = GetModuleHandleW(NULL),
                    .hCursor = LoadCursorW(NULL, IDC_ARROW), .hbrBackground = GetStockObject(BLACK_BRUSH),
                    .lpszClassName = L"TiCapScrollShade"};
    RegisterClassW(&wc);
    RECT r;
    GetWindowRect(hwnd, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    scroll.shade = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        wc.lpszClassName, NULL, WS_POPUP, r.left, r.top, w, h, NULL, NULL, wc.hInstance, NULL);
    if (!scroll.shade || !SetLayeredWindowAttributes(scroll.shade, 0, 128, LWA_ALPHA))
        return FALSE;
    HRGN region = CreateRectRgn(0, 0, w, h);
    HRGN hole = CreateRectRgnIndirect(&scroll.area);
    BOOL ok = region && hole && CombineRgn(region, region, hole, RGN_DIFF) != ERROR &&
              SetWindowRgn(scroll.shade, region, FALSE);
    if (!ok && region) DeleteObject(region);
    if (hole) DeleteObject(hole);
    return ok && showShade(hwnd);
}

// Release Enter immediately, but keep the current shade until Windows reports a foreground window.
static BOOL syncScrollFocus(HWND hwnd) {
    HWND foreground = GetForegroundWindow();
    BOOL active = foreground && (foreground == hwnd || foreground == scroll.target || foreground == scroll.shade);
    if (active != scroll.active) {
        scroll.active = active;
        if (active)
            scroll.enterRegistered = RegisterHotKey(hwnd, SHOT_COPY, MOD_NOREPEAT, VK_RETURN);
        else if (scroll.enterRegistered) {
            UnregisterHotKey(hwnd, SHOT_COPY);
            scroll.enterRegistered = FALSE;
        }
    }
    if (!foreground)
        return FALSE;
    if (active != IsWindowVisible(scroll.shade)) {
        if (active)
            showShade(hwnd);
        else
            ShowWindow(scroll.shade, SW_HIDE);
    }
    return TRUE;
}

// Follow foreground changes even when sampling has stopped at the image size limit.
static void CALLBACK scrollForegroundChanged(HWINEVENTHOOK hook, DWORD event, HWND window,
                                             LONG object, LONG child, DWORD thread, DWORD time) {
    (void)event; (void)window; (void)object; (void)child; (void)thread; (void)time;
    if (hook == scroll.focusHook)
        syncScrollFocus(scroll.overlay);
}

// Leave the desktop visible through the selection and keep the preview clear of the controls.
static BOOL layout(HWND hwnd) {
    RECT r = scroll.area, work = scroll.work;
    int gap = px(10), pad = px(PREVIEW_PAD), footer = px(PREVIEW_GAP) + px(PREVIEW_INFO_HEIGHT);
    int width = px(PREVIEW_WIDTH) + 2 * pad;
    int x = r.right + gap;
    if (x + width > work.right)
        x = r.left - gap - width >= work.left ? r.left - gap - width : work.right - width - gap;
    int top = work.top + gap, bottom = work.bottom - gap;
    if (x < scroll.bar.right && x + width > scroll.bar.left) {
        if (scroll.bar.top - top > bottom - scroll.bar.bottom)
            bottom = scroll.bar.top - gap;
        else
            top = scroll.bar.bottom + gap;
    }
    int maxHeight = min(px(560), bottom - top - 2 * pad - footer);
    if (maxHeight < px(36))
        return FALSE;
    int columns = max(scroll.image.columns, scroll.image.width), rows = max(scroll.image.rows, scroll.image.height);
    double scale = min(1.0, min((double)px(PREVIEW_WIDTH) / columns, (double)maxHeight / rows));
    scroll.previewWidth = max(1, (int)(columns * scale));
    scroll.previewHeight = max(1, (int)(rows * scale));
    int height = scroll.previewHeight + 2 * pad;
    int y = max(top, min(r.top, bottom - height - footer));
    RECT preview = {x, y, x + width, y + height + footer}, overlap;
    if (!scroll.excluded && IntersectRect(&overlap, &preview, &r))
        return FALSE;
    SetRect(&scroll.card, x, y, x + width, y + height);

    HRGN region = CreateRectRgn(r.left - 2, r.top - 2, r.right + 2, r.bottom + 2);
    HRGN hole = CreateRectRgnIndirect(&r);
    HRGN card = CreateRoundRectRgn(x, y, x + width + 1, y + height + 1, px(16), px(16));
    BOOL ok = region && hole && card && CombineRgn(region, region, hole, RGN_DIFF) != ERROR &&
              CombineRgn(region, region, card, RGN_OR) != ERROR &&
              SetWindowRgn(hwnd, region, TRUE);
    if (!ok && region) DeleteObject(region);
    if (hole) DeleteObject(hole);
    if (card) DeleteObject(card);
    return ok;
}

// Create a top-down 32-bit bitmap for GDI capture or thumbnail display.
static HBITMAP surface(int w, int h, uint32_t **data) {
    BITMAPINFO info = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    return CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)data, NULL, 0);
}

// Keep the outline on the last accepted viewport while looking for overlap.
static void drawCard(HDC dc, int width) {
    int w = scroll.previewWidth, h = scroll.previewHeight, left = (width - w) / 2, top = px(PREVIEW_PAD);
    uint32_t *data;
    HBITMAP thumb = surface(w, h, &data);
    if (thumb) {
        scrollRender(&scroll.image, data, w, h);
        BITMAPINFO info = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
        SetDIBitsToDevice(dc, left, top, w, h, 0, 0, 0, h, data, &info, DIB_RGB_COLORS);
        DeleteObject(thumb);
    }
    int vw = min(w, max(2, MulDiv(w, scroll.image.width, scroll.image.columns)));
    int vh = min(h, max(2, MulDiv(h, scroll.image.height, scroll.image.rows)));
    int x = scroll.image.direction == SCROLL_RIGHT ? left + w - vw : left;
    int y = scroll.image.direction == SCROLL_DOWN ? top + h - vh : top;
    if (scroll.image.recovering) {
        HPEN pen = CreatePen(PS_DOT, 1, barColor(BAR_RED));
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, x, y, x + vw, y + vh);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        DeleteObject(pen);
    } else {
        RECT view = {x, y, x + vw, y + vh};
        SetDCBrushColor(dc, barColor(BAR_MINT));
        FrameRect(dc, &view, GetStockObject(DC_BRUSH));
    }
}

// Draw the dimensions and guidance on a separate borderless panel below the image.
static void drawInfo(HDC dc, int width, int height) {
    SetDCBrushColor(dc, barColor(BAR_NAVY));
    Rectangle(dc, 0, 0, width + 1, height + 1);
    WCHAR size[40];
    swprintf_s(size, ARRAYSIZE(size), L"%d × %d", scroll.image.columns, scroll.image.rows);
    RECT label = {0, px(3), width, px(21)};
    SetTextColor(dc, barColor(BAR_MUTED));
    DrawTextW(dc, size, -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT status = {px(4), label.bottom, width - px(4), height - px(3)};
    SetTextColor(dc, barColor(scroll.warning ? BAR_RED : BAR_MINT));
    DrawTextW(dc, scroll.status, -1, &status, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// Paint the selection edge and move both parts of the preview together.
static void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC target = BeginPaint(hwnd, &ps);
    RECT edge = scroll.area;
    SetDCBrushColor(target, barColor(BAR_MINT));
    for (int i = 0; i < 2; ++i) {
        InflateRect(&edge, 1, 1);
        FrameRect(target, &edge, GetStockObject(DC_BRUSH));
    }
    RECT r = scroll.card;
    if (scroll.image.rows && RectVisible(target, &r)) {
        int w = r.right - r.left, h = r.bottom - r.top;
        HDC dc = CreateCompatibleDC(target);
        HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
        HFONT font = CreateFontW(-px(13), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        SelectObject(dc, bitmap);
        SelectObject(dc, font);
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(dc, barColor(BAR_NAVY));
        Rectangle(dc, 0, 0, w + 1, h + 1);
        SetBkMode(dc, TRANSPARENT);
        drawCard(dc, w);
        compositeBar(dc, NULL, target, r, px(8), px(1), 255);
        int infoHeight = px(PREVIEW_INFO_HEIGHT);
        HBITMAP info = CreateCompatibleBitmap(target, w, infoHeight);
        SelectObject(dc, info);
        drawInfo(dc, w, infoHeight);
        compositeBar(dc, scroll.info, NULL, (RECT){0, 0, w, infoHeight}, px(8), 0, 230);
        POINT origin = {r.left, r.bottom + px(PREVIEW_GAP)};
        ClientToScreen(hwnd, &origin);
        SetWindowPos(scroll.info, NULL, origin.x, origin.y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        DeleteDC(dc);
        DeleteObject(info);
        DeleteObject(bitmap);
        DeleteObject(font);
    }
    EndPaint(hwnd, &ps);
}

// Read just the selection after the frozen desktop has been removed.
static BOOL captureFrame(void) {
    HDC screen = GetDC(NULL);
    if (!screen)
        return FALSE;
    BOOL ok = BitBlt(scroll.dc, 0, 0, scroll.image.width, scroll.image.height, screen,
                     scroll.screen.left, scroll.screen.top, SRCCOPY | CAPTUREBLT);
    ReleaseDC(NULL, screen);
    GdiFlush();
    return ok;
}

// Remember the latest wheel motion over the selection until the first match or rollback.
static HWND wheelTarget(POINT point, UINT msg, WPARAM wp) {
    if (!PtInRect(&scroll.screen, point))
        return NULL;
    HWND target = WindowFromPoint(point);
    if (GetAncestor(target, GA_ROOT) != scroll.target)
        return NULL;
    int delta = GET_WHEEL_DELTA_WPARAM(wp);
    if (delta && !scroll.image.direction && !scroll.image.rollbackDirection) {
        scroll.image.wheelDirection = msg == WM_MOUSEWHEEL ? (delta < 0 ? SCROLL_DOWN : SCROLL_UP)
                                                           : (delta < 0 ? SCROLL_LEFT : SCROLL_RIGHT);
    }
    return target;
}

// Observe wheel events delivered directly to the underlying window without consuming them.
static LRESULT CALLBACK observeWheel(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && (wp == WM_MOUSEWHEEL || wp == WM_MOUSEHWHEEL)) {
        const MSLLHOOKSTRUCT *event = (const MSLLHOOKSTRUCT *)lp;
        wheelTarget(event->pt, (UINT)wp, event->mouseData);
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

// Open the selection over the target window and capture the unscrolled viewport first.
const WCHAR *beginScrolling(HWND hwnd, RECT area) {
    scroll.overlay = hwnd;
    scroll.area = scroll.screen = area;
    MapWindowPoints(hwnd, NULL, (POINT *)&scroll.screen, 2);
    scroll.center = (POINT){(scroll.screen.left + scroll.screen.right) / 2,
                            (scroll.screen.top + scroll.screen.bottom) / 2};
    MONITORINFO info = {.cbSize = sizeof(info)};
    int w = area.right - area.left, h = area.bottom - area.top;
    if (!scrollSizeAllowed(w, h))
        return UI(SCROLL_AREA_SIZE);
    if (!GetMonitorInfoW(MonitorFromPoint(scroll.center, MONITOR_DEFAULTTONULL), &info) ||
        !IntersectRect(&scroll.work, &info.rcMonitor, &scroll.screen) || !EqualRect(&scroll.work, &scroll.screen))
        return UI(SCROLL_SINGLE_DISPLAY);
    scroll.work = info.rcWork;
    MapWindowPoints(NULL, hwnd, (POINT *)&scroll.work, 2);
    scroll.dpi = lockScrollingTools(area, &scroll.bar);
    scroll.image.width = w;
    scroll.image.height = h;
    scroll.status = UI(SCROLL_IN_SELECTION);
    scroll.dc = CreateCompatibleDC(NULL);
    scroll.bitmap = surface(w, h, &scroll.pixels);
    LONG style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    scroll.info = CreateWindowExW(style, L"STATIC", NULL, WS_POPUP, 0, 0, 1, 1,
                                  hwnd, NULL, GetModuleHandleW(NULL), NULL);
    if (!scroll.info)
        return UI(WIN_SCROLL_CAPTURE_FAILED);
    scroll.excluded = excludeFromCapture(hwnd) && excludeFromCapture(scroll.info);
    if (!SetWindowLongW(scroll.info, GWL_EXSTYLE, style | WS_EX_LAYERED))
        return UI(WIN_SCROLL_CAPTURE_FAILED);
    if (!createShade(hwnd))
        return UI(WIN_SCROLL_CAPTURE_FAILED);
    if (!scroll.dpi || !layout(hwnd))
        return UI(WIN_LEAVE_PREVIEW_SPACE);
    DwmFlush();
    DwmFlush();
    scroll.target = GetAncestor(WindowFromPoint(scroll.center), GA_ROOT);
    if (!scroll.target || GetAncestor(scroll.target, GA_ROOTOWNER) == hwnd ||
        !GetWindowRect(scroll.target, &scroll.targetRect))
        return UI(WIN_SELECT_SCROLL_WINDOW);
    if (!scroll.dc || !scroll.bitmap || !SelectObject(scroll.dc, scroll.bitmap) || !captureFrame() ||
        scrollAppend(&scroll.image, scroll.pixels) != SCROLL_ADDED)
        return UI(WIN_SCROLL_CAPTURE_FAILED);
    InvalidateRect(hwnd, NULL, FALSE);
    scrollStable(&scroll.image, scroll.pixels);
    if (!SetTimer(hwnd, 1, 55, NULL))
        return UI(WIN_SCROLL_CAPTURE_FAILED);
    scroll.escapeRegistered = RegisterHotKey(hwnd, SHOT_CANCEL, MOD_NOREPEAT, VK_ESCAPE);
    scroll.focusHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                       scrollForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
    syncScrollFocus(hwnd);
    scroll.wheelHook = SetWindowsHookExW(WH_MOUSE_LL, observeWheel, GetModuleHandleW(NULL), 0);
    return NULL;
}

// Ignore other windows while the user switches focus or moves the target.
static BOOL targetReady(void) {
    RECT r;
    return scroll.active &&
           GetAncestor(WindowFromPoint(scroll.center), GA_ROOT) == scroll.target &&
           GetWindowRect(scroll.target, &r) && EqualRect(&r, &scroll.targetRect);
}

// Sample moving content without waiting for the user to finish a gesture.
static void sampleManual(HWND hwnd) {
    if (!syncScrollFocus(hwnd))
        return;
    const WCHAR *status = scroll.status;
    BOOL updated = FALSE, warning = TRUE;
    if (!targetReady()) {
        status = UI(RETURN_TO_WINDOW);
        scroll.image.sampled = 0;
    } else if (!captureFrame()) {
        status = UI(CAPTURE_FAILED);
        scroll.image.sampled = 0;
    } else if (!scrollStable(&scroll.image, scroll.pixels)) {
        int result = scrollAppend(&scroll.image, scroll.pixels);
        if (scroll.wheelHook && (scroll.image.direction || scroll.image.rollbackDirection)) {
            UnhookWindowsHookEx(scroll.wheelHook);
            scroll.wheelHook = NULL;
        }
        if (result == SCROLL_ADDED || result == SCROLL_STILL) {
            const WCHAR *hints[] = {UI(SCROLL_IN_SELECTION), UI(SCROLL_DOWN),
                UI(SCROLL_UP), UI(SCROLL_RIGHT), UI(SCROLL_LEFT)};
            updated = result == SCROLL_ADDED;
            warning = updated && !layout(hwnd);
            status = warning ? UI(WIN_NO_PREVIEW_SPACE) : hints[scroll.image.direction];
        } else if (result == SCROLL_UNCLEAR) {
            const WCHAR *hints[] = {UI(SCROLL_RECOVER), UI(SCROLL_RECOVER_DOWN),
                UI(SCROLL_RECOVER_UP), UI(SCROLL_RECOVER_RIGHT), UI(SCROLL_RECOVER_LEFT)};
            status = hints[scroll.image.recoveryDirection];
        } else {
            KillTimer(hwnd, 1);
            status = result == SCROLL_LIMIT ? UI(SCROLL_SIZE_LIMIT) : UI(OUT_OF_MEMORY);
        }
    }
    if (updated || status != scroll.status) {
        scroll.status = status;
        scroll.warning = warning;
        InvalidateRect(hwnd, &scroll.card, FALSE);
    }
}

// Own the original selection window until the user confirms or discards the long image.
int scrollingMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        paint(hwnd);
        break;
    case WM_TIMER:
        if (wp == 1)
            sampleManual(hwnd);
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        // Some Windows configurations route the user's wheel to the focused overlay.
        POINT point = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        HWND target = wheelTarget(point, msg, wp);
        if (target)
            PostMessageW(target, msg, wp, lp);
        break;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        break;
    case WM_HOTKEY:
    case WM_KEYDOWN:
    case WM_COMMAND:
        if (msg == WM_HOTKEY && wp == SHOT_COPY && (!syncScrollFocus(hwnd) || !scroll.enterRegistered))
            break;
        if (msg == WM_KEYDOWN) {
            if ((HIWORD(lp) & KF_REPEAT) || (wp != VK_RETURN && wp != VK_ESCAPE))
                break;
            wp = wp == VK_RETURN ? SHOT_COPY : SHOT_CANCEL;
        }
        if (wp == SHOT_CANCEL)
            return EDIT_CANCEL;
        if (wp == SHOT_COPY) {
            sampleManual(hwnd);
            return EDIT_COPY;
        }
        break;
    case WM_DISPLAYCHANGE:
    case WM_RBUTTONDOWN:
    case WM_CLOSE:
        return EDIT_CANCEL;
    default:
        return EDIT_PASS;
    }
    return EDIT_HANDLED;
}

// CF_BITMAP needs a device-dependent bitmap that other processes can read.
HBITMAP endScrolling(HWND hwnd, BOOL copy) {
    KillTimer(hwnd, 1);
    if (scroll.focusHook) UnhookWinEvent(scroll.focusHook);
    if (scroll.enterRegistered) UnregisterHotKey(hwnd, SHOT_COPY);
    if (scroll.escapeRegistered) UnregisterHotKey(hwnd, SHOT_CANCEL);
    if (scroll.wheelHook) UnhookWindowsHookEx(scroll.wheelHook);
    if (scroll.shade) DestroyWindow(scroll.shade);
    if (scroll.info) DestroyWindow(scroll.info);
    if (scroll.dc) DeleteDC(scroll.dc);
    if (scroll.bitmap) DeleteObject(scroll.bitmap);
    int w = scroll.image.columns, h = scroll.image.rows;
    uint32_t *pixels = copy && h ? malloc((size_t)w * h * sizeof(*pixels)) : NULL;
    if (pixels)
        scrollRender(&scroll.image, pixels, w, h);
    scrollClear(&scroll.image);
    ZeroMemory(&scroll, sizeof(scroll));
    if (!pixels)
        return NULL;
    BITMAPINFO info = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    HDC screen = GetDC(NULL);
    HBITMAP result = NULL;
    if (screen) {
        result = CreateDIBitmap(screen, &info.bmiHeader, CBM_INIT, pixels, &info, DIB_RGB_COLORS);
        ReleaseDC(NULL, screen);
    }
    free(pixels);
    return result;
}
