#include "check.h"
#include "capture/screenshot_editor.h"
#include "ui/screenshot_tools.h"
#include "ui/toolbar.h"

// Exercise the selector's private snapshot function with an in-memory bitmap.
#include "capture/selection.c"

void testRecordingSize(void);
void testRecordingStop(void);
void testRecordingCleanup(void);
void testLeaks(BOOL recording);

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
static BOOL canUndo;

// Keep synthetic screenshots off the system clipboard.
BOOL publishClipboard(HWND window, UINT format, HANDLE data) {
    (void)window;
    (void)format;
    (void)data;
    return FALSE;
}

// Suppress desktop notifications in the test process.
void showCaptureSuccess(RECT area, const WCHAR *message, UINT duration) {
    (void)area;
    (void)message;
    (void)duration;
}

// The test creates no notification window.
void dismissCaptureNotice(void) {}

// Supply the editor with a tool without creating visible toolbar windows.
BOOL showScreenshotTools(HWND parent, RECT area) {
    (void)parent;
    (void)area;
    return TRUE;
}

// The test toolbar has no windows to move during a resize.
void positionScreenshotTools(const RECT *area) { (void)area; }

// The test toolbar has no windows to release.
void closeScreenshotTools(void) {}

// Track the undo state reported by the real editor.
void enableScreenshotUndo(BOOL enabled) { canUndo = enabled; }

// Return the active gesture's style just like the toolbar.
ShotTool screenshotTool(void) { return selected; }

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
    selected = (ShotTool){.kind = SHOT_RECT, .size = 1, .color = RGB(255, 0, 0)};
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(56, 56)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(8, 8)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(canUndo && GetPixel(preview, 8, 32) == selected.color);
    CHECK(GetPixel(preview, 29, 32) == RGB(255, 255, 255) && GetPixel(preview, 30, 32) == 0);
    selected = (ShotTool){.kind = SHOT_MOSAIC, .size = 12, .grain = 8};
    CHECK(screenshotEditMessage(window, WM_LBUTTONDOWN, 0, MAKELPARAM(25, 32)) == EDIT_HANDLED);
    CHECK(screenshotEditMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(25, 32)) == EDIT_HANDLED);
    drawScreenshotEdit(preview, area);
    CHECK(GetPixel(preview, 30, 32) != 0 && GetPixel(preview, 30, 37) == 0);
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

// Run each suite in its own CTest process.
int main(int argc, char **argv) {
    CHECK(argc == 2);
    if (!strcmp(argv[1], "selection")) testSelection();
    else if (!strcmp(argv[1], "recording_size")) testRecordingSize();
    else if (!strcmp(argv[1], "editor")) testEditor(SHOT_UNDO);
    else if (!strcmp(argv[1], "recording_stop")) testRecordingStop();
    else if (!strcmp(argv[1], "tooltip")) testTooltip();
    else if (!strcmp(argv[1], "recording_cleanup")) testRecordingCleanup();
    else if (!strcmp(argv[1], "screenshot_leak")) testLeaks(FALSE);
    else if (!strcmp(argv[1], "recording_leak")) testLeaks(TRUE);
    else return EXIT_FAILURE;
    return 0;
}
