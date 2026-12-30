#pragma once
#include "toolbar.h"

enum { EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_TOP = 4, EDGE_BOTTOM = 8 };
enum { HANDLE_SIZE = 7, EDGE_REACH = 5 };
static const int selectionEdges[] = {
    EDGE_LEFT | EDGE_TOP, EDGE_RIGHT | EDGE_TOP, EDGE_LEFT | EDGE_BOTTOM, EDGE_RIGHT | EDGE_BOTTOM,
    EDGE_LEFT, EDGE_RIGHT, EDGE_TOP, EDGE_BOTTOM
};
enum { SELECTION_EDGE_COUNT = sizeof(selectionEdges) / sizeof(selectionEdges[0]) };

// Place the eight grips on the actual selection, even when it spans multiple displays.
static inline ToolbarPoint selectionHandle(ToolbarRect r, int edge) {
    ToolbarPoint p = {
        edge & EDGE_LEFT ? r.left : edge & EDGE_RIGHT ? r.right : (r.left + r.right) / 2,
        edge & EDGE_TOP ? r.top : edge & EDGE_BOTTOM ? r.bottom : (r.top + r.bottom) / 2
    };
    return p;
}

// Partition the border into corners and full edges, leaving room to draw in small selections.
static inline ToolbarRect selectionEdgeRect(ToolbarRect r, int edge, double reach) {
    double x = fmin(reach, (r.right - r.left) / 3);
    double y = fmin(reach, (r.bottom - r.top) / 3);
    ToolbarRect hit = {
        .left = edge & EDGE_LEFT ? r.left - reach : edge & EDGE_RIGHT ? r.right - x : r.left + x,
        .top = edge & EDGE_TOP ? r.top - reach : edge & EDGE_BOTTOM ? r.bottom - y : r.top + y,
        .right = edge & EDGE_RIGHT ? r.right + reach : edge & EDGE_LEFT ? r.left + x : r.right - x,
        .bottom = edge & EDGE_BOTTOM ? r.bottom + reach : edge & EDGE_TOP ? r.top + y : r.bottom - y
    };
    return hit;
}

// Use the same regions for cursor feedback and the initial press.
static inline int selectionEdgeAt(ToolbarRect r, double x, double y, double reach) {
    for (int i = 0; i < SELECTION_EDGE_COUNT; ++i) {
        ToolbarRect hit = selectionEdgeRect(r, selectionEdges[i], reach);
        if (x >= hit.left && x < hit.right && y >= hit.top && y < hit.bottom)
            return selectionEdges[i];
    }
    return 0;
}

// Keep the grab offset until the pointer reaches the desktop limit, including the last pixel.
static inline ToolbarRect resizeSelection(ToolbarRect r, int edge, ToolbarPoint start, ToolbarPoint point,
                                          ToolbarRect bounds) {
    double dx = round(point.x - start.x), dy = round(point.y - start.y);
    if (edge & EDGE_LEFT)
        r.left = dx < 0 && point.x <= bounds.left ? bounds.left : fmax(bounds.left, fmin(r.left + dx, r.right - 1));
    if (edge & EDGE_RIGHT)
        r.right = dx > 0 && point.x >= bounds.right - 1 ? bounds.right : fmin(bounds.right, fmax(r.right + dx, r.left + 1));
    if (edge & EDGE_TOP)
        r.top = dy < 0 && point.y <= bounds.top ? bounds.top : fmax(bounds.top, fmin(r.top + dy, r.bottom - 1));
    if (edge & EDGE_BOTTOM)
        r.bottom = dy > 0 && point.y >= bounds.bottom - 1 ? bounds.bottom : fmin(bounds.bottom, fmax(r.bottom + dy, r.top + 1));
    return r;
}
