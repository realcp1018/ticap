#pragma once
#include <math.h>

typedef struct { double x, y; } ArrowPoint;
enum { ARROW_POINTS = 7 };

// Build a tapered shaft and swept head in selection-local coordinates on either platform.
static inline int arrowOutline(ArrowPoint points[ARROW_POINTS], ArrowPoint start, ArrowPoint tip,
                               double width, int snap, ArrowPoint limit) {
    double dx = tip.x - start.x, dy = tip.y - start.y;
    if (snap) {
        // Project onto the nearest 45-degree direction without moving the tip outside the crop.
        const double slope = 0.41421356237; // tan(22.5 degrees)
        if (fabs(dy) <= fabs(dx) * slope)
            dy = 0;
        else if (fabs(dx) <= fabs(dy) * slope)
            dx = 0;
        else {
            // Round once so opposite signs cannot put the two axes a pixel apart.
            double side = round((fabs(dx) + fabs(dy)) / 2);
            double roomX = dx < 0 ? start.x : limit.x - start.x;
            double roomY = dy < 0 ? start.y : limit.y - start.y;
            if (side > roomX)
                side = roomX;
            if (side > roomY)
                side = roomY;
            dx = dx < 0 ? -side : side;
            dy = dy < 0 ? -side : side;
        }
    }
    double length = sqrt(dx * dx + dy * dy);
    if (length < 1)
        return 0;
    double unit = width < length / 10 ? width : length / 10;
    double wing = length - 5 * unit, neck = length - 3.6 * unit;
    ArrowPoint outline[ARROW_POINTS] = {
        {0, -0.2 * unit}, {neck, -0.9 * unit}, {wing, -2.6 * unit}, {length, 0},
        {wing, 2.6 * unit}, {neck, 0.9 * unit}, {0, 0.2 * unit}
    };
    dx /= length;
    dy /= length;
    for (int i = 0; i < ARROW_POINTS; ++i) {
        points[i].x = start.x + dx * outline[i].x - dy * outline[i].y;
        points[i].y = start.y + dy * outline[i].x + dx * outline[i].y;
    }
    return ARROW_POINTS;
}
