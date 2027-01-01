#pragma once
#include <stdint.h>

enum { PAGE_WIDTH = 96, VIEW_HEIGHT = 128, SCROLL_STEP = 28 };

// Give both platforms the same two overlapping views with a unique seam.
static void fillScrollPage(uint32_t *pixels) {
    unsigned seed = 147;
    for (int i = 0; i < PAGE_WIDTH * (VIEW_HEIGHT + SCROLL_STEP); ++i) {
        seed = seed * 1664525u + 1013904223u;
        pixels[i] = (seed >> 31) ? 0xffffff : 0;
    }
}
