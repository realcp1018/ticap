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

// Share the cancel icon between the selection hint and the screenshot tools.
static inline void drawToolbarClose(HDC dc, int x, BOOL hover) {
    int y = TOOLBAR_HEIGHT / 2;
    if (hover) {
        SetDCBrushColor(dc, RGB(73, 91, 115));
        RoundRect(dc, x - 15, y - 14, x + 15, y + 14, 12, 12);
    }
    HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 148, 148));
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x - 6, y - 6, NULL);
    LineTo(dc, x + 6, y + 6);
    MoveToEx(dc, x + 6, y - 6, NULL);
    LineTo(dc, x - 6, y + 6);
    SelectObject(dc, old);
    DeleteObject(pen);
}
