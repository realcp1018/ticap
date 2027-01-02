#include "stitching.h"
#include <stdlib.h>
#include <string.h>

// Bound both the live frame buffers and the work needed to search offsets.
int scrollSizeAllowed(int width, int height) {
    return width >= 32 && height >= 64 && width <= 16384 && height <= 8192 && width <= 12000000 / height;
}

// Ignore the unused alpha byte and small differences in text rasterization.
static int different(uint32_t a, uint32_t b) {
    return abs((int)(a & 255) - (int)(b & 255)) > 18 ||
           abs((int)((a >> 8) & 255) - (int)((b >> 8) & 255)) > 18 ||
           abs((int)((a >> 16) & 255) - (int)((b >> 16) & 255)) > 18;
}

// Wait for two similar samples, tolerating small changes such as a blinking caret.
int scrollStable(ScrollImage *image, const uint32_t *frame) {
    int changed = 0;
    for (int y = 0; y < 48; ++y) {
        const uint32_t *row = frame + ((2 * y + 1) * image->height / 96) * image->width;
        for (int x = 0; x < 48; ++x) {
            uint32_t pixel = row[(2 * x + 1) * image->width / 96];
            uint32_t *sample = &image->samples[y * 48 + x];
            changed += different(*sample, pixel);
            *sample = pixel;
        }
    }
    int ready = image->sampled && changed <= 5;
    image->sampled = 1;
    return ready;
}

// Traverse the native pixels along a candidate direction without rotating either frame.
typedef struct {
    const uint32_t *last, *next;
    int span, across, along, length;
} Scan;

// Compare a pair of rows or columns, ignoring the same side margins as the edge matcher.
static int differentLine(const Scan *scan, const uint32_t *a, const uint32_t *b, int step) {
    int w = scan->span;
    for (int col = w / 40; col < w - w / 40; col += step) {
        int x = col * scan->across;
        if (different(a[x], b[x]))
            return 1;
    }
    return 0;
}

// Find the longest run of identical rows or columns in a frame.
static int blankBand(const Scan *scan, const uint32_t *frame, int *start, int *end) {
    int first = 0;
    *start = *end = 0;
    for (int y = 1; y <= scan->length; ++y) {
        if (y < scan->length && !differentLine(scan, frame + first * scan->along,
                                              frame + y * scan->along, scan->span / 400 + 1))
            continue;
        if (y - first > *end - *start) {
            *start = first;
            *end = y;
        }
        first = y;
    }
    return *end - *start;
}

// Score moving edges across the overlap. Blank pixels and stationary columns cannot vote.
static int overlapScore(const Scan *scan, int first, int end,
                        int shift, int stepX, int stepY) {
    int w = scan->span, stride = scan->along, delta = shift * stride;
    int hit = 0, miss = 0, lines = 0, low = end, high = 0;
    for (int y = first; y < end - shift; y += stepY) {
        const uint32_t *a = scan->last + (y + shift) * stride, *b = scan->next + y * stride;
        int before = hit;
        for (int col = w / 40; col < w - w / 40; col += stepX) {
            int x = col * scan->across;
            if (!different(a[x], a[x - stride]) && !different(b[x], b[x - stride]))
                continue;
            if (!different(a[x], b[x + delta]) && !different(b[x], a[x - delta]) &&
                !different(a[x - stride], b[x + delta - stride]) && !different(b[x - stride], a[x - delta - stride]))
                continue;
            if (!different(a[x], b[x]) && !different(a[x - stride], b[x - stride]))
                ++hit;
            else
                ++miss;
        }
        if (miss > 48 && miss > hit * 3)
            return 0;
        if (hit > before) {
            if (!lines)
                low = y;
            high = y;
            ++lines;
        }
    }
    if (lines < 4 || hit < 12 || high - low < (end - first - shift) / 6)
        return 0;
    return (int)((int64_t)hit * 1000 / (hit + miss));
}

// Find a unique displacement and a seam inside the moving content.
static int findOverlap(const ScrollImage *image, const uint32_t *frame, int direction, int *cut, int *blank) {
    int horizontal = direction == SCROLL_LEFT || direction == SCROLL_RIGHT;
    int w = horizontal ? image->height : image->width, h = horizontal ? image->width : image->height;
    Scan scan = {image->last, frame, w, horizontal ? image->width : 1, horizontal ? 1 : image->width, h};
    if (direction == SCROLL_UP || direction == SCROLL_LEFT) {
        scan.last += (h - 1) * scan.along;
        scan.next += (h - 1) * scan.along;
        scan.along = -scan.along;
    }
    int first = h, end = 0;
    int stepX = w / 80 + 1;
    for (int y = 0; y < h; ++y) {
        int offset = y * scan.along;
        if (differentLine(&scan, scan.last + offset, scan.next + offset, stepX)) {
            if (first == h)
                first = y;
            end = y + 1;
        }
    }
    if (!end)
        return 0;
    int best = 0, second = 0, shift = 0;
    int overlap = h / 5 > 24 ? h / 5 : 24;
    for (int d = 1; d <= end - first - overlap; ++d) {
        int score = overlapScore(&scan, first + 1, end, d, stepX, (end - first - d) / 128 + 1);
        if (score > best) {
            second = best;
            best = score;
            shift = d;
        } else if (score > second)
            second = score;
    }
    if (!best && blank) {
        int oldStart, oldEnd, newStart, newEnd;
        int before = blankBand(&scan, scan.last, &oldStart, &oldEnd);
        int after = blankBand(&scan, scan.next, &newStart, &newEnd);
        if (before < overlap && after < overlap)
            return -1;
        // A clipped edge moves less. Align the other edge to keep only the longest visible gap.
        shift = oldStart - newStart;
        if (shift < oldEnd - newEnd)
            shift = oldEnd - newEnd;
        if (first > newStart)
            first = newStart;
        if (end < oldEnd)
            end = oldEnd;
        if (shift <= 0 || end - first - shift < overlap)
            return -1;
        for (int y = first; y < end - shift; ++y) {
            const uint32_t *old = scan.last + (y + shift) * scan.along;
            if (differentLine(&scan, old, scan.next + y * scan.along, w / 400 + 1))
                return -1;
        }
        *blank = 1;
    } else if (best < 780 || best - second < 90 ||
               overlapScore(&scan, first + 1, end, shift, w / 400 + 1, 1) < 780)
        return -1;
    if (!cut)
        return shift;
    *cut = (first + end + shift) / 2;
    if (*cut < image->skip)
        *cut = image->skip;
    return *cut < end ? shift : -1;
}

// Lock the first unambiguous direction and commit only the pixels behind each new seam.
int scrollAppend(ScrollImage *image, const uint32_t *frame) {
    int w = image->width, h = image->height;
    if (!frame || !scrollSizeAllowed(w, h))
        return SCROLL_ERROR;
    size_t line = (size_t)w * sizeof(*frame);
    if (!image->last) {
        image->last = malloc(line * h);
        if (!image->last)
            return SCROLL_ERROR;
        image->columns = w;
        image->rows = h;
    } else {
        static const int opposite[] = {SCROLL_UNSET, SCROLL_UP, SCROLL_DOWN, SCROLL_LEFT, SCROLL_RIGHT};
        int cut = 0, shift = 0, direction = image->direction;
        if (direction) {
            int blank = 0;
            shift = findOverlap(image, frame, direction, &cut, &blank);
            // A match behind the last viewport changes the advice, never the stitched image.
            if ((shift < 0 || blank) && findOverlap(image, frame, opposite[direction], NULL, NULL) > 0) {
                image->recoveryDirection = direction;
                shift = -1;
            }
        } else {
            for (int d = SCROLL_DOWN; d <= SCROLL_LEFT; ++d) {
                int seam, match = findOverlap(image, frame, d, &seam, NULL);
                if (match > 0) {
                    if (shift > 0 || d == image->rollbackDirection) {
                        if (d == image->rollbackDirection)
                            image->recoveryDirection = opposite[d];
                        shift = -1;
                        break;
                    }
                    direction = d;
                    shift = match;
                    cut = seam;
                } else if (!shift && match < 0)
                    shift = -1;
            }
            // Only a failed first match needs a wheel hint. Pixels still decide the direction.
            if (shift < 0 && !image->rollbackDirection)
                image->rollbackDirection = opposite[image->wheelDirection];
        }
        image->recovering = shift < 0;
        if (image->recovering) {
            if (!image->recoveryDirection)
                image->recoveryDirection = image->direction ? opposite[image->direction] : image->rollbackDirection;
            return SCROLL_UNCLEAR;
        }
        image->recoveryDirection = SCROLL_UNSET;
        if (!shift)
            return SCROLL_STILL;
        int horizontal = direction == SCROLL_LEFT || direction == SCROLL_RIGHT;
        int reverse = direction == SCROLL_LEFT || direction == SCROLL_UP;
        int extent = (horizontal ? image->columns : image->rows) + shift;
        if (extent > SCROLL_MAX_PIXELS / (horizontal ? h : w) || extent > 65535 || image->count >= SCROLL_MAX_STRIPS)
            return SCROLL_LIMIT;
        int length = cut - image->skip;
        if (length) {
            int start = reverse ? (horizontal ? w : h) - cut : image->skip;
            int stride = horizontal ? length : w;
            uint32_t *part = malloc((size_t)length * (horizontal ? h : w) * sizeof(*part));
            if (!part)
                return SCROLL_ERROR;
            if (horizontal) {
                for (int y = 0; y < h; ++y)
                    memcpy(part + y * stride, image->last + y * w + start, length * sizeof(*part));
            } else
                memcpy(part, image->last + start * w, line * length);
            image->strips[image->count++] = (ScrollStrip){part, length, stride};
        }
        image->direction = direction;
        image->skip = cut - shift;
        if (horizontal)
            image->columns = extent;
        else
            image->rows = extent;
    }
    memcpy(image->last, frame, line * h);
    return SCROLL_ADDED;
}

// Return strips in display order, including the uncommitted part of the newest viewport.
static ScrollStrip stripAt(const ScrollImage *image, int i) {
    int reverse = image->direction == SCROLL_UP || image->direction == SCROLL_LEFT;
    if (reverse)
        i = image->count - i;
    if (i < image->count)
        return image->strips[i];
    int horizontal = image->direction == SCROLL_LEFT || image->direction == SCROLL_RIGHT;
    int start = reverse ? 0 : image->skip * (horizontal ? 1 : image->width);
    int length = (horizontal ? image->width : image->height) - image->skip;
    return (ScrollStrip){image->last + start, length, image->width};
}

// Flatten once at full size. Average 4 × 4 samples per preview pixel to keep thin text visible.
void scrollRender(const ScrollImage *image, uint32_t *pixels, int width, int height) {
    int horizontal = image->direction == SCROLL_LEFT || image->direction == SCROLL_RIGHT;
    if (width == image->columns && height == image->rows) {
        for (int i = 0; i <= image->count; ++i) {
            ScrollStrip part = stripAt(image, i);
            if (horizontal) {
                for (int y = 0; y < height; ++y)
                    memcpy(pixels + y * width, part.pixels + y * part.stride, part.length * sizeof(*pixels));
                pixels += part.length;
            } else {
                memcpy(pixels, part.pixels, (size_t)width * part.length * sizeof(*pixels));
                pixels += width * part.length;
            }
        }
        return;
    }
    int i = 0, start = 0;
    ScrollStrip part = stripAt(image, i);
    int span = horizontal ? height : width, length = horizontal ? width : height;
    int sourceSpan = horizontal ? image->height : image->width;
    int sourceLength = horizontal ? image->columns : image->rows;
    for (int y = 0; y < length; ++y) {
        const uint32_t *lines[4];
        int strides[4];
        for (int j = 0; j < 4; ++j) {
            int row = (int)((int64_t)(8 * y + 2 * j + 1) * sourceLength / (8 * length));
            while (row >= start + part.length) {
                start += part.length;
                part = stripAt(image, ++i);
            }
            lines[j] = part.pixels + (row - start) * (horizontal ? 1 : part.stride);
            strides[j] = horizontal ? part.stride : 1;
        }
        for (int x = 0; x < span; ++x) {
            uint32_t rb = 0, green = 0;
            for (int k = 0; k < 4; ++k) {
                int col = (int)((int64_t)(8 * x + 2 * k + 1) * sourceSpan / (8 * span));
                for (int j = 0; j < 4; ++j) {
                    uint32_t pixel = lines[j][col * strides[j]];
                    rb += pixel & 0xff00ff;
                    green += pixel & 0xff00;
                }
            }
            pixels[horizontal ? x * width + y : y * width + x] = ((rb >> 4) & 0xff00ff) | ((green >> 4) & 0xff00);
        }
    }
}

// Release all committed strips and the last viewport on every exit path.
void scrollClear(ScrollImage *image) {
    for (int i = 0; i < image->count; ++i)
        free(image->strips[i].pixels);
    free(image->last);
    *image = (ScrollImage){0};
}
