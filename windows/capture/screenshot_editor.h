#pragma once
#include <windows.h>

enum { EDIT_PASS, EDIT_HANDLED, EDIT_DESELECT, EDIT_CANCEL, EDIT_COPY, EDIT_ERROR, EDIT_SCROLL };

// Borrow the frozen desktop until the selection is discarded or copied.
BOOL beginScreenshotEdit(HWND hwnd, HDC desktop, RECT area);
BOOL resizeScreenshotEdit(HWND hwnd, const RECT *selection);
int screenshotEditMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void drawScreenshotEdit(HDC target, RECT dirty);
HBRUSH screenshotTextBrush(HDC dc);

// Transfer the annotated bitmap only on confirmation. NULL keeps the original crop.
HBITMAP endScreenshotEdit(BOOL copy);
