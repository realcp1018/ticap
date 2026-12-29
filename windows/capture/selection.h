#pragma once
#include <windows.h>

// Report whether the desktop is being captured or selected.
BOOL desktopSelectionActive(void);

// Share the same desktop coordinates for snapshots and screen recordings.
void selectDesktop(HWND toolbar, BOOL fullScreen, BOOL video);

// Locate the display for feedback about a capture.
HMONITOR captureMonitor(RECT area);

// Normalize both drag directions, counting a display's last pixel only on the far edge.
static inline RECT dragSelection(POINT from, POINT to, POINT fromLimit, POINT toLimit) {
    RECT rect = {0};
    if (from.x != to.x && from.y != to.y)
        SetRect(&rect, min(from.x, to.x), min(from.y, to.y), max(fromLimit.x, toLimit.x), max(fromLimit.y, toLimit.y));
    return rect;
}
