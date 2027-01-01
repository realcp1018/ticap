#pragma once
#include <stdint.h>

enum { SCROLL_MAX_STRIPS = 512, SCROLL_MAX_PIXELS = 32000000 };
enum { SCROLL_ADDED, SCROLL_STILL, SCROLL_UNCLEAR, SCROLL_LIMIT, SCROLL_ERROR };
enum { SCROLL_UNSET, SCROLL_DOWN, SCROLL_UP, SCROLL_RIGHT, SCROLL_LEFT };

typedef struct {
    uint32_t *pixels;
    int length, stride;
} ScrollStrip;

// Width and height describe the live BGRA frame. Columns and rows describe the whole image.
typedef struct {
    int width, height, columns, rows, direction, count, skip;
    int wheelDirection, rollbackDirection;
    // Preview guidance can change without changing the locked stitching direction.
    int recovering, recoveryDirection;
    ScrollStrip strips[SCROLL_MAX_STRIPS];
    uint32_t *last;
    uint32_t samples[48 * 48];
    int sampled;
} ScrollImage;

int scrollSizeAllowed(int width, int height);
int scrollStable(ScrollImage *image, const uint32_t *frame);
int scrollAppend(ScrollImage *image, const uint32_t *frame);
void scrollRender(const ScrollImage *image, uint32_t *pixels, int width, int height);
void scrollClear(ScrollImage *image);
