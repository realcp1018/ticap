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

enum { PREVIEW_WIDTH = 152 };
static struct {
    ScrollImage image;
    HWND target;
    RECT area, screen, work, targetRect, bar, card;
    POINT center;
    HDC dc;
    HBITMAP bitmap;
    uint32_t *pixels;
    const WCHAR *status;
    int dpi, previewWidth, previewHeight;
    BOOL excluded;
} scroll;

// Scale controls independently of the physical pixels in the captured image.
static int px(int value) {
    return MulDiv(value, scroll.dpi, 96);
}

// Leave the desktop visible through the selection and keep the preview clear of the controls.
static BOOL layout(HWND hwnd) {
    RECT r = scroll.area, work = scroll.work;
    int gap = px(10), pad = px(6), label = px(42);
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
    int maxHeight = min(px(560), bottom - top - pad - label);
    if (maxHeight < px(36))
        return FALSE;
    int columns = max(scroll.image.columns, scroll.image.width), rows = max(scroll.image.rows, scroll.image.height);
    double scale = min(1.0, min((double)px(PREVIEW_WIDTH) / columns, (double)maxHeight / rows));
    scroll.previewWidth = max(1, (int)(columns * scale));
    scroll.previewHeight = max(1, (int)(rows * scale));
    int height = scroll.previewHeight + pad + label;
    int y = max(top, min(r.top, bottom - height));
    SetRect(&scroll.card, x, y, x + width, y + height);
    RECT overlap;
    if (!scroll.excluded && IntersectRect(&overlap, &scroll.card, &r))
        return FALSE;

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

// Paint the growing image with a mint outline around its most recent viewport.
static void drawCard(HDC dc, int width, int height) {
    int w = scroll.previewWidth, h = scroll.previewHeight, left = (width - w) / 2, top = px(6);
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
    RECT view = {x, y, x + vw, y + vh};
    SetDCBrushColor(dc, barColor(BAR_MINT));
    FrameRect(dc, &view, GetStockObject(DC_BRUSH));
    WCHAR size[40];
    swprintf_s(size, ARRAYSIZE(size), L"%d × %d", scroll.image.columns, scroll.image.rows);
    RECT label = {0, top + h + px(2), width, top + h + px(20)};
    SetTextColor(dc, barColor(BAR_TEXT));
    DrawTextW(dc, size, -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT status = {px(4), label.bottom, width - px(4), height - px(3)};
    SetTextColor(dc, barColor(BAR_MINT));
    DrawTextW(dc, scroll.status, -1, &status, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// Keep the outline outside the capture and double-buffer only the small thumbnail.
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
        drawCard(dc, w, h);
        compositeBar(dc, NULL, target, r, px(8), px(1), 255);
        DeleteDC(dc);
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

// Open the selection over the target window and capture the unscrolled viewport first.
const WCHAR *beginScrolling(HWND hwnd, RECT area) {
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
    scroll.excluded = excludeFromCapture(hwnd);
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
    return NULL;
}

// Ignore other windows while the user switches focus or moves the target.
static BOOL targetReady(HWND hwnd) {
    RECT r;
    HWND foreground = GetForegroundWindow();
    return (foreground == hwnd || foreground == scroll.target) &&
           GetAncestor(WindowFromPoint(scroll.center), GA_ROOT) == scroll.target &&
           GetWindowRect(scroll.target, &r) && EqualRect(&r, &scroll.targetRect);
}

// Sample moving content without waiting for the user to finish a gesture.
static void sampleManual(HWND hwnd) {
    const WCHAR *status = scroll.status;
    BOOL updated = FALSE;
    if (!targetReady(hwnd)) {
        status = UI(RETURN_TO_WINDOW);
        scroll.image.sampled = 0;
    } else if (!captureFrame()) {
        status = UI(CAPTURE_FAILED);
        scroll.image.sampled = 0;
    } else if (!scrollStable(&scroll.image, scroll.pixels)) {
        int result = scrollAppend(&scroll.image, scroll.pixels);
        if (result == SCROLL_ADDED || result == SCROLL_STILL) {
            const WCHAR *hints[] = {UI(SCROLL_IN_SELECTION), UI(SCROLL_DOWN),
                UI(SCROLL_UP), UI(SCROLL_RIGHT), UI(SCROLL_LEFT)};
            status = hints[scroll.image.direction];
            updated = result == SCROLL_ADDED;
            if (updated && !layout(hwnd))
                status = UI(WIN_NO_PREVIEW_SPACE);
        } else if (result == SCROLL_UNCLEAR) {
            status = UI(SCROLL_BACK);
        } else {
            KillTimer(hwnd, 1);
            status = result == SCROLL_LIMIT ? UI(SCROLL_SIZE_LIMIT) : UI(OUT_OF_MEMORY);
        }
    }
    if (updated || status != scroll.status) {
        scroll.status = status;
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
        HWND target = WindowFromPoint(point);
        if (PtInRect(&scroll.screen, point) && GetAncestor(target, GA_ROOT) == scroll.target)
            PostMessageW(target, msg, wp, lp);
        break;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        break;
    case WM_KEYDOWN:
    case WM_COMMAND:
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
