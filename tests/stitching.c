#include "check.h"
#include "../common/stitching.h"

enum { W = 320, H = 240, TOP = 26, BOTTOM = 23, LENGTH = 1100 };
static uint32_t page[W * LENGTH], view[W * H], output[W * LENGTH];

// Draw lines of different lengths with a repeatable pattern of strokes and blank margins.
static void makePage(void) {
    unsigned seed = 147;
    for (int y = 0; y < LENGTH; ++y) {
        for (int x = 0; x < W; ++x) {
            seed = seed * 1664525u + 1013904223u;
            int ink = y % 21 < 12 && x > 12 && x < 270 - (y / 21 % 5) * 18 && (seed >> 30);
            page[y * W + x] = ink ? 0x283440 : 0xf8fafc;
        }
    }
}

// Take a slice, optionally keeping both bars stationary across all scroll positions.
static void viewport(int offset, int fixed) {
    memcpy(view, page + W * offset, sizeof(view));
    if (fixed) {
        memcpy(view, page, W * TOP * sizeof(*page));
        memcpy(view + W * (H - BOTTOM), page + W * (LENGTH - BOTTOM), W * BOTTOM * sizeof(*page));
    }
}

// Present the same document in each direction, with the original viewport on the leading edge.
static int indexAt(int x, int y, int length, int direction) {
    if (direction == SCROLL_UP || direction == SCROLL_LEFT)
        y = length - 1 - y;
    return direction == SCROLL_LEFT || direction == SCROLL_RIGHT ? x * length + y : y * W + x;
}

// Compare every output pixel after each movement, including repeated frames.
static void checkPage(int fixed, int direction, const int offsets[6], int extra) {
    int horizontal = direction == SCROLL_LEFT || direction == SCROLL_RIGHT;
    ScrollImage image = {.width = horizontal ? H : W, .height = horizontal ? W : H};
    static uint32_t frame[W * H];
    int bottom = fixed ? BOTTOM : 0, gapEnd = offsets[3] + H - bottom;
    for (int i = 0; i < 6; ++i) {
        viewport(offsets[i] + (i > 3 ? extra : 0), fixed);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                frame[indexAt(x, y, H, direction)] = view[y * W + x];
        CHECK(scrollAppend(&image, frame) == SCROLL_ADDED);
        CHECK(!image.recovering && image.direction == (i ? direction : SCROLL_UNSET));
        int length = offsets[i] + H;
        CHECK(image.rows == (horizontal ? W : length) && image.columns == (horizontal ? length : W));
        scrollRender(&image, output, image.columns, image.rows);
        for (int y = 0; y < length; ++y) {
            int row = y >= length - bottom ? LENGTH - length + y : y + (y >= gapEnd ? extra : 0);
            for (int x = 0; x < W; ++x)
                CHECK(page[row * W + x] == output[indexAt(x, y, length, direction)]);
        }
        CHECK(scrollAppend(&image, frame) == SCROLL_STILL);
        if (i == 2) {
            // Jump past the overlap, then go too far in the other direction.
            const int opposite[] = {SCROLL_UNSET, SCROLL_UP, SCROLL_DOWN, SCROLL_LEFT, SCROLL_RIGHT};
            for (int j = 0; j < 2; ++j) {
                viewport(j ? offsets[1] : 840, fixed);
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        frame[indexAt(x, y, H, direction)] = view[y * W + x];
                CHECK(scrollAppend(&image, frame) == SCROLL_UNCLEAR);
                CHECK(image.direction == direction && image.recovering);
                CHECK(image.recoveryDirection == (j ? direction : opposite[direction]));
            }
        }
    }
    if (direction == SCROLL_DOWN) {
        viewport(840, fixed);
        CHECK(scrollAppend(&image, view) == SCROLL_UNCLEAR && image.rows == offsets[5] + H);
    }
    uint32_t preview[80 * 211];
    int width = image.columns / (horizontal ? 3 : 4), height = image.rows / (horizontal ? 4 : 3);
    scrollRender(&image, preview, width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            unsigned blue = 0;
            for (int i = 0; i < 4; ++i) {
                int row = horizontal ? 4 * y + i : 3 * y + (i == 3 ? 2 : i != 0);
                for (int j = 0; j < 4; ++j) {
                    int col = horizontal ? 3 * x + (j == 3 ? 2 : j != 0) : 4 * x + j;
                    blue += output[row * image.columns + col] & 255;
                }
            }
            CHECK((preview[y * width + x] & 255) == blue / 16);
        }
    }
    scrollClear(&image);
}

// Overshooting the starting view on the way back must not lock the opposite direction.
static void checkRollback(int direction) {
    int step = direction == SCROLL_DOWN ? 67 : -67;
    ScrollImage image = {.width = W, .height = H};
    viewport(400, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_ADDED);
    image.wheelDirection = direction;
    viewport(400 + 5 * step, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_UNCLEAR);
    image.wheelDirection = direction == SCROLL_DOWN ? SCROLL_UP : SCROLL_DOWN;
    CHECK(image.recovering && image.recoveryDirection == image.wheelDirection);
    viewport(400, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_STILL && !image.recovering);
    viewport(400 - step, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_UNCLEAR);
    CHECK(image.direction == SCROLL_UNSET && image.rows == H);
    CHECK(image.recoveryDirection == direction);
    viewport(400 + step, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_ADDED);
    CHECK(image.direction == direction && image.rows == H + 67);
    scrollClear(&image);
}

// Reject ambiguous repetitions and blank frames, and leave a capped result intact.
int main(void) {
    CHECK(!scrollSizeAllowed(0, 12) && !scrollSizeAllowed(16384, 8192));
    CHECK(scrollSizeAllowed(3840, 2160));
    makePage();
    checkRollback(SCROLL_DOWN);
    checkRollback(SCROLL_UP);
    const int steps[] = {0, 67, 193, 254, 387, 393};
    for (int d = SCROLL_DOWN; d <= SCROLL_LEFT; ++d) {
        checkPage(0, d, steps, 0);
        checkPage(1, d, steps, 0);
    }
    const int gap[] = {0, 67, 134, 191, 193, 318};
    // Preserve the exact spacing when both ends still fit in the viewport.
    for (int i = gap[3] * W; i < (gap[3] + H / 2) * W; ++i)
        page[i] = 0xf8fafc;
    checkPage(0, SCROLL_DOWN, gap, 0);
    // Keep one blank viewport, then pick up the first two rows after the extra space.
    const int extra = 294;
    for (int fixed = 0; fixed <= 1; ++fixed) {
        makePage();
        int first = gap[3] + (fixed ? TOP : 0), end = gap[3] + H - (fixed ? BOTTOM : 0);
        for (int i = first * W; i < (end + extra) * W; ++i)
            page[i] = 0xf8fafc;
        for (int d = SCROLL_DOWN; d <= SCROLL_LEFT; ++d)
            checkPage(fixed, d, gap, extra);
    }
    makePage();
    ScrollImage image = {.width = W, .height = H};
    viewport(0, 0);
    CHECK(!scrollStable(&image, view) && scrollStable(&image, view));
    CHECK(scrollAppend(&image, view) == SCROLL_ADDED);
    viewport(83, 0);
    CHECK(!scrollStable(&image, view));
    view[70 * W + 129] ^= 0xffffff;
    CHECK(scrollStable(&image, view));
    image.rows = 65530;
    CHECK(scrollAppend(&image, view) == SCROLL_LIMIT && image.rows == 65530);
    scrollClear(&image);
    image.width = W;
    image.height = H;
    for (int y = 30; y < LENGTH; ++y)
        memcpy(page + y * W, page + y % 30 * W, W * sizeof(*page));
    viewport(0, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_ADDED);
    viewport(47, 0);
    CHECK(scrollAppend(&image, view) == SCROLL_UNCLEAR);
    CHECK(image.recovering && image.recoveryDirection == SCROLL_UNSET);
    memset(view, 0xff, sizeof(view));
    CHECK(scrollAppend(&image, view) == SCROLL_UNCLEAR);
    scrollClear(&image);
    return 0;
}
