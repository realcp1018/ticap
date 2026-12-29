#pragma once
#include <math.h>

enum { RECORDING_FPS = 24, RECORDING_MIN_SIDE = 16 };
typedef struct { int width, height; } RecordingSize;

// Fit the selected region and display scale into an even 1080p frame, or reject it.
static inline RecordingSize recordingFrameSize(double width, double height, double scale) {
    RecordingSize size = {0, 0};
    if (width < RECORDING_MIN_SIDE || height < RECORDING_MIN_SIDE)
        return size;
    scale = fmin(scale, fmin(1920 / width, 1080 / height));
    int w = (int)(width * scale) & ~1, h = (int)(height * scale) & ~1;
    if (w >= RECORDING_MIN_SIDE && h >= RECORDING_MIN_SIDE) {
        size.width = w;
        size.height = h;
    }
    return size;
}

// Choose the H.264 target bitrate from the final frame dimensions.
static inline unsigned recordingBitrate(unsigned width, unsigned height) {
    unsigned rate = width * height * 4;
    return rate < 500000 ? 500000 : rate;
}
