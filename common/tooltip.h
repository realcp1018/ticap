#pragma once
#include "toolbar.h"

// Start above the hovered button, then try right, left and below both visible rows.
static inline ToolbarPoint tooltipOrigin(ToolbarRect work, ToolbarRect rows, double x, double w,
                                        double h, double gap) {
    double y = rows.top - gap - h;
    if (y < work.top) {
        double right = rows.right + gap, left = rows.left - gap - w;
        if (right + w <= work.right || left >= work.left) {
            x = right + w <= work.right ? right : left;
            y = (rows.top + rows.bottom - h) / 2;
        } else {
            y = rows.bottom + gap;
        }
    }
    return toolbarFit(work, x, y, w, h);
}
