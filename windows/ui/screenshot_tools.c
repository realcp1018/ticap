#include "screenshot_tools.h"
#include "toolbar.h"
#include "toolbar_style.h"
#include "capture/selection.h"
#include "language.h"
#include <commctrl.h>
#include <windowsx.h>

enum {
    GRIP = 1, MOSAIC, BOX, OVAL, ARROW, LETTER, SCROLL_SHOT, UNDO, CANCEL_SHOT, COPY_SHOT,
    SIZE_FIRST, GRAIN_FIRST = SIZE_FIRST + 3, COLOR_FIRST = GRAIN_FIRST + 3
};
enum { MAIN_WIDTH = 374 };
typedef struct {
    int id, left, width;
    WCHAR *tip;
} Button;
typedef struct {
    HWND hwnd, tips;
    Button buttons[10];
    int count, width, hover;
} Row;
static Row mainRow, options;
static HMONITOR toolDisplay;
static int dpi, active, brush, grain, line, fontSize, color;
static BOOL canUndo, above, optionsHidden, scrolling;
static POINT grip, gripStart;
static const int fontSizes[] = {16, 24, 36};
static const COLORREF palette[] = {
    RGB(255, 74, 80), RGB(255, 200, 51), RGB(35, 168, 255), RGB(255, 255, 255), RGB(0, 0, 0)
};

// Scale both the drawing and the hit areas on the chosen display.
static int px(int value) {
    return MulDiv(value, dpi, 96);
}

// Convert the current palette choices into a drawing style.
ShotTool screenshotTool(void) {
    const int brushes[] = {16, 32, 52}, grains[] = {5, 10, 16}, lines[] = {2, 4, 7};
    ShotTool tool = {.color = palette[color]};
    if (active == MOSAIC) {
        tool.kind = SHOT_MOSAIC;
        tool.size = px(brushes[brush]);
        tool.grain = px(grains[grain]);
    } else if (active == BOX || active == OVAL || active == ARROW) {
        tool.kind = active == ARROW ? SHOT_ARROW : active == OVAL ? SHOT_ELLIPSE : SHOT_RECT;
        tool.size = px(lines[line]);
    } else if (active == LETTER) {
        tool.kind = SHOT_TEXT;
        tool.size = px(fontSizes[fontSize]);
    }
    return tool;
}

// Reflect the selected annotation's color and size when reopening it.
void selectScreenshotText(ShotTool tool) {
    for (int i = 0; i < ARRAYSIZE(palette); ++i)
        if (palette[i] == tool.color)
            color = i;
    for (int i = 0; i < ARRAYSIZE(fontSizes); ++i)
        if (abs(px(fontSizes[i]) - tool.size) < abs(px(fontSizes[fontSize]) - tool.size))
            fontSize = i;
    redrawBar(options.hwnd);
}

// Build a row in logical units. Gaps separate related groups.
static void addButton(Row *row, int id, int width, WCHAR *tip) {
    row->buttons[row->count++] = (Button){id, row->width, width, tip};
    row->width += width;
}

// Recreate the native tooltip targets when the set of options changes.
static void layoutRow(Row *row) {
    row->count = row->hover = 0;
    row->width = 6;
    if (row == &mainRow) {
        addButton(row, GRIP, 22, UI(MOVE_TOOLBAR));
        addButton(row, MOSAIC, 36, UI(MOSAIC));
        addButton(row, BOX, 36, UI(RECTANGLE));
        addButton(row, OVAL, 36, UI(ELLIPSE));
        addButton(row, ARROW, 36, UI(ARROW));
        addButton(row, LETTER, 36, UI(WIN_ADD_TEXT));
        addButton(row, SCROLL_SHOT, 36, UI(SCROLLING_SCREENSHOT));
        row->width += 8;
        addButton(row, UNDO, 36, UI(WIN_UNDO));
        row->width += 8;
        addButton(row, CANCEL_SHOT, 36, UI(CANCEL_SCREENSHOT));
        addButton(row, COPY_SHOT, 36, scrolling ? UI(WIN_FINISH_SCROLL) : UI(WIN_COPY_SCREENSHOT));
    } else {
        WCHAR *brushes[] = {UI(WIN_SMALL_BRUSH), UI(WIN_MEDIUM_BRUSH), UI(WIN_LARGE_BRUSH)};
        WCHAR *lines[] = {UI(WIN_THIN_LINE), UI(WIN_MEDIUM_LINE), UI(WIN_THICK_LINE)};
        WCHAR *fonts[] = {UI(WIN_SMALL_TEXT), UI(WIN_MEDIUM_TEXT), UI(WIN_LARGE_TEXT)};
        BOOL stroke = active == BOX || active == OVAL || active == ARROW;
        for (int i = 0; i < 3; ++i)
            addButton(row, SIZE_FIRST + i, stroke ? 24 : 32,
                      active == MOSAIC ? brushes[i] : stroke ? lines[i] : fonts[i]);
        row->width += 8;
        if (active == MOSAIC) {
            addButton(row, GRAIN_FIRST, 32, UI(WIN_FINE_PIXELS));
            addButton(row, GRAIN_FIRST + 1, 32, UI(WIN_MEDIUM_PIXELS));
            addButton(row, GRAIN_FIRST + 2, 32, UI(WIN_COARSE_PIXELS));
        } else {
            WCHAR *colors[] = {UI(RED), UI(YELLOW), UI(BLUE), UI(WHITE), UI(BLACK)};
            for (int i = 0; i < (int)ARRAYSIZE(palette); ++i)
                addButton(row, COLOR_FIRST + i, 22, colors[i]);
        }
    }
    row->width += 6;
    if (row->tips)
        DestroyWindow(row->tips);
    row->tips = NULL;
    row->tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOFADE, 0, 0, 0, 0,
        row->hwnd, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(row->tips, TTM_SETDELAYTIME, TTDT_INITIAL, 350);
    TOOLINFOW tip = {.cbSize = TTTOOLINFOW_V2_SIZE, .uFlags = TTF_SUBCLASS, .hwnd = row->hwnd};
    for (int i = 0; i < row->count; ++i) {
        Button b = row->buttons[i];
        tip.uId = b.id;
        tip.lpszText = b.tip;
        SetRect(&tip.rect, px(b.left), 0, px(b.left + b.width), px(TOOLBAR_HEIGHT));
        SendMessageW(row->tips, TTM_ADDTOOLW, 0, (LPARAM)&tip);
    }
}

// Keep the selected tool and its current attributes visibly highlighted.
static BOOL checked(int id) {
    if (id >= COLOR_FIRST)
        return id == COLOR_FIRST + color;
    if (id >= GRAIN_FIRST)
        return id == GRAIN_FIRST + grain;
    if (id >= SIZE_FIRST)
        return id == SIZE_FIRST + (active == LETTER ? fontSize : active == MOSAIC ? brush : line);
    return id == active;
}

// Lock annotations while scrolling and keep existing marks out of a fresh capture.
static BOOL disabled(int id) {
    return (id == UNDO && !canUndo) || (id == SCROLL_SHOT && canUndo) || (scrolling && id <= UNDO);
}

// Paint the icons as geometry at four times the logical resolution.
static void drawButton(HDC dc, Button b, BOOL hover) {
    int id = b.id, x = b.left + b.width / 2, y = TOOLBAR_HEIGHT / 2;
    if (id == CANCEL_SHOT) {
        drawToolbarClose(dc, x, hover);
        return;
    }
    BOOL selected = checked(id);
    COLORREF ink = barColor(BAR_TEXT);
    if (disabled(id) && !selected) {
        ink = RGB(138, 154, 174);
        hover = FALSE;
    } else if (selected)
        ink = barColor(BAR_MINT);
    if (selected || hover) {
        int radius = min(15, (b.width - 2) / 2);
        SetDCBrushColor(dc, barColor(selected ? BAR_SELECTED : BAR_HOVER));
        RoundRect(dc, x - radius, 4, x + radius, 34, 20, 20);
    }
    SetDCBrushColor(dc, ink);
    if (id == GRIP) {
        SetDCBrushColor(dc, RGB(160, 174, 194));
        for (int j = -6; j <= 6; j += 6)
            for (int i = -3; i <= 3; i += 6)
                Ellipse(dc, x + i - 1, y + j - 1, x + i + 2, y + j + 2);
    } else if (id >= COLOR_FIRST) {
        if (selected)
            Ellipse(dc, x - 9, y - 9, x + 9, y + 9);
        SetDCBrushColor(dc, barColor(BAR_NAVY));
        Ellipse(dc, x - 7, y - 7, x + 7, y + 7);
        SetDCBrushColor(dc, palette[id - COLOR_FIRST]);
        Ellipse(dc, x - 6, y - 6, x + 6, y + 6);
    } else if (id == MOSAIC || id >= GRAIN_FIRST) {
        int count = id == MOSAIC ? 3 : 4 - (id - GRAIN_FIRST);
        int size = 18 / count;
        for (int j = 0; j < count; ++j) {
            for (int i = 0; i < count; ++i) {
                int left = x - count * size / 2 + i * size, top = y - count * size / 2 + j * size;
                SetDCBrushColor(dc, (i + j) % 2 ? RGB(116, 137, 159) : ink);
                Rectangle(dc, left, top, left + size - 1, top + size - 1);
            }
        }
    } else if (id >= SIZE_FIRST && active != LETTER) {
        int r = 2 + (id - SIZE_FIRST) * 2;
        Ellipse(dc, x - r, y - r, x + r, y + r);
    } else {
        HPEN pen = CreatePen(PS_SOLID, 2, ink);
        HGDIOBJ old = SelectObject(dc, pen);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        if (id == BOX) {
            Rectangle(dc, x - 9, y - 7, x + 9, y + 7);
        } else if (id == OVAL) {
            Ellipse(dc, x - 8, y - 8, x + 8, y + 8);
        } else if (id == ARROW) {
            POINT head[] = {{x-2,y-6}, {x+8,y-8}, {x+6,y+2}};
            Polyline(dc, head, ARRAYSIZE(head));
            MoveToEx(dc, x - 8, y + 8, NULL);
            LineTo(dc, x + 8, y - 8);
        } else if (id == LETTER || id >= SIZE_FIRST) {
            int h = id == LETTER ? 8 : 5 + 2 * (id - SIZE_FIRST);
            POINT top[] = {{x-h+1,y-h+3}, {x-h+1,y-h}, {x+h-1,y-h}, {x+h-1,y-h+3}};
            Polyline(dc, top, ARRAYSIZE(top));
            MoveToEx(dc, x, y - h, NULL);
            LineTo(dc, x, y + h);
            MoveToEx(dc, x - 3, y + h, NULL);
            LineTo(dc, x + 3, y + h);
        } else if (id == SCROLL_SHOT) {
            for (int i = -1; i <= 1; i += 2) {
                for (int j = -1; j <= 1; j += 2) {
                    POINT corner = {x + 10*i, y + 10*j};
                    POINT arc[] = {{x + 6*i, corner.y}, corner, corner, {corner.x, y + 6*j}};
                    PolyBezier(dc, arc, ARRAYSIZE(arc));
                }
            }
            POINT down[] = {{x,y+8}, {x+6,y-2}, {x+2,y-2}, {x+2,y-8},
                            {x-2,y-8}, {x-2,y-2}, {x-6,y-2}};
            Polygon(dc, down, ARRAYSIZE(down));
        } else if (id == UNDO) {
            POINT arrow[] = {{x-3,y-8}, {x-9,y-2}, {x-3,y+4}};
            POINT turn[] = {{x-9,y-2}, {x+4,y-2}, {x+9,y-2}, {x+9,y+8}};
            Polyline(dc, arrow, ARRAYSIZE(arrow));
            PolyBezier(dc, turn, ARRAYSIZE(turn));
        } else if (id == COPY_SHOT) {
            POINT tick[] = {{x-9,y}, {x-3,y+6}, {x+9,y-7}};
            Polyline(dc, tick, ARRAYSIZE(tick));
        }
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, old);
        DeleteObject(pen);
    }
}

// Draw the tool icons on the same rounded surface as the selector hint.
static void paintRow(Row *row) {
    PAINTSTRUCT ps;
    HDC target = BeginPaint(row->hwnd, &ps);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, row->width * 4, TOOLBAR_HEIGHT * 4);
    SelectObject(dc, bitmap);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, 1, 1, NULL);
    SetViewportExtEx(dc, 4, 4, NULL);
    fillToolbar(dc, row->width);
    for (int i = 0; i < row->count; ++i) {
        Button b = row->buttons[i];
        drawButton(dc, b, b.id == row->hover);
    }
    presentToolbar(row->hwnd, dc, TOOLBAR_RADIUS);
    DeleteDC(dc);
    DeleteObject(bitmap);
    EndPaint(row->hwnd, &ps);
}

// Refresh DPI and reserve room for both rows even when the options are hidden.
static ToolbarRect displayWork(HMONITOR display) {
    MONITORINFO info = {.cbSize = sizeof(info)};
    GetMonitorInfoW(display, &info);
    ToolbarRect work = toolbarRect(info.rcWork);
    if (dpi && display == toolDisplay)
        return work;
    toolDisplay = display;
    HMODULE library = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HRESULT (WINAPI *getDpi)(HMONITOR, int, UINT *, UINT *) = library ?
        (HRESULT (WINAPI *)(HMONITOR, int, UINT *, UINT *))GetProcAddress(library, "GetDpiForMonitor") : NULL;
    UINT x, y;
    if (!getDpi || FAILED(getDpi(display, 0, &x, &y))) {
        HDC dc = GetDC(NULL);
        x = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(NULL, dc);
    }
    if (library)
        FreeLibrary(library);
    int next = min((int)x, max(48, MulDiv(info.rcWork.right - info.rcWork.left, 96, MAIN_WIDTH)));
    if (dpi != next) {
        dpi = next;
        layoutRow(&mainRow);
        if (active)
            layoutRow(&options);
    }
    return work;
}

// Keep drawing with the current style without reopening the row on a move or resize.
void hideScreenshotOptions(void) {
    if (optionsHidden || !active || active == SCROLL_SHOT)
        return;
    optionsHidden = TRUE;
    SendMessageW(options.tips, TTM_POP, 0, 0);
    ShowWindow(options.hwnd, SW_HIDE);
}

// Track which side has room even when the options are hidden during a drag.
static void placeOptions(ToolbarRect work) {
    RECT r;
    GetWindowRect(mainRow.hwnd, &r);
    int w = px(options.width), h = px(TOOLBAR_HEIGHT);
    ToolbarPoint origin = toolbarOptionsOrigin(work, toolbarRect(r), w, h, px(TOOLBAR_GAP), &above);
    if (!active || optionsHidden) {
        ShowWindow(options.hwnd, SW_HIDE);
        return;
    }
    SetWindowPos(options.hwnd, HWND_TOP, (int)origin.x, (int)origin.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// Keep both rows together on the same display, including during a manual drag.
static void placeRows(ToolbarRect work, ToolbarPoint origin) {
    SetWindowPos(mainRow.hwnd, HWND_TOP, (int)origin.x, (int)origin.y, px(mainRow.width), px(TOOLBAR_HEIGHT),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    placeOptions(work);
}

// Select a tool or modify its attributes without moving keyboard focus off the editor.
static void chooseButton(int id) {
    HWND parent = GetParent(mainRow.hwnd);
    if (id >= SCROLL_SHOT && id <= COPY_SHOT) {
        static const int commands[] = {SHOT_SCROLL, SHOT_UNDO, SHOT_CANCEL, SHOT_COPY};
        SendMessageW(parent, WM_COMMAND, commands[id - SCROLL_SHOT], 0);
        return;
    }
    if (!id || (id >= MOSAIC && id <= LETTER)) {
        active = active == id && !optionsHidden ? 0 : id;
        optionsHidden = FALSE;
        if (active)
            layoutRow(&options);
        placeOptions(displayWork(toolDisplay));
        redrawBar(mainRow.hwnd);
    } else if (id >= COLOR_FIRST) {
        color = id - COLOR_FIRST;
    } else if (id >= GRAIN_FIRST) {
        grain = id - GRAIN_FIRST;
    } else if (id >= SIZE_FIRST) {
        int *attribute = active == LETTER ? &fontSize : active == MOSAIC ? &brush : &line;
        *attribute = id - SIZE_FIRST;
    }
    redrawBar(options.hwnd);
    SendMessageW(parent, WM_COMMAND, SHOT_TOOL_CHANGED, 0);
}

// Leave text entry without reopening a collapsed row.
BOOL deselectScreenshotTool(void) {
    if (!active)
        return FALSE;
    chooseButton(0);
    SetCursor(LoadCursorW(NULL, IDC_ARROW));
    return TRUE;
}

// Process hover, grip dragging and clicks in either toolbar row.
static LRESULT CALLBACK rowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Row *row = hwnd == options.hwnd ? &options : &mainRow;
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SIZE:
        redrawBar(hwnd);
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->hwndFrom == row->tips && ((NMHDR *)lp)->code == TTN_SHOW)
            return positionToolbarTip(hwnd, row->tips, row == &mainRow ? options.hwnd : mainRow.hwnd, px(TOOLBAR_GAP));
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_PAINT:
        paintRow(row);
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (GetCapture() == hwnd) {
            ClientToScreen(hwnd, &p);
            ToolbarRect work = displayWork(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST));
            placeRows(work, toolbarFit(work, p.x - px(grip.x), p.y - px(grip.y),
                                       px(mainRow.width), px(TOOLBAR_HEIGHT)));
            return 0;
        }
        int hit = 0;
        for (int i = 0; i < row->count; ++i) {
            Button b = row->buttons[i];
            if (p.x >= px(b.left) && p.x < px(b.left + b.width) && !disabled(b.id))
                hit = b.id;
        }
        if (row->hover != hit) {
            TRACKMOUSEEVENT event = {sizeof(event), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&event);
            row->hover = hit;
            redrawBar(hwnd);
        }
        SetCursor(LoadCursorW(NULL, hit == GRIP ? IDC_SIZEALL : hit ? IDC_HAND : IDC_ARROW));
        if (msg == WM_LBUTTONDOWN && hit) {
            if (row->tips)
                SendMessageW(row->tips, TTM_POP, 0, 0);
            if (hit == GRIP) {
                grip = (POINT){MulDiv(p.x, 96, dpi), MulDiv(p.y, 96, dpi)};
                gripStart = (POINT){0};
                ClientToScreen(hwnd, &gripStart);
                SetCapture(hwnd);
            } else
                chooseButton(hit);
        }
        return 0;
    }
    case WM_CANCELMODE:
        if (GetCapture() == hwnd) {
            ReleaseCapture();
            ToolbarRect work = displayWork(MonitorFromPoint(gripStart, MONITOR_DEFAULTTONEAREST));
            placeRows(work, (ToolbarPoint){gripStart.x, gripStart.y});
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        return 0;
    case WM_MOUSELEAVE:
        row->hover = 0;
        redrawBar(hwnd);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

// Remove the toolbar windows and their tooltips when leaving the editor.
void closeScreenshotTools(void) {
    if (mainRow.tips)
        DestroyWindow(mainRow.tips);
    if (options.tips)
        DestroyWindow(options.tips);
    if (mainRow.hwnd)
        DestroyWindow(mainRow.hwnd);
    if (options.hwnd)
        DestroyWindow(options.hwnd);
    mainRow = options = (Row){0};
}

// Dim undo until at least one annotation is available.
void enableScreenshotUndo(BOOL enabled) {
    if (canUndo != enabled) {
        canUndo = enabled;
        redrawBar(mainRow.hwnd);
    }
}

// Hide both rows while resizing, then re-anchor the same controls without resetting their state.
void positionScreenshotTools(const RECT *area) {
    if (!area) {
        SendMessageW(mainRow.tips, TTM_POP, 0, 0);
        if (options.tips)
            SendMessageW(options.tips, TTM_POP, 0, 0);
        ShowWindow(mainRow.hwnd, SW_HIDE);
        ShowWindow(options.hwnd, SW_HIDE);
        return;
    }
    RECT screen = *area;
    MapWindowPoints(GetParent(mainRow.hwnd), NULL, (POINT *)&screen, 2);
    ToolbarRect work = displayWork(captureMonitor(screen));
    placeRows(work, toolbarOrigin(work, toolbarRect(screen), px(mainRow.width),
                                  px(TOOLBAR_HEIGHT), px(TOOLBAR_GAP), px(TOOLBAR_INSET), &above));
}

// Try below, then above, then inset the toolbar inside a screen-sized selection.
BOOL showScreenshotTools(HWND parent, RECT area) {
    WNDCLASSW wc = {.lpfnWndProc = rowProc, .hInstance = GetModuleHandleW(NULL),
                    .lpszClassName = L"TiCapScreenshotTools"};
    RegisterClassW(&wc);
    DWORD style = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    mainRow.hwnd = CreateWindowExW(style, wc.lpszClassName, NULL, WS_POPUP, 0, 0, 0, 0, parent, NULL, wc.hInstance, NULL);
    options.hwnd = CreateWindowExW(style, wc.lpszClassName, NULL, WS_POPUP, 0, 0, 0, 0, parent, NULL, wc.hInstance, NULL);
    if (!mainRow.hwnd || !options.hwnd) {
        closeScreenshotTools();
        return FALSE;
    }
    dpi = active = color = 0;
    brush = grain = line = fontSize = 1;
    canUndo = scrolling = optionsHidden = FALSE;
    positionScreenshotTools(&area);
    return TRUE;
}

// Keep the main toolbar visible but out of the captured pixels.
int lockScrollingTools(RECT area, RECT *bounds) {
    scrolling = TRUE;
    active = SCROLL_SHOT;
    optionsHidden = TRUE;
    layoutRow(&mainRow);
    SendMessageW(mainRow.tips, TTM_ACTIVATE, FALSE, 0);
    if (options.tips)
        SendMessageW(options.tips, TTM_POP, 0, 0);
    ShowWindow(options.hwnd, SW_HIDE);
    HWND window = mainRow.hwnd;
    GetWindowRect(window, bounds);
    MapWindowPoints(NULL, GetParent(window), (POINT *)bounds, 2);
    RECT overlap;
    if (IntersectRect(&overlap, bounds, &area)) {
        LONG style = GetWindowLongW(window, GWL_EXSTYLE);
        SetWindowLongW(window, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        BOOL ok = excludeFromCapture(window);
        SetWindowLongW(window, GWL_EXSTYLE, style);
        if (!ok)
            return 0;
    }
    redrawBar(window);
    return dpi;
}
