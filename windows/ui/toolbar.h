#pragma once
#include <windows.h>
#include "../../common/tooltip.h"

HWND createToolbar(HINSTANCE instance, WNDPROC proc);
int toolbarDpi(void);
void showToolbar(HWND hwnd, BOOL trayOnly);
// Move the floating toolbar back to its first-launch position.
void resetToolbarPosition(HWND hwnd);
void refreshToolbarTips(HWND hwnd);
HWND createToolbarTips(HWND hwnd);
BOOL positionToolbarTip(HWND hwnd, HWND tips, HWND otherRow, int gap);
LRESULT toolbarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

// Pass physical screen pixels to the shared toolbar calculations.
static inline ToolbarRect toolbarRect(RECT r) {
    ToolbarRect rect = {r.left, r.top, r.right, r.bottom};
    return rect;
}

// The native tooltip reports its button relative to the hovered row.
static inline POINT toolbarTipOrigin(RECT work, RECT bar, RECT other, RECT tool, int w, int h, int gap) {
    int x = bar.left + (tool.left + tool.right - w) / 2;
    UnionRect(&bar, &bar, &other);
    ToolbarPoint p = tooltipOrigin(toolbarRect(work), toolbarRect(bar), x, w, h, gap);
    POINT origin = {(LONG)p.x, (LONG)p.y};
    return origin;
}
