#pragma once
#include <windows.h>
#include "../../common/toolbar.h"

enum { TOOLBAR_CORNER = 24 };
static const COLORREF toolbarFill = RGB(53, 68, 89);
static const COLORREF toolbarMint = RGB(119, 248, 211);

// Paint the same two-tone rim and fill inside a rounded toolbar or hint.
static inline void drawToolbarFrame(HDC dc, int width) {
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(dc, RGB(31, 43, 60));
    Rectangle(dc, 0, 0, width, TOOLBAR_HEIGHT);
    SetDCBrushColor(dc, RGB(144, 163, 186));
    RoundRect(dc, 1, 1, width - 1, TOOLBAR_HEIGHT - 1, TOOLBAR_CORNER - 2, TOOLBAR_CORNER - 2);
    SetDCBrushColor(dc, toolbarFill);
    RoundRect(dc, 2, 2, width - 2, TOOLBAR_HEIGHT - 2, TOOLBAR_CORNER - 4, TOOLBAR_CORNER - 4);
}
