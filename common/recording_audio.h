#pragma once
#include <stdint.h>
#include <string.h>

// Hold back 100 ms so independently timed microphone and system packets can overlap.
enum { AUDIO_RATE = 48000, AUDIO_CAPACITY = AUDIO_RATE / 2, AUDIO_DELAY = AUDIO_RATE / 10 };
typedef struct {
    int64_t written;
    int16_t pcm[AUDIO_CAPACITY][2];
} RecordingMix;

// Align both sources to the video clock. Accept planar or interleaved stereo floats.
static inline void mixRecordingAudio(RecordingMix *mix, int64_t first, int frames,
                                     const float *left, const float *right, int stride) {
    int64_t offset = first - mix->written;
    if (offset >= AUDIO_CAPACITY || offset + frames <= 0)
        return;
    int begin = offset < 0 ? (int)-offset : 0;
    if (offset + frames > AUDIO_CAPACITY)
        frames = AUDIO_CAPACITY - (int)offset;
    for (int i = begin; i < frames; ++i) {
        int16_t *out = mix->pcm[(first + i) % AUDIO_CAPACITY];
        for (int channel = 0; channel < 2; ++channel) {
            // Leave headroom for the other source and saturate loud peaks.
            float value = out[channel] + (channel ? right : left)[i * stride] * (32768 * 0.75f);
            out[channel] = (int16_t)(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
        }
    }
}

// Return a contiguous stretch of the ring, including silence between input packets.
static inline int recordingAudioBlock(const RecordingMix *mix, int64_t end) {
    int available = AUDIO_CAPACITY - (int)(mix->written % AUDIO_CAPACITY);
    int64_t frames = end - mix->written;
    return frames > available ? available : (int)frames;
}
