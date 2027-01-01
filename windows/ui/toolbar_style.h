#pragma once
#include <windows.h>
#include "../../common/toolbar.h"

// Convert the shared palette to GDI's byte order.
static inline COLORREF barColor(unsigned rgb) {
    return RGB(rgb >> 16, rgb >> 8, rgb);
}

// Paint the content on a solid base before compositing the rounded edge.
static inline void fillToolbar(HDC dc, int width) {
    RECT frame = {0, 0, width, TOOLBAR_HEIGHT};
    HBRUSH brush = GetStockObject(DC_BRUSH);
    SelectObject(dc, brush);
    SelectObject(dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(dc, barColor(BAR_NAVY));
    FillRect(dc, &frame, brush);
}

void compositeBar(HDC content, HWND window, HDC target, RECT bounds, double radius, double rim, BYTE opacity);
BOOL excludeFromCapture(HWND hwnd);

// Layered windows need a paint request even when Windows has no dirty region.
static inline void redrawBar(HWND window) {
    RedrawWindow(window, NULL, NULL, RDW_INTERNALPAINT);
}

// Match the frame to the window's current pixel size, including fractional scaling.
static inline void presentToolbar(HWND window, HDC content, int radius) {
    RECT bounds;
    GetClientRect(window, &bounds);
    double scale = bounds.bottom / (double)TOOLBAR_HEIGHT;
    compositeBar(content, window, NULL, bounds, radius * scale, scale, 255);
}

// Share the cancel icon between the selection hint and the screenshot tools.
static inline void drawToolbarClose(HDC dc, int x, BOOL hover) {
    int y = TOOLBAR_HEIGHT / 2;
    if (hover) {
        SetDCBrushColor(dc, barColor(BAR_HOVER));
        RoundRect(dc, x - 14, y - 14, x + 14, y + 14, 18, 18);
    }
    HPEN pen = CreatePen(PS_SOLID, 2, barColor(hover ? BAR_RED : BAR_MUTED));
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x - 6, y - 6, NULL);
    LineTo(dc, x + 6, y + 6);
    MoveToEx(dc, x + 6, y - 6, NULL);
    LineTo(dc, x - 6, y + 6);
    SelectObject(dc, old);
    DeleteObject(pen);
}
