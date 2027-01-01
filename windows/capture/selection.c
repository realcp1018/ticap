#include "selection.h"
#include "mp4_writer.h"
#include "screenshot_editor.h"
#include "scrolling.h"
#include "app_messages.h"
#include "language.h"
#include "ui/capture_result.h"
#include "ui/toolbar.h"
#include "ui/toolbar_style.h"
#include "../../common/selection.h"
#include <dwmapi.h>
#include <windowsx.h>

enum { CAPTURE_CANCEL, CAPTURE_SCREEN, CAPTURE_REGION };
enum { SELECTION_BORDER = 2 };
static HWND owner;
static BOOL restore, recording, tooSmall, editing, scrolling, closeHot, closePressed;
static HDC desktop;
static HBITMAP frame;
static RECT bounds, selection, hintBounds, closeBounds;
static POINT start, startLimit;
static RECT resizeStart;
static int resizeEdge, gripDpi = 96;

// Use the pointer's monitor for full-desktop captures spanning multiple displays.
HMONITOR captureMonitor(RECT area) {
    HMONITOR monitor = MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST);
    if (area.right - area.left == GetSystemMetrics(SM_CXVIRTUALSCREEN) &&
        area.bottom - area.top == GetSystemMetrics(SM_CYVIRTUALSCREEN)) {
        POINT cursor;
        if (GetCursorPos(&cursor))
            monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    }
    return monitor;
}

// Copy a rectangle into a bitmap independent of the source DC.
static HBITMAP snapshot(HDC source, RECT rect, DWORD operation) {
    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;
    HDC dc = CreateCompatibleDC(source);
    HBITMAP image = CreateCompatibleBitmap(source, width, height);
    HGDIOBJ old = image && dc ? SelectObject(dc, image) : NULL;
    BOOL ok = old && BitBlt(dc, 0, 0, width, height, source, rect.left, rect.top, operation);
    if (old)
        SelectObject(dc, old);
    if (dc)
        DeleteDC(dc);
    if (!ok && image) {
        DeleteObject(image);
        image = NULL;
    }
    return image;
}

// Release the frozen desktop and restore the toolbar's previous visibility.
static void finish(int mode, BOOL failed, HBITMAP edited) {
    BOOL startVideo = recording && mode != CAPTURE_CANCEL;
    BOOL copy = !recording && mode != CAPTURE_CANCEL;
    HBITMAP image = edited ? edited : frame;
    BOOL crop = copy && !edited && !EqualRect(&selection, &bounds);
    if (crop)
        image = snapshot(desktop, selection, SRCCOPY);
    if (desktop)
        DeleteDC(desktop);
    desktop = NULL;
    if (frame && (crop || edited))
        DeleteObject(frame);
    frame = NULL;
    if (copy && image && publishClipboard(owner, CF_BITMAP, image))
        image = NULL;
    else if (copy)
        failed = TRUE;
    if (image)
        DeleteObject(image);
    if (startVideo || (copy && !failed))
        OffsetRect(&selection, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN));
    if (startVideo) {
        SendMessageW(owner, RECORD_START, MAKEWPARAM(restore, mode == CAPTURE_REGION), (LPARAM)&selection);
    } else if (restore)
        ShowWindow(owner, SW_SHOWNOACTIVATE);
    if (copy && !failed)
        showCaptureSuccess(selection, UI(SCREENSHOT_COPIED), 1500);
    if (failed)
        MessageBoxW(owner, recording ? UI(WIN_RECORDING_SELECTOR_FAILED) : UI(WIN_SCREENSHOT_FAILED), L"TiCap", MB_ICONWARNING);
    owner = NULL;
}

// Include the last reachable pixel at each monitor's right and bottom edges.
static POINT dragLimit(POINT p) {
    POINT screen = {p.x + GetSystemMetrics(SM_XVIRTUALSCREEN), p.y + GetSystemMetrics(SM_YVIRTUALSCREEN)};
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (GetMonitorInfoW(MonitorFromPoint(screen, MONITOR_DEFAULTTONULL), &info)) {
        if (screen.x == info.rcMonitor.right - 1)
            ++p.x;
        if (screen.y == info.rcMonitor.bottom - 1)
            ++p.y;
    }
    return p;
}

// Normalize drag coordinates, including reverse drags and releases offscreen.
static void selectTo(LPARAM pos) {
    int x = max(0, min(bounds.right, GET_X_LPARAM(pos)));
    int y = max(0, min(bounds.bottom, GET_Y_LPARAM(pos)));
    POINT end = {x, y};
    selection = dragSelection(start, end, startLimit, dragLimit(end));
}

// Center the localized selection hint on the primary display and highlight its keys.
static void drawSelectionHint(HDC target, int center, int top, int dpi) {
    const WCHAR *parts[] = {
        recording ? UI(DRAG_TO_RECORD) : UI(DRAG_TO_SELECT),
        NULL, L"Enter", recording ? UI(RECORD_CURRENT_SCREEN) : UI(SELECT_CURRENT_SCREEN),
        NULL, L"Alt+Enter", recording ? UI(RECORD_ALL_SCREENS) : UI(SELECT_ALL_SCREENS),
        NULL, L"Esc", UI(RIGHT_CLICK_CANCEL)
    };
    if (tooSmall)
        parts[0] = UI(REGION_TOO_SMALL);
    HDC dc = CreateCompatibleDC(target);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, 1, 1, NULL);
    SetViewportExtEx(dc, 4, 4, NULL);
    HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT keyFont = CreateFontW(-13, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    SIZE sizes[ARRAYSIZE(parts)];
    int width = 2 * HINT_PADDING + HINT_CLOSE_WIDTH;
    for (int i = 0; i < ARRAYSIZE(parts); ++i) {
        if (parts[i]) {
            BOOL key = i % 3 == 2;
            SelectObject(dc, key ? keyFont : font);
            GetTextExtentPoint32W(dc, parts[i], lstrlenW(parts[i]), &sizes[i]);
            if (key)
                sizes[i].cx += 12;
        } else
            sizes[i].cx = 16;
        width += sizes[i].cx;
    }
    // Drop the screen shortcuts first, then the prompt if only the cancel controls fit.
    int available = MulDiv(GetSystemMetrics(SM_CXSCREEN), 96, dpi);
    int cancel = ARRAYSIZE(parts) - 3;
    if (width > available) {
        for (int i = 1; i < cancel; ++i) {
            width -= sizes[i].cx;
            sizes[i].cx = 0;
        }
        if (width > available) {
            width -= sizes[0].cx + sizes[cancel].cx;
            sizes[0].cx = sizes[cancel].cx = 0;
        }
    }
    HBITMAP bitmap = CreateCompatibleBitmap(target, width * 4, TOOLBAR_HEIGHT * 4);
    SelectObject(dc, bitmap);
    fillToolbar(dc, width);
    SetBkMode(dc, TRANSPARENT);
    int x = HINT_PADDING;
    for (int i = 0; i < ARRAYSIZE(parts); ++i) {
        if (!sizes[i].cx)
            continue;
        if (parts[i]) {
            BOOL key = i % 3 == 2;
            if (key) {
                SetDCBrushColor(dc, barColor(BAR_HOVER));
                RoundRect(dc, x, 8, x + sizes[i].cx, TOOLBAR_HEIGHT - 8, 12, 12);
            }
            SelectObject(dc, key ? keyFont : font);
            SetTextColor(dc, barColor(!i || key ? BAR_TEXT : BAR_MUTED));
            TextOutW(dc, x + (key ? 6 : 0), (TOOLBAR_HEIGHT - sizes[i].cy) / 2, parts[i], lstrlenW(parts[i]));
        }
        x += sizes[i].cx;
    }
    int split = width - HINT_CLOSE_WIDTH;
    drawToolbarClose(dc, split + HINT_CLOSE_WIDTH / 2, closeHot);
    int w = MulDiv(width, dpi, 96), h = MulDiv(TOOLBAR_HEIGHT, dpi, 96);
    int left = center - w / 2;
    SetRect(&hintBounds, left, top, left + w, top + h);
    SetRect(&closeBounds, left + MulDiv(split, dpi, 96), top, left + w, top + h);
    double scale = dpi / 96.0;
    compositeBar(dc, NULL, target, hintBounds, TOOLBAR_RADIUS * scale, scale, 255);
    DeleteDC(dc);
    DeleteObject(bitmap);
    DeleteObject(font);
    DeleteObject(keyFont);
}

// Invalidate only the strips swept by moving edges, including the old border.
static void invalidateDrag(HWND hwnd, RECT previous) {
    if (EqualRect(&previous, &selection))
        return;
    RECT overlap;
    if (!IntersectRect(&overlap, &previous, &selection)) {
        if (IsRectEmpty(&previous) || IsRectEmpty(&selection))
            InvalidateRect(hwnd, &hintBounds, FALSE);
        InvalidateRect(hwnd, &previous, FALSE);
        InvalidateRect(hwnd, &selection, FALSE);
        return;
    }
    RECT extent;
    UnionRect(&extent, &previous, &selection);
    if (previous.left != selection.left || previous.right != selection.right) {
        RECT strip = extent;
        if (previous.left == selection.left)
            strip.left = max(extent.left, overlap.right - SELECTION_BORDER);
        else if (previous.right == selection.right)
            strip.right = min(extent.right, overlap.left + SELECTION_BORDER);
        InvalidateRect(hwnd, &strip, FALSE);
    }
    if (previous.top != selection.top || previous.bottom != selection.bottom) {
        RECT strip = extent;
        if (previous.top == selection.top)
            strip.top = max(extent.top, overlap.bottom - SELECTION_BORDER);
        else if (previous.bottom == selection.bottom)
            strip.bottom = min(extent.bottom, overlap.top + SELECTION_BORDER);
        InvalidateRect(hwnd, &strip, FALSE);
    }
}

// Paint only on the overlay so the grips never enter the clipboard bitmap.
static void drawHandles(HDC dc) {
    int radius = MulDiv(HANDLE_SIZE, gripDpi, 96) / 2;
    for (int i = 0; i < ARRAYSIZE(selectionEdges); ++i) {
        ToolbarPoint p = selectionHandle(toolbarRect(selection), selectionEdges[i]);
        RECT grip = {(LONG)p.x - radius, (LONG)p.y - radius, (LONG)p.x + radius + 1, (LONG)p.y + radius + 1};
        SetDCBrushColor(dc, barColor(BAR_NAVY));
        FillRect(dc, &grip, GetStockObject(DC_BRUSH));
        InflateRect(&grip, -1, -1);
        SetDCBrushColor(dc, barColor(BAR_MINT));
        FillRect(dc, &grip, GetStockObject(DC_BRUSH));
    }
}

// Dim only the preview, keeping the clipboard image free of UI decorations.
static void drawPreview(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    BOOL selected = !IsRectEmpty(&selection);
    int saved = editing && !resizeEdge ? SaveDC(dc) : 0;
    if (selected) {
        RECT inner = selection, copy;
        SetDCBrushColor(dc, barColor(BAR_MINT));
        for (int i = 0; i < SELECTION_BORDER && !IsRectEmpty(&inner); ++i) {
            FrameRect(dc, &inner, GetStockObject(DC_BRUSH));
            InflateRect(&inner, -1, -1);
        }
        if (IntersectRect(&copy, &inner, &ps.rcPaint)) {
            if (editing)
                drawScreenshotEdit(dc, copy);
            else
                BitBlt(dc, copy.left, copy.top, copy.right - copy.left, copy.bottom - copy.top,
                       desktop, copy.left, copy.top, SRCCOPY);
        }
        ExcludeClipRect(dc, selection.left, selection.top, selection.right, selection.bottom);
    }
    RECT dirty;
    if (GetClipBox(dc, &dirty) > NULLREGION) {
        int w = dirty.right - dirty.left, h = dirty.bottom - dirty.top;
        PatBlt(dc, dirty.left, dirty.top, w, h, BLACKNESS);
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 127, 0};
        AlphaBlend(dc, dirty.left, dirty.top, w, h, desktop, dirty.left, dirty.top, w, h, blend);
    }
    if (saved) {
        RestoreDC(dc, saved);
        drawHandles(dc);
    }
    if (!selected) {
        int dpi = GetDeviceCaps(dc, LOGPIXELSY);
        int center = GetSystemMetrics(SM_CXSCREEN) / 2 - GetSystemMetrics(SM_XVIRTUALSCREEN);
        int top = MulDiv(36, dpi, 96) - GetSystemMetrics(SM_YVIRTUALSCREEN);
        drawSelectionHint(dc, center, top, dpi);
    }
    EndPaint(hwnd, &ps);
}

// A white cross with a black outline stays visible on both the shade and the selection.
static HCURSOR selectionCursor(void) {
    static HCURSOR cursor;
    if (!cursor) {
        BYTE mask[32][4], white[32][4] = {0};
        FillMemory(mask, sizeof(mask), 0xff);
        for (int y = 1; y < 30; ++y) {
            for (int x = 1; x < 30; ++x) {
                int dx = abs(x - 15), dy = abs(y - 15);
                BYTE bit = (BYTE)(0x80 >> (x % 8));
                if (dx <= 1 || dy <= 1)
                    mask[y][x / 8] &= ~bit;
                if ((dx == 0 || dy == 0) && max(dx, dy) < 14)
                    white[y][x / 8] |= bit;
            }
        }
        cursor = CreateCursor(GetModuleHandleW(NULL), 15, 15, 32, 32, mask, white);
    }
    return cursor ? cursor : LoadCursorW(NULL, IDC_CROSS);
}

// Close the editor before its parent and keep only the confirmed annotation bitmap.
static void closeSelection(HWND hwnd, int mode, BOOL failed) {
    HBITMAP edited = NULL;
    if (editing) {
        resizeEdge = 0;
        editing = FALSE;
        edited = endScreenshotEdit(mode != CAPTURE_CANCEL);
    }
    DestroyWindow(hwnd);
    finish(mode, failed, edited);
}

// Start recordings immediately, but lock a screenshot until the user confirms it.
static void lockSelection(HWND hwnd, int mode) {
    if (recording) {
        SendMessageW(hwnd, WM_CLOSE, mode, 0);
        return;
    }
    if (GetCapture() == hwnd)
        ReleaseCapture();
    gripDpi = GetDeviceCaps(desktop, LOGPIXELSY);
    editing = beginScreenshotEdit(hwnd, desktop, selection);
    if (!editing)
        closeSelection(hwnd, CAPTURE_CANCEL, TRUE);
    else
        InvalidateRect(hwnd, NULL, FALSE);
}

// Give the border priority only at the start of a gesture, never during an annotation.
static int resizeMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    if (!resizeEdge) {
        if ((msg != WM_LBUTTONDOWN && msg != WM_SETCURSOR) || GetCapture() == hwnd)
            return EDIT_PASS;
        if (msg == WM_SETCURSOR) {
            if ((HWND)wp != hwnd || LOWORD(lp) != HTCLIENT)
                return EDIT_PASS;
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
        }
        // Windows tags mouse events promoted from a pen or touchscreen.
        BOOL touch = (GetMessageExtraInfo() & 0xffffff00) == 0xff515700;
        int reach = MulDiv(touch ? 14 : EDGE_REACH, gripDpi, 96);
        int edge = selectionEdgeAt(toolbarRect(selection), p.x, p.y, reach);
        if (!edge)
            return EDIT_PASS;
        LPCWSTR cursor = edge == EDGE_LEFT || edge == EDGE_RIGHT ? IDC_SIZEWE :
                         edge == EDGE_TOP || edge == EDGE_BOTTOM ? IDC_SIZENS :
                         edge == (EDGE_TOP | EDGE_LEFT) || edge == (EDGE_BOTTOM | EDGE_RIGHT) ?
                         IDC_SIZENWSE : IDC_SIZENESW;
        SetCursor(LoadCursorW(NULL, cursor));
        if (msg == WM_LBUTTONDOWN) {
            if (!resizeScreenshotEdit(hwnd, NULL))
                return EDIT_ERROR;
            start = p;
            resizeStart = selection;
            resizeEdge = edge;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return EDIT_HANDLED;
    }
    if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP) {
        RECT previous = selection;
        ToolbarRect r = resizeSelection(toolbarRect(resizeStart), resizeEdge, (ToolbarPoint){start.x, start.y},
                                        (ToolbarPoint){p.x, p.y}, toolbarRect(bounds));
        SetRect(&selection, (LONG)r.left, (LONG)r.top, (LONG)r.right, (LONG)r.bottom);
        if (msg == WM_MOUSEMOVE) {
            invalidateDrag(hwnd, previous);
            return EDIT_HANDLED;
        }
    } else if (msg == WM_CAPTURECHANGED || (msg == WM_KEYDOWN && wp == VK_ESCAPE)) {
        selection = resizeStart;
    } else {
        return msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_COMMAND ? EDIT_HANDLED : EDIT_PASS;
    }
    resizeEdge = 0;
    if (GetCapture() == hwnd)
        ReleaseCapture();
    resizeScreenshotEdit(hwnd, &selection);
    InvalidateRect(hwnd, NULL, FALSE);
    return EDIT_HANDLED;
}

// Route locked screenshots to the editor and keep the frozen desktop on deselection.
static LRESULT CALLBACK selectProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (scrolling) {
        int action = scrollingMessage(hwnd, msg, wp, lp);
        if (action == EDIT_COPY || action == EDIT_CANCEL) {
            HBITMAP result = endScrolling(hwnd, action == EDIT_COPY);
            endScreenshotEdit(FALSE);
            DestroyWindow(hwnd);
            scrolling = FALSE;
            finish(result ? CAPTURE_REGION : CAPTURE_CANCEL, action == EDIT_COPY && !result, result);
        }
        if (action != EDIT_PASS)
            return msg == WM_SETCURSOR;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (editing) {
        if (msg == WM_CTLCOLOREDIT)
            return (LRESULT)screenshotTextBrush((HDC)wp);
        int action = resizeMessage(hwnd, msg, wp, lp);
        if (action == EDIT_PASS)
            action = screenshotEditMessage(hwnd, msg, wp, lp);
        if (action == EDIT_SCROLL) {
            editing = FALSE;
            DeleteDC(desktop);
            desktop = NULL;
            DeleteObject(frame);
            frame = NULL;
            scrolling = TRUE;
            const WCHAR *error = beginScrolling(hwnd, selection);
            if (error) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
                MessageBoxW(NULL, error, L"TiCap", MB_ICONWARNING);
            }
        } else if (action == EDIT_DESELECT) {
            editing = FALSE;
            endScreenshotEdit(FALSE);
            SetRectEmpty(&selection);
            InvalidateRect(hwnd, NULL, FALSE);
            SetCursor(selectionCursor());
        } else if (action == EDIT_COPY || action == EDIT_CANCEL || action == EDIT_ERROR) {
            closeSelection(hwnd, action == EDIT_COPY ? CAPTURE_REGION : CAPTURE_CANCEL, action == EDIT_ERROR);
        }
        if (action != EDIT_PASS)
            return msg == WM_SETCURSOR || msg == WM_DRAWITEM;
    }
    switch (msg) {
    case WM_PAINT:
        drawPreview(hwnd);
        return 0;
    case WM_SETCURSOR:
        if (!editing && closeHot) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        start = (POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        closePressed = IsRectEmpty(&selection) && PtInRect(&closeBounds, start);
        SetCapture(hwnd);
        if (closePressed)
            return 0;
        startLimit = dragLimit(start);
        if (tooSmall) {
            RECT hint = {0, hintBounds.top, bounds.right, hintBounds.bottom};
            InvalidateRect(hwnd, &hint, FALSE);
        }
        tooSmall = FALSE;
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd && !closePressed) {
            RECT previous = selection;
            selectTo(lp);
            invalidateDrag(hwnd, previous);
        } else {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            BOOL hot = IsRectEmpty(&selection) && PtInRect(&closeBounds, p);
            if (hot != closeHot) {
                closeHot = hot;
                SetCursor(hot ? LoadCursorW(NULL, IDC_HAND) : selectionCursor());
                InvalidateRect(hwnd, &closeBounds, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) {
            if (closePressed) {
                POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                closePressed = FALSE;
                ReleaseCapture();
                if (PtInRect(&closeBounds, p))
                    SendMessageW(hwnd, WM_CLOSE, CAPTURE_CANCEL, 0);
                return 0;
            }
            RECT previous = selection;
            selectTo(lp);
            ReleaseCapture();
            if (IsRectEmpty(&selection)) {
                invalidateDrag(hwnd, previous);
                return 0;
            }
            if (recording && !recordingSize(selection).cx) {
                tooSmall = TRUE;
                SetRectEmpty(&selection);
                RECT hint = {0, hintBounds.top, bounds.right, hintBounds.bottom};
                InvalidateRect(hwnd, &hint, FALSE);
                InvalidateRect(hwnd, &previous, FALSE);
                return 0;
            }
            lockSelection(hwnd, CAPTURE_REGION);
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (msg == WM_SYSKEYDOWN && wp != VK_RETURN)
            break;
        if (!recording && (HIWORD(lp) & KF_REPEAT))
            return 0;
        if (wp == VK_RETURN) {
            if (HIWORD(lp) & KF_ALTDOWN) {
                selection = bounds;
            } else {
                MONITORINFO info = {.cbSize = sizeof(info)};
                if (!GetMonitorInfoW(captureMonitor(bounds), &info))
                    return 0;
                selection = info.rcMonitor;
                OffsetRect(&selection, -GetSystemMetrics(SM_XVIRTUALSCREEN), -GetSystemMetrics(SM_YVIRTUALSCREEN));
            }
            lockSelection(hwnd, CAPTURE_SCREEN);
        } else if (wp == VK_ESCAPE) {
            if (!recording && GetCapture() == hwnd && !closePressed) {
                ReleaseCapture();
                SetRectEmpty(&selection);
                InvalidateRect(hwnd, NULL, FALSE);
            } else
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_KILLFOCUS:
    case WM_RBUTTONDOWN:
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_CLOSE:
        closeSelection(hwnd, (int)wp, FALSE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Keep the toolbar hidden until the active selection finishes.
BOOL desktopSelectionActive(void) {
    return owner != NULL;
}

// Freeze all monitors only after the compositor has removed the toolbar.
void selectDesktop(HWND toolbar, BOOL fullScreen, BOOL video) {
    if (owner)
        return;
    dismissCaptureNotice();
    recording = video;
    tooSmall = closeHot = closePressed = FALSE;
    owner = toolbar;
    restore = IsWindowVisible(toolbar);
    if (restore)
        ShowWindow(toolbar, SW_HIDE);
    // A pending composition can finish before the hide reaches the next frame.
    DwmFlush();
    DwmFlush();
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    SetRect(&bounds, 0, 0, w, h);
    selection = bounds;
    if (video && fullScreen) {
        finish(CAPTURE_SCREEN, FALSE, NULL);
        return;
    }
    HDC screen = GetDC(NULL);
    if (screen) {
        frame = snapshot(screen, (RECT){x, y, x + w, y + h}, SRCCOPY | CAPTUREBLT);
        ReleaseDC(NULL, screen);
    }
    if (!frame) {
        finish(CAPTURE_CANCEL, TRUE, NULL);
        return;
    }
    if (!fullScreen)
        SetRectEmpty(&selection);
    SetRectEmpty(&hintBounds);
    SetRectEmpty(&closeBounds);
    desktop = CreateCompatibleDC(NULL);
    if (!desktop || !SelectObject(desktop, frame)) {
        finish(CAPTURE_CANCEL, TRUE, NULL);
        return;
    }
    WNDCLASSW wc = {.lpfnWndProc = selectProc, .hInstance = GetModuleHandleW(NULL),
                    .hCursor = selectionCursor(), .lpszClassName = L"TiCapSelection"};
    RegisterClassW(&wc);
    HWND overlay = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"TiCap",
        WS_POPUP | (video ? 0 : WS_CLIPCHILDREN), x, y, w, h, NULL, NULL, wc.hInstance, NULL);
    if (!overlay) {
        finish(CAPTURE_CANCEL, TRUE, NULL);
        return;
    }
    BOOL disable = TRUE;
    DwmSetWindowAttribute(overlay, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
    ShowWindow(overlay, SW_SHOW);
    SetForegroundWindow(overlay);
    SetCursor(wc.hCursor);
    if (fullScreen)
        lockSelection(overlay, CAPTURE_SCREEN);
}
