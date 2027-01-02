#pragma once
#include <math.h>

enum { TOOLBAR_HEIGHT = 38, TOOLBAR_GAP = 6, TOOLBAR_INSET = 16 };
enum { PREVIEW_WIDTH = 152, PREVIEW_PAD = 6, PREVIEW_GAP = 5, PREVIEW_INFO_HEIGHT = 42 };
enum { HINT_PADDING = 16, HINT_CLOSE_WIDTH = 42 };
enum { TOOLBAR_RADIUS = 16, FLOAT_WIDTH = 100, TIMER_WIDTH = 218 };
enum { BORDER_BLINK_MS = 500, BORDER_DIM_PERCENT = 30 };
// Shared sRGB colors in 0xRRGGBB order.
enum {
    BAR_NAVY = 0x162036, BAR_TEXT = 0xF5F6F8,
    BAR_MINT = 0x62F8A9, BAR_RED = 0xFF625D, BAR_MUTED = 0xBCC5D5,
    BAR_HOVER = 0x2E394D, BAR_SELECTED = 0x23424A, BAR_DANGER = 0x372A3E
};

// All edges use screen coordinates with Y increasing downwards.
typedef struct { double left, top, right, bottom; } ToolbarRect;
typedef struct { double x, y; } ToolbarPoint;

// Keep a toolbar row or tooltip inside its display's work area.
static inline ToolbarPoint toolbarFit(ToolbarRect work, double x, double y, double w, double h) {
    ToolbarPoint p = {fmax(work.left, fmin(x, work.right - w)), fmax(work.top, fmin(y, work.bottom - h))};
    return p;
}

// Reserve both rows below the selection, then try above it or inside its lower right corner.
static inline ToolbarPoint toolbarOrigin(ToolbarRect work, ToolbarRect area, double w, double h,
                                        double gap, double inset, int *above) {
    double space = 2 * (h + gap);
    double right = area.right, top = area.bottom + gap;
    *above = area.bottom + space > work.bottom;
    if (*above) {
        top = area.top - gap - h;
        if (area.top - space < work.top) {
            right = fmin(area.right, work.right) - inset;
            top = fmin(area.bottom, work.bottom) - inset - h;
        }
    }
    return toolbarFit(work, right - w, top, w, h);
}

// Keep the options on their current side until a screen edge forces a switch.
static inline ToolbarPoint toolbarOptionsOrigin(ToolbarRect work, ToolbarRect bar, double w, double h,
                                               double gap, int *above) {
    if (bar.bottom + gap + h > work.bottom)
        *above = 1;
    else if (bar.top - gap - h < work.top)
        *above = 0;
    double top = *above ? bar.top - gap - h : bar.bottom + gap;
    return toolbarFit(work, bar.right - w, top, w, h);
}
