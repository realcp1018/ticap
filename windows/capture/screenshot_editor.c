#include "screenshot_editor.h"
#include "ui/screenshot_tools.h"
#include "../../common/arrow.h"
#include <commctrl.h>
#include <windowsx.h>

// Keep one record per gesture, including the style in effect when it started.
typedef struct Mark {
    struct Mark *next;
    ShotTool tool;
    RECT rect, crop;
    POINT *points;
    int count, capacity;
    WCHAR *text;
} Mark;

static RECT area, canvasArea;
static HDC source, canvas, grid;
static HBITMAP image, pixels;
static HPEN brushPen;
static Mark *first, *last, *pending;
static POINT anchor, dragPoint;
static HWND input;
static HFONT inputFont;
static ShotTool textStyle;
static RECT textBox;

// Cache a transparent brush cursor with a white inner rim and a black outer rim.
static HCURSOR mosaicCursor(int size) {
    static HCURSOR cursor;
    static int diameter;
    if (cursor && diameter != size) {
        if (GetCursor() == cursor)
            SetCursor(LoadCursorW(NULL, IDC_ARROW));
        DestroyCursor(cursor);
        cursor = NULL;
    }
    if (!size || cursor)
        return cursor;
    // Monochrome cursor rows are word aligned. Use doubled pixel centers for odd diameters.
    int side = (size + 2 + 15) & ~15;
    int center = side + (size & 1);
    int bytes = side * side / 8;
    BYTE *mask = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 2 * bytes);
    if (!mask)
        return LoadCursorW(NULL, IDC_CROSS);
    FillMemory(mask, bytes, 0xff);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            int dx = 2 * x + 1 - center, dy = 2 * y + 1 - center;
            int d = dx * dx + dy * dy;
            if (d < (size - 2) * (size - 2) || d >= (size + 2) * (size + 2))
                continue;
            int offset = (y * side + x) / 8;
            BYTE bit = (BYTE)(0x80 >> (x % 8));
            mask[offset] &= ~bit;
            if (d < size * size)
                mask[bytes + offset] |= bit;
        }
    }
    cursor = CreateCursor(GetModuleHandleW(NULL), side / 2, side / 2, side, side, mask, mask + bytes);
    HeapFree(GetProcessHeap(), 0, mask);
    diameter = size;
    return cursor ? cursor : LoadCursorW(NULL, IDC_CROSS);
}

// Discard the variable data belonging to a single gesture.
static void freeMark(Mark *mark) {
    if (mark->points)
        HeapFree(GetProcessHeap(), 0, mark->points);
    if (mark->text)
        HeapFree(GetProcessHeap(), 0, mark->text);
    HeapFree(GetProcessHeap(), 0, mark);
}

// Paint the annotated overlap first so a newly exposed strip never flashes unmasked pixels.
static BOOL paintCrop(HDC target, RECT rect) {
    RECT overlap;
    int saved = 0;
    if (canvas && IntersectRect(&overlap, &rect, &canvasArea)) {
        if (!BitBlt(target, overlap.left, overlap.top, overlap.right - overlap.left, overlap.bottom - overlap.top,
                    canvas, overlap.left, overlap.top, SRCCOPY))
            return FALSE;
        if (EqualRect(&overlap, &rect))
            return TRUE;
        saved = SaveDC(target);
        if (!saved)
            return FALSE;
        if (ExcludeClipRect(target, overlap.left, overlap.top, overlap.right, overlap.bottom) == ERROR) {
            RestoreDC(target, saved);
            return FALSE;
        }
    }
    BOOL ok = BitBlt(target, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     source, rect.left, rect.top, SRCCOPY);
    if (saved)
        RestoreDC(target, saved);
    return ok;
}

// Grow only when drawing in a new region. Keep hidden marks until the final copy.
static BOOL prepareCanvas(BOOL crop) {
    RECT next = area;
    if (canvas && !crop)
        UnionRect(&next, &canvasArea, &area);
    if (canvas && EqualRect(&next, &canvasArea))
        return TRUE;
    HDC dc = CreateCompatibleDC(source);
    HBITMAP bitmap = CreateCompatibleBitmap(source, next.right - next.left, next.bottom - next.top);
    if (!dc || !bitmap || !SelectObject(dc, bitmap) || !SetViewportOrgEx(dc, -next.left, -next.top, NULL) ||
        !paintCrop(dc, next)) {
        if (dc)
            DeleteDC(dc);
        if (bitmap)
            DeleteObject(bitmap);
        return FALSE;
    }
    if (canvas) {
        DeleteDC(canvas);
        DeleteObject(image);
    }
    canvas = dc;
    image = bitmap;
    canvasArea = next;
    return TRUE;
}

// Sample the image before each stroke so overlapping dabs share one pixel grid.
static BOOL prepareGrid(const Mark *mark) {
    ShotTool tool = mark->tool;
    RECT crop = mark->crop;
    int grain = tool.grain;
    int w = crop.right - crop.left, h = crop.bottom - crop.top;
    int cols = (w + grain - 1) / grain, rows = (h + grain - 1) / grain;
    grid = CreateCompatibleDC(source);
    pixels = CreateCompatibleBitmap(source, cols, rows);
    brushPen = CreatePen(PS_SOLID, tool.size, 0);
    if (!grid || !pixels || !brushPen || !SelectObject(grid, pixels) || !SelectObject(canvas, brushPen))
        return FALSE;
    SetStretchBltMode(grid, HALFTONE);
    SetBrushOrgEx(grid, 0, 0, NULL);
    SetStretchBltMode(canvas, COLORONCOLOR);
    return StretchBlt(grid, 0, 0, cols, rows, canvas, crop.left, crop.top, w, h, SRCCOPY);
}

// Release the stroke's pen and low-resolution sample when the brush is lifted.
static void releaseGrid(void) {
    if (brushPen) {
        SelectObject(canvas, GetStockObject(BLACK_PEN));
        DeleteObject(brushPen);
        brushPen = NULL;
    }
    if (grid)
        DeleteDC(grid);
    if (pixels)
        DeleteObject(pixels);
    grid = NULL;
    pixels = NULL;
}

// Clip the pixel grid to a round dab or a continuous, round-ended stroke.
static BOOL mosaicSegment(const Mark *mark, POINT a, POINT b) {
    ShotTool tool = mark->tool;
    RECT crop = mark->crop;
    if (a.x == b.x && a.y == b.y) {
        // GDI regions use bitmap coordinates and exclude the bottom and right edges.
        int x = a.x - canvasArea.left - tool.size / 2, y = a.y - canvasArea.top - tool.size / 2;
        HRGN circle = CreateEllipticRgn(x, y, x + tool.size + 1, y + tool.size + 1);
        if (!circle)
            return FALSE;
        int clip = SelectClipRgn(canvas, circle);
        DeleteObject(circle);
        if (clip == ERROR)
            return FALSE;
    } else if (!BeginPath(canvas) || !MoveToEx(canvas, a.x, a.y, NULL) || !LineTo(canvas, b.x, b.y) ||
               !EndPath(canvas) || !WidenPath(canvas) || !SelectClipPath(canvas, RGN_COPY))
        return FALSE;
    RECT bounds;
    int g = tool.grain;
    if (IntersectClipRect(canvas, crop.left, crop.top, crop.right, crop.bottom) == ERROR ||
        GetClipBox(canvas, &bounds) == ERROR) {
        SelectClipRgn(canvas, NULL);
        return FALSE;
    }
    int left = (bounds.left - crop.left) / g, top = (bounds.top - crop.top) / g;
    int w = (bounds.right - crop.left + g - 1) / g - left;
    int h = (bounds.bottom - crop.top + g - 1) / g - top;
    BOOL ok = StretchBlt(canvas, crop.left + left * g, crop.top + top * g, w * g, h * g,
                         grid, left, top, w, h, SRCCOPY);
    SelectClipRgn(canvas, NULL);
    return ok;
}

// Share the font between the native input control and the final bitmap.
static HFONT annotationFont(int size) {
    return CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

// Use the same geometry for the drag preview, the final bitmap and undo replay.
static BOOL drawShape(HDC dc, const Mark *mark) {
    RECT r = mark->rect;
    if (IsRectEmpty(&r))
        return TRUE;
    if (mark->tool.kind == SHOT_ARROW) {
        int saved = SaveDC(dc);
        if (!saved)
            return FALSE;
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        SetDCBrushColor(dc, mark->tool.color);
        SetDCPenColor(dc, mark->tool.color);
        BOOL ok = Polygon(dc, mark->points, ARROW_POINTS);
        RestoreDC(dc, saved);
        return ok;
    }
    HPEN pen = CreatePen(PS_SOLID, mark->tool.size, mark->tool.color);
    if (!pen)
        return FALSE;
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    BOOL ok = mark->tool.kind == SHOT_ELLIPSE ? Ellipse(dc, r.left, r.top, r.right, r.bottom)
                                              : Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    return ok;
}

// Replay a single command against the current contents of the working bitmap.
static BOOL applyMark(const Mark *mark) {
    ShotTool tool = mark->tool;
    if (tool.kind == SHOT_MOSAIC) {
        if (!prepareGrid(mark))
            return FALSE;
        for (int i = 0; i < mark->count; ++i) {
            if (!mosaicSegment(mark, mark->points[max(0, i - 1)], mark->points[i]))
                return FALSE;
        }
        releaseGrid();
        return TRUE;
    }
    if (tool.kind == SHOT_TEXT) {
        HFONT font = annotationFont(tool.size);
        if (!font)
            return FALSE;
        HGDIOBJ old = SelectObject(canvas, font);
        SetBkMode(canvas, TRANSPARENT);
        SetTextColor(canvas, tool.color);
        RECT r = mark->rect;
        int height = DrawTextW(canvas, mark->text, -1, &r, DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL);
        SelectObject(canvas, old);
        DeleteObject(font);
        return height != 0;
    }
    RECT crop = mark->crop;
    BOOL ok = IntersectClipRect(canvas, crop.left, crop.top, crop.right, crop.bottom) != ERROR &&
              drawShape(canvas, mark);
    SelectClipRgn(canvas, NULL);
    return ok;
}

// Store the gesture for undo. Mosaic strokes are already painted incrementally.
static BOOL commitMark(HWND hwnd, Mark *mark) {
    if (last)
        last->next = mark;
    else
        first = mark;
    last = mark;
    enableScreenshotUndo(TRUE);
    InvalidateRect(hwnd, &mark->rect, FALSE);
    return mark->tool.kind == SHOT_MOSAIC || applyMark(mark);
}

// Rebuild the working bitmap from the frozen desktop and the remaining gestures.
static BOOL undoMark(HWND hwnd) {
    if (!last)
        return TRUE;
    if (!BitBlt(canvas, canvasArea.left, canvasArea.top, canvasArea.right - canvasArea.left,
                canvasArea.bottom - canvasArea.top, source, canvasArea.left, canvasArea.top, SRCCOPY))
        return FALSE;
    Mark *previous = NULL;
    for (Mark *mark = first; mark != last; mark = mark->next) {
        if (!applyMark(mark))
            return FALSE;
        previous = mark;
    }
    freeMark(last);
    last = previous;
    if (last)
        last->next = NULL;
    else
        first = NULL;
    enableScreenshotUndo(last != NULL);
    InvalidateRect(hwnd, &area, FALSE);
    return TRUE;
}

// Record pointer positions rather than storing a bitmap for each brush stroke.
static BOOL extendMark(HWND hwnd, POINT p, BOOL shift) {
    p.x = max(area.left, min(area.right - 1, p.x));
    p.y = max(area.top, min(area.bottom - 1, p.y));
    Mark *mark = pending;
    RECT dirty;
    if (mark->tool.kind == SHOT_MOSAIC) {
        POINT from = mark->count ? mark->points[mark->count - 1] : p;
        if (mark->count && from.x == p.x && from.y == p.y)
            return TRUE;
        if (mark->count == mark->capacity) {
            int count = mark->capacity ? mark->capacity * 2 : 64;
            SIZE_T bytes = count * sizeof(POINT);
            POINT *points = mark->points ? HeapReAlloc(GetProcessHeap(), 0, mark->points, bytes)
                                         : HeapAlloc(GetProcessHeap(), 0, bytes);
            if (!points)
                return FALSE;
            mark->points = points;
            mark->capacity = count;
        }
        mark->points[mark->count++] = p;
        if (!mosaicSegment(mark, from, p))
            return FALSE;
        SetRect(&dirty, min(from.x, p.x), min(from.y, p.y), max(from.x, p.x) + 1, max(from.y, p.y) + 1);
        int margin = (mark->tool.size + 1) / 2;
        InflateRect(&dirty, margin, margin);
        UnionRect(&mark->rect, &mark->rect, &dirty);
    } else if (mark->tool.kind == SHOT_ARROW) {
        dragPoint = p;
        ArrowPoint outline[ARROW_POINTS];
        ArrowPoint start = {anchor.x - area.left, anchor.y - area.top};
        ArrowPoint tip = {p.x - area.left, p.y - area.top};
        ArrowPoint limit = {area.right - area.left - 1, area.bottom - area.top - 1};
        int count = arrowOutline(outline, start, tip, mark->tool.size, shift, limit);
        RECT old = mark->rect;
        SetRectEmpty(&mark->rect);
        for (int i = 0; i < count; ++i) {
            LONG x = area.left + lround(outline[i].x), y = area.top + lround(outline[i].y);
            mark->points[i] = (POINT){x, y};
            RECT pixel = {x, y, x + 1, y + 1};
            UnionRect(&mark->rect, &mark->rect, &pixel);
        }
        UnionRect(&dirty, &old, &mark->rect);
    } else {
        RECT old = mark->rect;
        SetRect(&mark->rect, min(anchor.x, p.x), min(anchor.y, p.y), max(anchor.x, p.x), max(anchor.y, p.y));
        UnionRect(&dirty, &old, &mark->rect);
        InflateRect(&dirty, mark->tool.size, mark->tool.size);
    }
    InvalidateRect(hwnd, &dirty, FALSE);
    return TRUE;
}

// Compose the live outline offscreen to avoid exposing the unmarked image between paints.
void drawScreenshotEdit(HDC target, RECT dirty) {
    if (!pending || pending->tool.kind == SHOT_MOSAIC) {
        paintCrop(target, dirty);
        return;
    }
    int w = dirty.right - dirty.left, h = dirty.bottom - dirty.top;
    HDC preview = CreateCompatibleDC(target);
    HBITMAP buffer = CreateCompatibleBitmap(target, w, min(h, 256));
    if (preview && buffer && SelectObject(preview, buffer)) {
        for (int y = dirty.top; y < dirty.bottom; y += 256) {
            int rows = min(256, dirty.bottom - y);
            SetViewportOrgEx(preview, -dirty.left, -y, NULL);
            BitBlt(preview, dirty.left, y, w, rows, canvas, dirty.left, y, SRCCOPY);
            drawShape(preview, pending);
            BitBlt(target, dirty.left, y, w, rows, preview, dirty.left, y, SRCCOPY);
        }
    }
    if (preview)
        DeleteDC(preview);
    if (buffer)
        DeleteObject(buffer);
}

// Read Unicode input without imposing a fixed text length on the annotation.
static WCHAR *readInput(void) {
    int length = GetWindowTextLengthW(input);
    WCHAR *text = HeapAlloc(GetProcessHeap(), 0, (length + 1) * sizeof(WCHAR));
    if (text)
        GetWindowTextW(input, text, length + 1);
    return text;
}

// Grow the editor as the user types and shift it inward near selection edges.
static void fitInput(void) {
    WCHAR *text = readInput();
    if (!text)
        return;
    HDC dc = GetDC(input);
    HGDIOBJ old = SelectObject(dc, inputFont);
    TEXTMETRICW metrics;
    GetTextMetricsW(dc, &metrics);
    int w = area.right - area.left, h = area.bottom - area.top;
    RECT r = {0, 0, max(1, w - 8), 0};
    DrawTextW(dc, text, -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL);
    SelectObject(dc, old);
    ReleaseDC(input, dc);
    int needed = max(textStyle.size, r.right) + 12;
    int x = max(area.left, min(anchor.x, area.right - needed));
    int width = min(area.right - x, max(5 * textStyle.size, needed));
    int height = min(h, max(metrics.tmHeight, r.bottom) + 6);
    int length = lstrlenW(text);
    if (length && text[length - 1] == L'\n')
        height = min(h, height + metrics.tmHeight);
    HeapFree(GetProcessHeap(), 0, text);
    int y = min(anchor.y, area.bottom - height);
    SetRect(&textBox, x + 3, y + 2, x + width - 3, y + height - 2);
    SetWindowPos(input, HWND_BOTTOM, x, y, width, height, SWP_NOACTIVATE);
    RECT inside = {2, 1, width - 4, height - 3};
    SendMessageW(input, EM_SETRECT, 0, (LPARAM)&inside);
}

// Keep even white and black text legible while its native editor is open.
HBRUSH screenshotTextBrush(HDC dc) {
    COLORREF bg = textStyle.color == RGB(0, 0, 0) ? RGB(242, 245, 250) : RGB(29, 37, 49);
    SetTextColor(dc, textStyle.color);
    SetBkColor(dc, bg);
    SetDCBrushColor(dc, bg);
    return GetStockObject(DC_BRUSH);
}

// Apply palette changes to the live input before committing the text.
static BOOL styleInput(ShotTool tool) {
    // Leave space for the font's ascent, descent and edit border in short selections.
    tool.size = min(tool.size, max(1, (area.bottom - area.top - 6) * 3 / 4));
    HFONT font = annotationFont(tool.size);
    if (!font)
        return FALSE;
    textStyle = tool;
    SendMessageW(input, WM_SETFONT, (WPARAM)font, FALSE);
    if (inputFont)
        DeleteObject(inputFont);
    inputFont = font;
    fitInput();
    InvalidateRect(input, NULL, TRUE);
    return TRUE;
}

// Enter ends text entry, Shift+Enter inserts a line, and Escape goes to the selector.
static LRESULT CALLBACK inputProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)id;
    (void)data;
    if (msg == WM_KEYDOWN && (wp == VK_ESCAPE || (wp == VK_RETURN && !(GetKeyState(VK_SHIFT) & 0x8000))))
        return SendMessageW(GetParent(hwnd), msg, wp, lp);
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// Use the system edit control so keyboard layouts and IME composition work normally.
static BOOL startInput(HWND hwnd, ShotTool tool) {
    input = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER |
        ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, 0, 0, 0, 0,
        hwnd, NULL, GetModuleHandleW(NULL), NULL);
    if (!input || !SetWindowSubclass(input, inputProc, 0, 0) || !styleInput(tool))
        return FALSE;
    ShowWindow(input, SW_SHOW);
    SetFocus(input);
    enableScreenshotUndo(TRUE);
    return TRUE;
}

// Remove the input control, optionally retaining its text as one undoable mark.
static BOOL finishInput(HWND hwnd, BOOL keep) {
    if (!input)
        return TRUE;
    if (keep && GetWindowTextLengthW(input)) {
        fitInput();
        if (!prepareCanvas(FALSE))
            return FALSE;
        Mark *mark = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Mark));
        if (!mark)
            return FALSE;
        mark->tool = textStyle;
        mark->crop = area;
        mark->rect = textBox;
        mark->text = readInput();
        if (!mark->text) {
            freeMark(mark);
            return FALSE;
        }
        if (!commitMark(hwnd, mark))
            return FALSE;
    }
    if (GetFocus() == input)
        SetFocus(hwnd);
    DestroyWindow(input);
    input = NULL;
    if (inputFont)
        DeleteObject(inputFont);
    inputFont = NULL;
    enableScreenshotUndo(last != NULL);
    return TRUE;
}

// Finish the current drag as one command, ignoring zero-area outlines.
static BOOL finishDrag(HWND hwnd) {
    Mark *mark = pending;
    pending = NULL;
    if (GetCapture() == hwnd)
        ReleaseCapture();
    releaseGrid();
    if (IsRectEmpty(&mark->rect)) {
        freeMark(mark);
        return TRUE;
    }
    return commitMark(hwnd, mark);
}

// Route input only after a screenshot selection has been locked.
int screenshotEditMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    if (pending && pending->tool.kind == SHOT_ARROW && (msg == WM_KEYDOWN || msg == WM_KEYUP) && wp == VK_SHIFT)
        return extendMark(hwnd, dragPoint, msg == WM_KEYDOWN) ? EDIT_HANDLED : EDIT_ERROR;
    switch (msg) {
    case WM_KILLFOCUS:
        if (IsChild(hwnd, (HWND)wp))
            return EDIT_HANDLED;
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && input)
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        break;
    case WM_LBUTTONDOWN: {
        if (!finishInput(hwnd, TRUE))
            return EDIT_ERROR;
        ShotTool tool = screenshotTool();
        if (!PtInRect(&area, p) || !tool.kind || pending)
            return EDIT_HANDLED;
        anchor = p;
        if (tool.kind == SHOT_TEXT)
            return startInput(hwnd, tool) ? EDIT_HANDLED : EDIT_ERROR;
        if (!prepareCanvas(FALSE))
            return EDIT_ERROR;
        pending = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Mark));
        if (!pending)
            return EDIT_ERROR;
        pending->tool = tool;
        pending->crop = area;
        if (tool.kind == SHOT_ARROW) {
            dragPoint = p;
            pending->points = HeapAlloc(GetProcessHeap(), 0, ARROW_POINTS * sizeof(POINT));
            if (!pending->points)
                return EDIT_ERROR;
        }
        if (tool.kind == SHOT_MOSAIC && (!prepareGrid(pending) || !extendMark(hwnd, p, FALSE)))
            return EDIT_ERROR;
        SetCapture(hwnd);
        return EDIT_HANDLED;
    }
    case WM_MOUSEMOVE:
    case WM_SETCURSOR: {
        if (msg == WM_SETCURSOR) {
            if ((HWND)wp != hwnd || LOWORD(lp) != HTCLIENT)
                break;
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
        } else {
            // Windows stops sending WM_SETCURSOR during a captured drag.
            if (!pending)
                return EDIT_HANDLED;
            if (!extendMark(hwnd, p, (wp & MK_SHIFT) != 0))
                return EDIT_ERROR;
            if (pending->tool.kind != SHOT_MOSAIC)
                return EDIT_HANDLED;
        }
        ShotTool tool = pending ? pending->tool : screenshotTool();
        if (!PtInRect(&area, p) || !tool.kind)
            SetCursor(LoadCursorW(NULL, IDC_ARROW));
        else if (tool.kind == SHOT_MOSAIC)
            SetCursor(mosaicCursor(tool.size));
        else if (tool.kind == SHOT_TEXT)
            SetCursor(LoadCursorW(NULL, IDC_IBEAM));
        else
            break;
        return EDIT_HANDLED;
    }
    case WM_LBUTTONUP:
        if (pending && (!extendMark(hwnd, p, (wp & MK_SHIFT) != 0) || !finishDrag(hwnd)))
            return EDIT_ERROR;
        return EDIT_HANDLED;
    case WM_CAPTURECHANGED:
        if (pending && !finishDrag(hwnd))
            return EDIT_ERROR;
        return EDIT_HANDLED;
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE || wp == VK_RETURN) {
            if (HIWORD(lp) & KF_REPEAT)
                return EDIT_HANDLED;
            if (wp == VK_ESCAPE)
                return EDIT_DESELECT;
            if (input)
                return finishInput(hwnd, TRUE) ? EDIT_HANDLED : EDIT_ERROR;
            if (pending && !finishDrag(hwnd))
                return EDIT_ERROR;
            return first && !prepareCanvas(TRUE) ? EDIT_ERROR : EDIT_COPY;
        }
        if (wp == 'Z' && (GetKeyState(VK_CONTROL) & 0x8000) && !pending)
            return undoMark(hwnd) ? EDIT_HANDLED : EDIT_ERROR;
        break;
    case WM_COMMAND:
        if (input && (HWND)lp == input && HIWORD(wp) == EN_CHANGE && inputFont) {
            fitInput();
            return EDIT_HANDLED;
        }
        if (wp == SHOT_CANCEL)
            return EDIT_CANCEL;
        if (wp == SHOT_COPY)
            return finishInput(hwnd, TRUE) && (!first || prepareCanvas(TRUE)) ? EDIT_COPY : EDIT_ERROR;
        if (wp == SHOT_UNDO && !pending)
            return (input ? finishInput(hwnd, FALSE) : undoMark(hwnd)) ? EDIT_HANDLED : EDIT_ERROR;
        if (wp == SHOT_TOOL_CHANGED && input) {
            ShotTool tool = screenshotTool();
            return (tool.kind == SHOT_TEXT ? styleInput(tool) : finishInput(hwnd, TRUE)) ? EDIT_HANDLED : EDIT_ERROR;
        }
        break;
    }
    return EDIT_PASS;
}

// Hold a reference to the immutable desktop for unedited previews and undo.
BOOL beginScreenshotEdit(HWND hwnd, HDC desktop, RECT selection) {
    source = desktop;
    area = selection;
    return showScreenshotTools(hwnd, selection);
}

// Commit live text before the first movement and update the crop only on release.
BOOL resizeScreenshotEdit(HWND hwnd, const RECT *selection) {
    if (selection)
        area = *selection;
    else if (!finishInput(hwnd, TRUE))
        return FALSE;
    positionScreenshotTools(selection);
    return TRUE;
}

// Transfer the working bitmap to the caller only when there are edits to publish.
HBITMAP endScreenshotEdit(BOOL copy) {
    if (input)
        finishInput(GetParent(input), FALSE);
    if (pending) {
        freeMark(pending);
        pending = NULL;
        ReleaseCapture();
    }
    closeScreenshotTools();
    mosaicCursor(0);
    releaseGrid();
    if (canvas)
        DeleteDC(canvas);
    HBITMAP result = copy && first ? image : NULL;
    if (image && !result)
        DeleteObject(image);
    source = canvas = NULL;
    image = NULL;
    while (first) {
        Mark *next = first->next;
        freeMark(first);
        first = next;
    }
    last = NULL;
    return result;
}
