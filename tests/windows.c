#include "check.h"
#include "capture/screenshot_editor.h"
#include "ui/screenshot_tools.h"
#include "ui/toolbar.h"
#include "scroll_page.h"
#include <shellapi.h>

// Keep the pointer on the primary display and reserve an extra strip for Alt+Enter.
static int testScreenMetric(int metric) {
    return GetSystemMetrics(metric) + (metric == SM_CXVIRTUALSCREEN ? 320 : 0);
}

#define GetSystemMetrics testScreenMetric
#define GetCursorPos(point) ((point)->x = (point)->y = 0, TRUE)
#include "capture/selection.c"
#undef GetCursorPos
#undef GetSystemMetrics

static HWND escapeOwner, enterOwner;

// Exercise the session shortcuts without taking keys away from the user's desktop.
static BOOL registerScrollKey(HWND window, int id, UINT mods, UINT key) {
    HWND *ownerWindow = id == SHOT_COPY ? &enterOwner : &escapeOwner;
    CHECK(!*ownerWindow && mods == MOD_NOREPEAT);
    CHECK((id == SHOT_COPY && key == VK_RETURN) || (id == SHOT_CANCEL && key == VK_ESCAPE));
    *ownerWindow = window;
    return TRUE;
}

// Require the same selection window to release each registered shortcut.
static BOOL unregisterScrollKey(HWND window, int id) {
    HWND *ownerWindow = id == SHOT_COPY ? &enterOwner : &escapeOwner;
    CHECK(*ownerWindow == window && (id == SHOT_COPY || id == SHOT_CANCEL));
    *ownerWindow = NULL;
    return TRUE;
}

// The noninteractive desktop is hidden, so inspect each window's own visibility flag.
static BOOL scrollWindowVisible(HWND window) {
    return (GetWindowLongW(window, GWL_STYLE) & WS_VISIBLE) != 0;
}

// A private bitmap needs neither desktop pixels nor compositor synchronization.
static HDC page;
static int offset;
static HWND targetWindow, activeWindow;
#define RegisterHotKey registerScrollKey
#define UnregisterHotKey unregisterScrollKey
#define IsWindowVisible scrollWindowVisible
// The shade must be visible when the compositor first sees the live selection.
#define DwmFlush() CHECK(scrollWindowVisible(scroll.shade))
#define WindowFromPoint(point) targetWindow
#define GetForegroundWindow() activeWindow
#define BitBlt(dc, x, y, w, h, src, sx, sy, op) BitBlt(dc, x, y, w, h, page, 0, offset, SRCCOPY)
#include "capture/scrolling.c"
#undef BitBlt
#undef GetForegroundWindow
#undef WindowFromPoint
#undef DwmFlush
#undef IsWindowVisible
#undef UnregisterHotKey
#undef RegisterHotKey

void testRecordingSize(void);
void testRecordingStop(void);
void testRecordingCleanup(void);
void testRecordingOutput(BOOL interrupt);
void testLeaks(const char *suite);

static RECT recorded;

// Capture the synchronous recording request before the selector releases its area.
static LRESULT CALLBACK testOwner(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == RECORD_START) {
        CHECK(!HIWORD(wp) && IsRectEmpty(&recorded));
        recorded = *(RECT *)lp;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Exercise Enter and Alt+Enter with distinguishable monitor and desktop bounds.
static void testFullscreenKeys(void) {
    WNDCLASSW wc = {.lpfnWndProc = testOwner, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"TestOwner"};
    CHECK(RegisterClassW(&wc));
    HWND toolbar = CreateWindowW(wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    wc.lpfnWndProc = selectProc;
    wc.lpszClassName = L"TestSelector";
    CHECK(toolbar && RegisterClassW(&wc));
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    bounds = (RECT){0, 0, testScreenMetric(SM_CXVIRTUALSCREEN), testScreenMetric(SM_CYVIRTUALSCREEN)};
    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    POINT pointer = {0, 0};
    CHECK(GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST), &monitor));
    for (int i = 0; i < 4; ++i) {
        BOOL all = i & 1;
        recording = i >= 2;
        owner = toolbar;
        desktop = CreateCompatibleDC(NULL);
        HWND window = CreateWindowW(wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
        CHECK(desktop && window);
        SetRectEmpty(&recorded);
        RECT expected = all ? bounds : monitor.rcMonitor;
        if (!all)
            OffsetRect(&expected, -x, -y);
        UINT msg = all ? WM_SYSKEYDOWN : WM_KEYDOWN;
        LPARAM flags = MAKELPARAM(1, all ? KF_ALTDOWN : 0);
        SendMessageW(window, msg, VK_RETURN, flags);
        if (recording) {
            OffsetRect(&expected, x, y);
            CHECK(EqualRect(&recorded, &expected) && !editing);
        } else {
            CHECK(editing && EqualRect(&selection, &expected));
            SendMessageW(window, msg, VK_RETURN, flags | MAKELPARAM(0, KF_REPEAT));
            CHECK(editing && IsWindow(window) && IsRectEmpty(&recorded));
            SendMessageW(window, WM_CLOSE, 0, 0);
        }
        CHECK(!IsWindow(window) && !desktopSelectionActive());
    }
    DestroyWindow(toolbar);
}

// Include a monitor's last pixel in either drag direction, but ignore empty gestures.
static void testSelection(void) {
    POINT a = {-160, -90}, b = {319, 179}, limit = {320, 180};
    RECT expected = {-160, -90, 320, 180};
    RECT forward = dragSelection(a, b, a, limit), reverse = dragSelection(b, a, limit, a);
    CHECK(EqualRect(&forward, &expected) && EqualRect(&reverse, &expected));
    POINT c = {319, -90};
    RECT horizontal = dragSelection(a, c, a, c), vertical = dragSelection(b, c, limit, c);
    CHECK(IsRectEmpty(&horizontal) && IsRectEmpty(&vertical));

    ToolbarRect crop = {-80, -40, 120, 60}, screen = {-160, -90, 320, 180};
    for (int i = 0; i < ARRAYSIZE(selectionEdges); ++i) {
        int edge = selectionEdges[i];
        ToolbarPoint p = selectionHandle(crop, edge);
        CHECK(selectionEdgeAt(crop, p.x, p.y, EDGE_REACH) == edge);
        ToolbarRect r = resizeSelection(crop, edge, p, (ToolbarPoint){p.x + 12, p.y - 7}, screen);
        CHECK(r.left == (edge & EDGE_LEFT ? -68 : -80) && r.right == (edge & EDGE_RIGHT ? 132 : 120));
        CHECK(r.top == (edge & EDGE_TOP ? -47 : -40) && r.bottom == (edge & EDGE_BOTTOM ? 53 : 60));
    }
    CHECK(selectionEdgeAt(crop, 81, -41, EDGE_REACH) == EDGE_TOP);
    CHECK(!selectionEdgeAt(crop, 0, 0, EDGE_REACH));
    ToolbarRect limitCrop = resizeSelection(crop, EDGE_LEFT | EDGE_BOTTOM, (ToolbarPoint){-83, 60},
                                            (ToolbarPoint){-160, -90}, screen);
    CHECK(limitCrop.left == screen.left && limitCrop.bottom == crop.top + 1);
    limitCrop = resizeSelection(crop, EDGE_RIGHT | EDGE_BOTTOM, (ToolbarPoint){124, 62},
                                (ToolbarPoint){319, 179}, screen);
    CHECK(limitCrop.right == screen.right && limitCrop.bottom == screen.bottom);
    testFullscreenKeys();
}

// Check that the hint has transparent corners, a blended arc and an even one-pixel rim.
static void testToolbarFrame(void) {
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP image = CreateCompatibleBitmap(screen, 1200, TOOLBAR_HEIGHT);
    ReleaseDC(NULL, screen);
    CHECK(image && SelectObject(dc, image));
    PatBlt(dc, 0, 0, 1200, TOOLBAR_HEIGHT, BLACKNESS);
    drawSelectionHint(dc, 600, 0, 96);
    int left = hintBounds.left, bottom = hintBounds.bottom - 1;
    COLORREF mint = barColor(BAR_MINT);
    CHECK(GetPixel(dc, left, 0) == RGB(0, 0, 0));
    COLORREF arc = GetPixel(dc, left + TOOLBAR_RADIUS - 4, 0);
    CHECK(GetGValue(arc) > 0 && GetGValue(arc) < GetGValue(mint));
    CHECK(arc == GetPixel(dc, hintBounds.right - TOOLBAR_RADIUS + 3, bottom));
    CHECK(GetPixel(dc, 600, 0) == mint && GetPixel(dc, 600, bottom) == mint);
    CHECK(GetPixel(dc, 600, 1) == barColor(BAR_NAVY));
    DeleteDC(dc);
    DeleteObject(image);
}

// Cover both row orders, a negative monitor origin, scaled spacing and all fallbacks.
static void testTooltip(void) {
    RECT work = {-1600, -300, 0, 800}, row = {-400, 100, -180, 138};
    RECT other = {-500, 56, -180, 94}, tool = {30, 0, 58, 38}, none = {0};
    POINT p = toolbarTipOrigin(work, row, none, tool, 80, 24, 9);
    CHECK(p.x == -396 && p.y == 67);
    p = toolbarTipOrigin(work, row, other, tool, 80, 24, 6);
    CHECK(p.x == -396 && p.y == 26);
    p = toolbarTipOrigin(work, other, row, tool, 80, 24, 6);
    CHECK(p.x == -496 && p.y == 26);
    p = toolbarTipOrigin(work, (RECT){-1600, 0, -1380, 38}, none, tool, 100, 24, 6);
    CHECK(p.x == work.left && p.y == -30);
    p = toolbarTipOrigin(work, (RECT){-1560, -300, -1340, -262}, none, tool, 80, 24, 6);
    CHECK(p.x == -1334 && p.y == -293);
    p = toolbarTipOrigin(work, (RECT){-240, -300, -20, -262}, none, tool, 80, 24, 6);
    CHECK(p.x == -326 && p.y == -293);
    p = toolbarTipOrigin((RECT){0, 0, 300, 600}, (RECT){40, 0, 260, 38}, (RECT){20, 44, 260, 82}, tool, 80, 24, 6);
    CHECK(p.x == 44 && p.y == 88);
}

static ShotTool selected;
static BOOL canUndo, optionsHidden;

// A failed file transfer must not silently fall back to a tray notification.
void showTrayNotice(const WCHAR *title, const WCHAR *message) {
    (void)title;
    (void)message;
    CHECK(FALSE);
}

// Supply the editor with a tool without creating visible toolbar windows.
BOOL showScreenshotTools(HWND parent, RECT area) {
    (void)parent;
    (void)area;
    return TRUE;
}

// The test toolbar has no windows to move during a resize.
void positionScreenshotTools(const RECT *area) { (void)area; }

// Track automatic collapse separately from the selected drawing tool.
void hideScreenshotOptions(void) { optionsHidden = TRUE; }

// The test toolbar has no windows to release.
void closeScreenshotTools(void) {}

// Reserve a fixed toolbar outside the synthetic viewport.
int lockScrollingTools(RECT area, RECT *rows) {
    SetRect(rows, 0, area.bottom + 8, 96, area.bottom + 46);
    return 96;
}

// Track the undo state reported by the real editor.
void enableScreenshotUndo(BOOL enabled) { canUndo = enabled; }

// Return the active gesture's style just like the toolbar.
ShotTool screenshotTool(void) { return selected; }

// Track the palette restored by clicking an existing annotation.
void selectScreenshotText(ShotTool tool) { selected = tool; }

// Reset the active tool when Escape ends text input.
BOOL deselectScreenshotTool(void) {
    if (!selected.kind)
        return FALSE;
    selected.kind = SHOT_NONE;
    return TRUE;
}

// Each click must open exactly one native field with the expected text.
static HWND clickText(HWND window, LPARAM point, const WCHAR *expected) {
    SendMessageW(window, WM_LBUTTONDOWN, 0, point);
    SendMessageW(window, WM_LBUTTONUP, 0, point);
    HWND field = FindWindowExW(window, NULL, L"EDIT", NULL);
    CHECK(field && !FindWindowExW(window, field, L"EDIT", NULL));
    WCHAR text[32];
    GetWindowTextW(field, text, ARRAYSIZE(text));
    CHECK(!wcscmp(text, expected));
    return field;
}

// Exercise native input over a striped crop without showing a window or touching the clipboard.
static void testText(void) {
    WNDCLASSW wc = {.lpfnWndProc = selectProc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"TiCapTextTest"};
    RegisterClassW(&wc);
    HWND window = CreateWindowW(wc.lpszClassName, NULL, WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 320, 180, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    HDC source = CreateCompatibleDC(NULL), preview = CreateCompatibleDC(NULL);
    HBITMAP original = CreateBitmap(320, 180, 1, 32, NULL), output = CreateBitmap(320, 180, 1, 32, NULL);
    CHECK(window && source && preview && SelectObject(source, original) && SelectObject(preview, output));
    CHECK(PatBlt(source, 0, 0, 320, 180, WHITENESS) && PatBlt(source, 30, 0, 1, 180, BLACKNESS));
    selection = (RECT){4, 4, 300, 160};
    editing = beginScreenshotEdit(window, source, selection);
    CHECK(editing);
    selected = (ShotTool){.kind = SHOT_TEXT, .size = 24, .color = RGB(255, 0, 0)};
    LPARAM a = MAKELPARAM(20, 20), b = MAKELPARAM(28, 104), hit = MAKELPARAM(28, 30), outside = MAKELPARAM(312, 172);
    HWND field = clickText(window, a, L"");
    RECT box;
    CHECK(GetClientRect(field, &box) && box.right >= 5 * selected.size);
    // Exercise both the key event and its translated character, including Ctrl+Enter's LF.
    BYTE saved[256], modifiers[] = {0, VK_MENU, VK_CONTROL, VK_SHIFT};
    CHECK(GetKeyboardState(saved));
    for (int i = 0; i < ARRAYSIZE(modifiers); ++i) {
        BYTE keys[256] = {0};
        if (modifiers[i])
            keys[modifiers[i]] = 0x80;
        CHECK(SetKeyboardState(keys));
        BOOL alt = modifiers[i] == VK_MENU;
        LPARAM flags = MAKELPARAM(1, alt ? KF_ALTDOWN : 0);
        SendMessageW(field, alt ? WM_SYSKEYDOWN : WM_KEYDOWN, VK_RETURN, flags);
        SendMessageW(field, alt ? WM_SYSCHAR : WM_CHAR, modifiers[i] == VK_CONTROL ? L'\n' : L'\r', flags);
        CHECK(IsWindow(field) && GetWindowTextLengthW(field) == 2 * (i + 1));
    }
    CHECK(SetKeyboardState(saved));
    WCHAR lines[16];
    CHECK(GetWindowTextW(field, lines, ARRAYSIZE(lines)) && !wcscmp(lines, L"\r\n\r\n\r\n\r\n"));
    SendMessageW(field, EM_SETSEL, 0, -1);
    SendMessageW(field, EM_REPLACESEL, TRUE, (LPARAM)L"");
    SendMessageW(field, WM_PRINTCLIENT, (WPARAM)preview, PRF_CLIENT);
    CHECK(GetPixel(preview, 10, 14) == 0 && GetPixel(preview, 11, 14) == RGB(255, 255, 255));
    SendMessageW(field, EM_REPLACESEL, TRUE, (LPARAM)L"TiCap\r\n你好");
    field = clickText(window, b, L"");
    selected.size = 16;
    selected.color = RGB(0, 0, 255);
    SendMessageW(window, WM_COMMAND, SHOT_TOOL_CHANGED, 0);
    SendMessageW(field, EM_REPLACESEL, TRUE, (LPARAM)L"Second");
    field = clickText(window, hit, L"TiCap\r\n你好");
    CHECK(selected.size == 24 && selected.color == RGB(255, 0, 0));
    SendMessageW(field, WM_PRINTCLIENT, (WPARAM)preview, PRF_CLIENT);
    CHECK(GetPixel(preview, 10, 3) == 0 && GetPixel(preview, 11, 3) == RGB(255, 255, 255));
    SendMessageW(field, EM_SETSEL, 0, -1);
    SendMessageW(field, EM_REPLACESEL, TRUE, (LPARAM)L"Revised");
    SendMessageW(field, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(field, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(IsWindow(field) && selected.kind == SHOT_TEXT);
    SendMessageW(field, WM_IME_ENDCOMPOSITION, 0, 0);
    SendMessageW(field, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(!IsWindow(field) && editing && selected.kind == SHOT_NONE);
    SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, MAKELPARAM(1, KF_REPEAT));
    CHECK(editing && screenshotEditMessage(window, WM_KEYDOWN, VK_ESCAPE, 0) == EDIT_DESELECT);
    selected.kind = SHOT_TEXT;
    SendMessageW(window, WM_MOUSEMOVE, 0, hit);
    clickText(window, hit, L"Revised");
    HWND button = FindWindowExW(window, NULL, L"BUTTON", NULL);
    CHECK(button);
    SendMessageW(button, BM_CLICK, 0, 0);
    CHECK(!FindWindowExW(window, NULL, L"EDIT", NULL));
    clickText(window, hit, L"");
    SendMessageW(window, WM_LBUTTONDOWN, 0, outside);
    SendMessageW(window, WM_COMMAND, SHOT_UNDO, 0);
    clickText(window, hit, L"Revised");
    SendMessageW(window, WM_LBUTTONDOWN, 0, outside);
    SendMessageW(window, WM_COMMAND, SHOT_UNDO, 0);
    // Drag a live field, then move the committed mark from its top edge and undo both moves.
    field = clickText(window, hit, L"TiCap\r\n你好");
    SendMessageW(field, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 12));
    SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(161, 44));
    SendMessageW(field, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(161, 44));
    CHECK(GetWindowRect(field, &box) && GetCapture() != window);
    MapWindowPoints(NULL, window, (POINT *)&box, 2);
    CHECK(box.left == 20 && box.top == 20);
    SendMessageW(field, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 12));
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(161, 44));
    CHECK(GetWindowRect(field, &box));
    MapWindowPoints(NULL, window, (POINT *)&box, 2);
    CHECK(box.left == 160 && box.top == 32);
    SendMessageW(window, WM_LBUTTONDOWN, 0, outside);
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(170, 33));
    SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(-10, -10));
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(-10, -10));
    CHECK(!FindWindowExW(window, NULL, L"EDIT", NULL));
    field = clickText(window, MAKELPARAM(16, 16), L"TiCap\r\n你好");
    CHECK(GetWindowRect(field, &box));
    MapWindowPoints(NULL, window, (POINT *)&box, 2);
    CHECK(box.left == selection.left && box.top == selection.top);
    SendMessageW(window, WM_LBUTTONDOWN, 0, outside);
    SendMessageW(window, WM_COMMAND, SHOT_UNDO, 0);
    clickText(window, MAKELPARAM(170, 42), L"TiCap\r\n你好");
    SendMessageW(window, WM_LBUTTONDOWN, 0, outside);
    SendMessageW(window, WM_COMMAND, SHOT_UNDO, 0);
    clickText(window, hit, L"TiCap\r\n你好");
    clickText(window, MAKELPARAM(34, 110), L"Second");
    RECT close;
    CHECK(GetWindowRect(FindWindowExW(window, NULL, L"BUTTON", NULL), &close));
    MapWindowPoints(NULL, window, (POINT *)&close, 2);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_COPY, 0) == EDIT_COPY);
    editing = FALSE;
    HBITMAP result = endScreenshotEdit(TRUE);
    CHECK(result && SelectObject(source, result));
    CHECK(GetPixel(source, (close.left + close.right) / 2 - 4, (close.top + close.bottom) / 2 - 4) == RGB(255, 255, 255));
    CHECK(GetPixel(source, 26, 101) == 0 && GetPixel(source, 27, 101) == RGB(255, 255, 255));
    BOOL ink = FALSE;
    for (int y = 3; y < 30 && !ink; ++y)
        for (int x = 3; x < 32; ++x) {
            COLORREF pixel = GetPixel(preview, x, y);
            if (GetRValue(pixel) > GetGValue(pixel) && GetPixel(source, x + 16, y + 16) == pixel)
                ink = TRUE;
        }
    CHECK(ink);
    DeleteDC(source);
    DeleteDC(preview);
    DeleteObject(original);
    DeleteObject(output);
    DeleteObject(result);
    DestroyWindow(window);
}

// Render a synthetic image through the editor's normal input, preview and undo paths.
void testEditor(int command) {
    HWND window = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    HDC source = CreateCompatibleDC(NULL), preview = CreateCompatibleDC(NULL);
    HBITMAP output = CreateBitmap(64, 64, 1, 32, NULL);
    CHECK(window && source && preview && output && SelectObject(preview, output));
    CHECK(PatBlt(preview, 0, 0, 64, 64, WHITENESS) && PatBlt(preview, 30, 0, 1, 64, BLACKNESS));
    HBITMAP original = snapshot(preview, (RECT){0, 0, 64, 64}, SRCCOPY);
    CHECK(original && SelectObject(source, original));
    RECT area = {4, 4, 60, 60};
    CHECK(beginScreenshotEdit(window, source, area));
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_SCROLL, 0) == EDIT_SCROLL);
    selected = (ShotTool){.kind = SHOT_RECT, .size = 1, .color = RGB(255, 0, 0)};
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(56, 56)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(8, 8)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(canUndo && GetPixel(preview, 8, 32) == selected.color && GetPixel(preview, 8, 12) == selected.color);
    CHECK(GetPixel(preview, 29, 32) == RGB(255, 255, 255) && GetPixel(preview, 30, 32) == 0);
    selected.kind = SHOT_ELLIPSE;
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(16, 16)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(48, 48)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(GetPixel(preview, 16, 32) == selected.color && GetPixel(preview, 16, 20) == RGB(255, 255, 255));
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
    selected = (ShotTool){.kind = SHOT_MOSAIC, .size = 12, .grain = 8};
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(25, 32)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(25, 32)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(GetPixel(preview, 30, 32) != 0 && GetPixel(preview, 30, 37) == 0);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_SCROLL, 0) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(16, 32)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(48, 32)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(GetPixel(preview, 29, 32) == GetPixel(preview, 30, 32));
    CHECK(GetPixel(preview, 30, 12) == 0 && GetPixel(source, 29, 32) != GetPixel(source, 30, 32));
    // Hide both marks, expand past their original crop, draw again and replay undo.
    bounds = (RECT){0, 0, 64, 64};
    selection = area;
    COLORREF masked = GetPixel(preview, 30, 32);
    CHECK(resizeMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(4, 4)) == EDIT_HANDLED);
    CHECK(resizeMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(40, 20)) == EDIT_HANDLED);
    CHECK(selection.left == 40 && selection.top == 20 && selection.right == 60 && selection.bottom == 60);
    CHECK(resizeMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(40, 20)) == EDIT_HANDLED);
    CHECK(resizeMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(0, 0)) == EDIT_HANDLED);
    CHECK(selection.left == 0 && selection.top == 0);
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(15, 16)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(28, 16)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
    CHECK(PatBlt(preview, 0, 0, 64, 64, BLACKNESS));
    drawScreenshotEdit(preview, selection);
    CHECK(GetPixel(preview, 1, 1) == RGB(255, 255, 255) && GetPixel(preview, 8, 32) == RGB(255, 0, 0));
    CHECK(GetPixel(preview, 30, 32) == masked && GetPixel(preview, 29, 32) == masked);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(canUndo && GetPixel(preview, 8, 32) == RGB(255, 0, 0));
    CHECK(GetPixel(preview, 29, 32) == RGB(255, 255, 255) && GetPixel(preview, 30, 32) == 0);
    CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(!canUndo && GetPixel(preview, 8, 32) == RGB(255, 255, 255));
    selected = (ShotTool){.kind = SHOT_ARROW, .size = 4, .color = RGB(35, 168, 255)};
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(56, 32)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(8, 39)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_KEYDOWN, VK_SHIFT, 0) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(!canUndo && GetPixel(preview, 12, 32) == selected.color);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(8, 39)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(canUndo && GetPixel(preview, 18, 35) == selected.color && GetPixel(preview, 44, 35) == RGB(255, 255, 255));
    if (command == SHOT_UNDO) {
        // Escape cancels a live mosaic first, then returns directly to region selection.
        COLORREF arrow = selected.color;
        selected = (ShotTool){.kind = SHOT_MOSAIC, .size = 12, .grain = 8};
        optionsHidden = FALSE;
        CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(25, 16)) == EDIT_HANDLED);
        CHECK(optionsHidden && selected.kind == SHOT_MOSAIC);
        drawScreenshotEdit(preview, selection);
        CHECK(GetPixel(preview, 30, 16) != 0);
        CHECK(screenshotEditMessage(window, WM_KEYDOWN, VK_ESCAPE, 0) == EDIT_HANDLED);
        CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(25, 16)) == EDIT_HANDLED);
        drawScreenshotEdit(preview, selection);
        CHECK(selected.kind == SHOT_MOSAIC && GetPixel(preview, 30, 16) == 0);
        CHECK(canUndo && GetPixel(preview, 18, 35) == arrow);
        CHECK(screenshotEditMessage(window, WM_KEYDOWN, VK_ESCAPE, 0) == EDIT_DESELECT);
        CHECK(screenshotEditMessage(window, WM_COMMAND, SHOT_UNDO, 0) == EDIT_HANDLED);
        drawScreenshotEdit(preview, area);
        CHECK(!canUndo && GetPixel(preview, 18, 35) == RGB(255, 255, 255));
        CHECK(!endScreenshotEdit(TRUE));
    } else {
        BOOL copy = command == SHOT_COPY;
        CHECK(resizeMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(0, 0)) == EDIT_HANDLED);
        CHECK(resizeMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(12, 10)) == EDIT_HANDLED);
        CHECK(screenshotEditMessage(window, WM_COMMAND, command, 0) == (copy ? EDIT_COPY : EDIT_CANCEL));
        HBITMAP result = endScreenshotEdit(copy);
        if (copy) {
            BITMAP bitmap;
            CHECK(GetObjectW(result, sizeof(bitmap), &bitmap) && bitmap.bmWidth == 48 && bitmap.bmHeight == 50);
            CHECK(SelectObject(preview, result) && GetPixel(preview, 6, 25) == selected.color);
            CHECK(SelectObject(preview, output) && DeleteObject(result));
        } else
            CHECK(!result);
    }
    DeleteDC(preview);
    DeleteDC(source);
    DeleteObject(output);
    DeleteObject(original);
    DestroyWindow(window);
}

// A process-local DIB section cannot be pasted into another app as CF_BITMAP.
static void testScrollingCopy(void) {
    uint32_t pixels[32 * 64] = {0xff0000};
    pixels[32 * 63] = 0x0000ff;
    scroll.image.width = 32;
    scroll.image.height = 64;
    CHECK(scrollAppend(&scroll.image, pixels) == SCROLL_ADDED);
    HBITMAP result = endScrolling(NULL, TRUE);
    DIBSECTION bitmap;
    CHECK(result && GetObjectW(result, sizeof(bitmap), &bitmap) == sizeof(BITMAP));
    HDC dc = CreateCompatibleDC(NULL);
    CHECK(dc && SelectObject(dc, result));
    CHECK(GetPixel(dc, 0, 0) == RGB(255, 0, 0) && GetPixel(dc, 0, 63) == RGB(0, 0, 255));
    DeleteDC(dc);
    DeleteObject(result);
}

// Exercise the real capture timer, focus change, stitching, completion and teardown.
void testScrolling(BOOL copy) {
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                                  NULL, WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    targetWindow = CreateWindowW(L"STATIC", NULL, WS_POPUP, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    uint32_t *pixels;
    HBITMAP source = surface(PAGE_WIDTH, VIEW_HEIGHT + SCROLL_STEP, &pixels);
    page = CreateCompatibleDC(NULL);
    CHECK(window && targetWindow && source && page && SelectObject(page, source));
    fillScrollPage(pixels);
    offset = 0;
    RECT area = {8, 8, 8 + PAGE_WIDTH, 8 + VIEW_HEIGHT};
    activeWindow = window;
    CHECK(!beginScrolling(window, area) && scroll.image.rows == VIEW_HEIGHT);
    CHECK(escapeOwner == window && enterOwner == window);
    HWND shade = scroll.shade;
    CHECK(SendMessageW(shade, WM_MOUSEACTIVATE, (WPARAM)shade,
                       MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATEANDEAT);
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    CHECK(GetWindowRgn(shade, region) != ERROR && PtInRegion(region, 2, 2));
    CHECK(!PtInRegion(region, area.left, area.top) && !PtInRegion(region, area.right - 1, area.bottom - 1));
    CHECK(PtInRegion(region, area.right, area.bottom));
    DeleteObject(region);
    CHECK(wheelTarget(scroll.center, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA)) == targetWindow);
    CHECK(scroll.image.wheelDirection == SCROLL_DOWN);
    offset = SCROLL_STEP;
    activeWindow = NULL;
    CHECK(scrollingMessage(window, WM_TIMER, 1, 0) == EDIT_HANDLED);
    CHECK(scrollWindowVisible(shade) && !enterOwner && escapeOwner == window);
    CHECK(!scroll.warning && scroll.image.rows == VIEW_HEIGHT);
    activeWindow = targetWindow;
    scrollForegroundChanged(scroll.focusHook, EVENT_SYSTEM_FOREGROUND, activeWindow, 0, 0, 0, 0);
    CHECK(scrollWindowVisible(shade) && enterOwner == window);
    activeWindow = GetDesktopWindow();
    scrollForegroundChanged(scroll.focusHook, EVENT_SYSTEM_FOREGROUND, activeWindow, 0, 0, 0, 0);
    CHECK(!scrollWindowVisible(shade) && !enterOwner && escapeOwner == window);
    CHECK(scrollingMessage(window, WM_HOTKEY, SHOT_COPY, MAKELPARAM(0, VK_RETURN)) == EDIT_HANDLED);
    CHECK(scrollingMessage(window, WM_TIMER, 1, 0) == EDIT_HANDLED);
    CHECK(scroll.warning && scroll.status == UI(RETURN_TO_WINDOW) && scroll.image.rows == VIEW_HEIGHT);
    activeWindow = NULL;
    scrollForegroundChanged(scroll.focusHook, EVENT_SYSTEM_FOREGROUND, activeWindow, 0, 0, 0, 0);
    CHECK(!scrollWindowVisible(shade) && !enterOwner);
    activeWindow = targetWindow;
    scrollForegroundChanged(scroll.focusHook, EVENT_SYSTEM_FOREGROUND, activeWindow, 0, 0, 0, 0);
    CHECK(scrollWindowVisible(shade) && enterOwner == window);
    memset(pixels, 0, PAGE_WIDTH * (VIEW_HEIGHT + SCROLL_STEP) * sizeof(*pixels));
    sampleManual(window);
    sampleManual(window);
    CHECK(scroll.warning && scroll.status == UI(SCROLL_RECOVER_UP) && scroll.image.rows == VIEW_HEIGHT);
    fillScrollPage(pixels);
    CHECK(scrollingMessage(window, WM_TIMER, 1, 0) == EDIT_HANDLED);
    CHECK(!scroll.warning && scroll.status == UI(SCROLL_DOWN));
    CHECK(scroll.image.direction == SCROLL_DOWN && scroll.image.rows == VIEW_HEIGHT + SCROLL_STEP);
    offset = 0;
    sampleManual(window);
    CHECK(scroll.warning && scroll.status == UI(SCROLL_RECOVER_DOWN) && scroll.image.rows == VIEW_HEIGHT + SCROLL_STEP);
    offset = SCROLL_STEP;
    sampleManual(window);
    CHECK(!scroll.warning && scroll.status == UI(SCROLL_DOWN));
    CHECK(scrollingMessage(window, WM_KEYDOWN, VK_RETURN, MAKELPARAM(1, KF_REPEAT)) == EDIT_HANDLED);
    CHECK(!scroll.wheelHook && scrollingMessage(window, WM_KEYDOWN, VK_ESCAPE, 0) == EDIT_CANCEL);
    CHECK(scrollingMessage(window, WM_KEYDOWN, VK_RETURN, 0) == EDIT_COPY);
    int action = copy ? scrollingMessage(enterOwner, WM_HOTKEY, SHOT_COPY, MAKELPARAM(0, VK_RETURN))
                      : scrollingMessage(escapeOwner, WM_HOTKEY, SHOT_CANCEL, MAKELPARAM(0, VK_ESCAPE));
    CHECK(action == (copy ? EDIT_COPY : EDIT_CANCEL));
    HBITMAP result = endScrolling(window, action == EDIT_COPY);
    CHECK(!enterOwner && !escapeOwner && !IsWindow(shade));
    CHECK(!scroll.image.last && !scroll.dc && !scroll.bitmap && !KillTimer(window, 1));
    if (copy) {
        BITMAP info;
        CHECK(result && GetObjectW(result, sizeof(info), &info));
        CHECK(info.bmWidth == PAGE_WIDTH && info.bmHeight == VIEW_HEIGHT + SCROLL_STEP);
        CHECK(SelectObject(page, result));
        for (int y = 0; y < info.bmHeight; ++y)
            CHECK(GetPixel(page, 7, y) == pixels[y * PAGE_WIDTH + 7]);
    } else
        CHECK(!result);
    DeleteDC(page);
    if (result) DeleteObject(result);
    DeleteObject(source);
    DestroyWindow(targetWindow);
    DestroyWindow(window);
}

// Try to publish while another thread holds the test clipboard open.
static DWORD WINAPI tryBusyClipboard(void *context) {
    HBITMAP image = CreateBitmap(8, 8, 1, 32, NULL);
    CHECK(image && !publishClipboard((HWND)context, CF_BITMAP, image));
    CHECK(DeleteObject(image));
    return 0;
}

// Keep visible capture windows and clipboard changes off the user's desktop.
static void isolateDesktop(void) {
    WCHAR name[64];
    swprintf_s(name, ARRAYSIZE(name), L"TiCapTest-%lu", GetCurrentProcessId());
    HWINSTA station = CreateWindowStationW(name, CWF_CREATE_ONLY, WINSTA_ALL_ACCESS, NULL);
    CHECK(station && SetProcessWindowStation(station));
    HDESK desk = CreateDesktopW(L"Default", NULL, NULL, 0, GENERIC_ALL, NULL);
    CHECK(desk && SetThreadDesktop(desk));
}

// Use a noninteractive window station so the desktop clipboard is never opened.
static void testClipboard(void) {
    isolateDesktop();
    HWND window = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    CHECK(window);
    owner = window;
    bounds = (RECT){0, 0, 64, 64};
    selection = (RECT){4, 8, 60, 40};
    desktop = CreateCompatibleDC(NULL);
    frame = CreateBitmap(64, 64, 1, 32, NULL);
    CHECK(desktop && frame && SelectObject(desktop, frame));
    CHECK(SetPixelV(desktop, 5, 10, RGB(255, 0, 0)));
    finish(CAPTURE_REGION, FALSE, NULL);
    CHECK(OpenClipboard(NULL));
    HBITMAP pasted = GetClipboardData(CF_BITMAP);
    BITMAP info;
    CHECK(pasted && GetObjectW(pasted, sizeof(info), &info) && info.bmWidth == 56 && info.bmHeight == 32);
    HDC dc = CreateCompatibleDC(NULL);
    CHECK(dc && SelectObject(dc, pasted) && GetPixel(dc, 1, 2) == RGB(255, 0, 0));
    DeleteDC(dc);
    CHECK(CloseClipboard());
    const WCHAR *path = L"C:\\TiCap Test\\录屏.mp4";
    showRecordingResult(window, selection, path, S_OK, FALSE, TRUE);
    CHECK(OpenClipboard(NULL));
    HDROP files = GetClipboardData(CF_HDROP);
    WCHAR actual[MAX_PATH];
    CHECK(files && DragQueryFileW(files, 0xffffffff, NULL, 0) == 1);
    CHECK(DragQueryFileW(files, 0, actual, MAX_PATH) && !wcscmp(actual, path));
    DWORD sequence = GetClipboardSequenceNumber();
    HANDLE thread = CreateThread(NULL, 0, tryBusyClipboard, window, 0, NULL);
    CHECK(thread && WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0);
    CloseHandle(thread);
    CHECK(CloseClipboard());
    owner = window;
    finish(CAPTURE_CANCEL, FALSE, NULL);
    showRecordingResult(window, selection, path, S_FALSE, FALSE, TRUE);
    showRecordingResult(window, selection, path, S_OK, FALSE, FALSE);
    CHECK(GetClipboardSequenceNumber() == sequence);
    dismissCaptureNotice();
    DestroyWindow(window);
}

// Run each suite in its own CTest process.
int main(int argc, char **argv) {
    CHECK(argc == 2);
    if (!strcmp(argv[1], "editor") || !strcmp(argv[1], "scrolling_leak"))
        isolateDesktop();
    if (!strcmp(argv[1], "selection")) testSelection();
    else if (!strcmp(argv[1], "recording_size")) testRecordingSize();
    else if (!strcmp(argv[1], "editor")) {
        testEditor(SHOT_UNDO);
        testText();
        testScrollingCopy();
        testScrolling(TRUE);
    }
    else if (!strcmp(argv[1], "recording_stop")) testRecordingStop();
    else if (!strcmp(argv[1], "tooltip")) {
        testTooltip();
        testToolbarFrame();
    }
    else if (!strcmp(argv[1], "recording_cleanup")) testRecordingCleanup();
    else if (!strcmp(argv[1], "clipboard")) testClipboard();
    else if (!strcmp(argv[1], "recording_output")) testRecordingOutput(FALSE);
    else if (!strcmp(argv[1], "recording_interrupt")) testRecordingOutput(TRUE);
    else if (!strcmp(argv[1], "screenshot_leak") || !strcmp(argv[1], "scrolling_leak") ||
             !strcmp(argv[1], "recording_leak")) testLeaks(argv[1]);
    else return EXIT_FAILURE;
    return 0;
}
