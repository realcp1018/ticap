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
        CHECK(screenshotEditMessage(window, WM_COMMAND, command, 0) == (copy ? EDIT_COPY : EDIT_CANCEL));
        HBITMAP result = endScreenshotEdit(copy);
        CHECK(copy ? result && DeleteObject(result) : !result);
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
