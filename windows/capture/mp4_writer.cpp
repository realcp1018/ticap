#include "mp4_writer.h"
#include "audio_capture.h"
#include "recording_files.h"
#include "app_messages.h"
#include "../../common/recording.h"
#include <dwmapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

// Reserve the AAC track before writing the first video frame, even when starting muted.
static HRESULT configureAudio(IMFSinkWriter *writer, DWORD *stream) {
    ComPtr<IMFMediaType> type;
    TICAP_CHECK_HR(MFCreateMediaType(&type));
    TICAP_CHECK_HR(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
    TICAP_CHECK_HR(type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, AUDIO_RATE));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 16000));
    TICAP_CHECK_HR(writer->AddStream(type.Get(), stream));
    WAVEFORMATEX pcm = {WAVE_FORMAT_PCM, 2, AUDIO_RATE, AUDIO_RATE * 4, 4, 16, 0};
    TICAP_CHECK_HR(MFCreateMediaType(type.ReleaseAndGetAddressOf()));
    TICAP_CHECK_HR(MFInitMediaTypeFromWaveFormatEx(type.Get(), &pcm, sizeof(pcm)));
    return writer->SetInputMediaType(*stream, type.Get(), nullptr);
}

// Negotiate H.264 and AAC on the same system MP4 writer.
static HRESULT configure(IMFSinkWriter *writer, UINT w, UINT h, DWORD *stream, DWORD *audio) {
    ComPtr<IMFMediaType> type;
    TICAP_CHECK_HR(MFCreateMediaType(&type));
    TICAP_CHECK_HR(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    TICAP_CHECK_HR(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    TICAP_CHECK_HR(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, w, h));
    TICAP_CHECK_HR(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, RECORDING_FPS, 1));
    TICAP_CHECK_HR(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    TICAP_CHECK_HR(type->SetUINT32(MF_MT_AVG_BITRATE, recordingBitrate(w, h)));
    TICAP_CHECK_HR(writer->AddStream(type.Get(), stream));
    ComPtr<IMFMediaType> input;
    TICAP_CHECK_HR(MFCreateMediaType(&input));
    TICAP_CHECK_HR(type->CopyAllItems(input.Get()));
    TICAP_CHECK_HR(input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
    TICAP_CHECK_HR(input->DeleteItem(MF_MT_AVG_BITRATE));
    TICAP_CHECK_HR(input->SetUINT32(MF_MT_DEFAULT_STRIDE, w * 4));
    TICAP_CHECK_HR(writer->SetInputMediaType(*stream, input.Get(), nullptr));
    TICAP_CHECK_HR(configureAudio(writer, audio));
    return writer->BeginWriting();
}

// Give the encoder an owned sample on the common recording timeline.
static HRESULT submit(IMFSinkWriter *writer, DWORD stream, const void *data, DWORD size, LONGLONG time,
                      LONGLONG duration, HANDLE stop, bool discontinuity = false) {
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> buffer;
    TICAP_CHECK_HR(MFCreateMemoryBuffer(size, &buffer));
    BYTE *bytes;
    TICAP_CHECK_HR(buffer->Lock(&bytes, nullptr, nullptr));
    CopyMemory(bytes, data, size);
    TICAP_CHECK_HR(buffer->Unlock());
    TICAP_CHECK_HR(buffer->SetCurrentLength(size));
    TICAP_CHECK_HR(MFCreateSample(&sample));
    TICAP_CHECK_HR(sample->AddBuffer(buffer.Get()));
    TICAP_CHECK_HR(sample->SetSampleTime(time));
    TICAP_CHECK_HR(sample->SetSampleDuration(duration));
    if (discontinuity)
        TICAP_CHECK_HR(sample->SetUINT32(MFSampleExtension_Discontinuity, TRUE));
    if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
        return S_FALSE;
    return writer->WriteSample(stream, sample.Get());
}

// Derive timestamps from absolute sample counts, avoiding rounding drift across blocks.
static HRESULT writeAudio(IMFSinkWriter *writer, DWORD stream, AudioCapture &audio, LONGLONG end) {
    RecordingMix &mix = audio.mix;
    // Until the first unmute, advance the clock without encoding silent AAC frames.
    if (!audio.state && end > mix.written) {
        if (!audio.gap || end / AUDIO_RATE != mix.written / AUDIO_RATE)
            TICAP_CHECK_HR(writer->SendStreamTick(stream, mix.written * 10000000 / AUDIO_RATE));
        audio.gap = true;
        mix.written = end;
        return S_OK;
    }
    while (mix.written < end) {
        int frames = recordingAudioBlock(&mix, end);
        auto pcm = mix.pcm + mix.written % AUDIO_CAPACITY;
        DWORD size = frames * sizeof(*pcm);
        LONGLONG time = mix.written * 10000000 / AUDIO_RATE;
        LONGLONG duration = (mix.written + frames) * 10000000 / AUDIO_RATE - time;
        TICAP_CHECK_HR(submit(writer, stream, pcm, size, time, duration, nullptr, audio.gap));
        audio.gap = false;
        ZeroMemory(pcm, size);
        mix.written += frames;
    }
    return S_OK;
}

// Apply the encoder's size limits to both the selection and the actual stream.
SIZE recordingSize(RECT area) {
    RecordingSize size = recordingFrameSize(area.right - area.left, area.bottom - area.top, 1);
    return {size.width, size.height};
}

struct CursorShape {
    HCURSOR handle;
    SIZE size;
    POINT hotspot;
};

// Draw the visible system cursor with its click point aligned to the scaled recording.
static void drawCursor(HDC dc, const RECT &area, SIZE output, CursorShape &shape) {
    CURSORINFO cursor = {sizeof(cursor)};
    if (!GetCursorInfo(&cursor) || cursor.flags != CURSOR_SHOWING || !cursor.hCursor ||
        !PtInRect(&area, cursor.ptScreenPos))
        return;

    int width = area.right - area.left, height = area.bottom - area.top;
    if (cursor.hCursor != shape.handle) {
        ICONINFO icon = {};
        if (!GetIconInfo(cursor.hCursor, &icon))
            return;
        DeleteObject(icon.hbmMask);
        if (icon.hbmColor) {
            BITMAP bitmap = {};
            int bytes = GetObjectW(icon.hbmColor, sizeof(bitmap), &bitmap);
            DeleteObject(icon.hbmColor);
            if (!bytes)
                return;
            shape.size.cx = max(1, MulDiv(bitmap.bmWidth, output.cx, width));
            shape.size.cy = max(1, MulDiv(bitmap.bmHeight, output.cy, height));
            shape.hotspot.x = MulDiv(icon.xHotspot, shape.size.cx, bitmap.bmWidth);
            shape.hotspot.y = MulDiv(icon.yHotspot, shape.size.cy, bitmap.bmHeight);
        } else {
            // Native size preserves single-pixel lines in monochrome cursor masks.
            shape.size = {};
            shape.hotspot = {LONG(icon.xHotspot), LONG(icon.yHotspot)};
        }
        shape.handle = cursor.hCursor;
    }
    int x = (cursor.ptScreenPos.x - area.left) * output.cx / width;
    int y = (cursor.ptScreenPos.y - area.top) * output.cy / height;
    DrawIconEx(dc, x - shape.hotspot.x, y - shape.hotspot.y, cursor.hCursor,
               shape.size.cx, shape.size.cy, 0, nullptr, DI_NORMAL);
}

// Reuse a single capture surface and let the writer throttle encoding.
static HRESULT capture(Recording *job, IMFSinkWriter *writer) {
    RECT area = job->area;
    int width = area.right - area.left, height = area.bottom - area.top;
    SIZE size = recordingSize(area);
    int w = size.cx, h = size.cy;
    if (!w)
        return E_INVALIDARG;
    DWORD stream, audioStream;
    TICAP_CHECK_HR(configure(writer, w, h, &stream, &audioStream));
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    void *pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    HRESULT result = E_FAIL;
    if (screen && dc && bitmap && SelectObject(dc, bitmap)) {
        AudioCapture audio;
        audio.update(job, 0);
        DwmFlush();
        DwmFlush();
        // If sound is enabled by default, start the video clock only once inputs are ready.
        if (audio.pending)
            WaitForSingleObject(audio.pending, INFINITE);
        LARGE_INTEGER start, now, frequency;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        LONGLONG origin = (LONGLONG)(start.QuadPart * (10000000.0 / frequency.QuadPart));
        PostMessageW(job->toolbar, RECORD_READY, GetTickCount(), 0);
        LONGLONG due = 0, end = 0;
        constexpr LONGLONG frame = 10000000 / RECORDING_FPS;
        CursorShape cursor = {};
        result = S_FALSE; // A stop before the first submitted frame cancels the recording.
        while (WaitForSingleObject(job->stop, 0) == WAIT_TIMEOUT) {
            QueryPerformanceCounter(&now);
            LONGLONG elapsed = (now.QuadPart - start.QuadPart) * 10000000 / frequency.QuadPart;
            if (!StretchBlt(dc, 0, 0, w, h, screen, area.left, area.top, width, height, SRCCOPY | CAPTUREBLT)) {
                if (WaitForSingleObject(job->stop, 0) != WAIT_OBJECT_0)
                    result = E_FAIL;
                break;
            }
            drawCursor(dc, area, size, cursor);
            GdiFlush();
            HRESULT written = submit(writer, stream, pixels, w * h * 4, elapsed, frame, job->stop);
            if (written == S_FALSE)
                break;
            result = written;
            if (FAILED(result))
                break;
            end = (elapsed + frame) * AUDIO_RATE / 10000000;
            audio.update(job, origin);
            result = writeAudio(writer, audioStream, audio, end - AUDIO_DELAY);
            if (FAILED(result))
                break;
            QueryPerformanceCounter(&now);
            due = max(due + frame, elapsed);
            LONGLONG remaining = due - (now.QuadPart - start.QuadPart) * 10000000 / frequency.QuadPart;
            if (WaitForSingleObject(job->stop, DWORD((max(0LL, remaining) + 9999) / 10000)) == WAIT_OBJECT_0)
                break;
        }
        if (end) {
            audio.update(job, origin);
            HRESULT flushed = writeAudio(writer, audioStream, audio, end);
            if (result == S_OK)
                result = flushed;
        }
    }
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    if (screen) ReleaseDC(nullptr, screen);
    HRESULT finalized = writer->Finalize();
    return result == S_OK ? finalized : result;
}

// Create a new recording in the configured folder without replacing existing files.
HRESULT saveVideo(Recording *job) {
    if (WaitForSingleObject(job->stop, 0) == WAIT_OBJECT_0)
        return S_FALSE;
    HRESULT hr;
    TICAP_CHECK_HR(prepareRecordingPath(job->path));
    ComPtr<IMFAttributes> options;
    TICAP_CHECK_HR(MFCreateAttributes(&options, 2));
    TICAP_CHECK_HR(options->SetUINT32(MF_LOW_LATENCY, TRUE));
    TICAP_CHECK_HR(options->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE));
    ComPtr<IMFByteStream> file;
    TICAP_CHECK_HR(MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE, job->path, &file));
    job->fileCreated = TRUE;
    ComPtr<IMFSinkWriter> writer;
    hr = MFCreateSinkWriterFromURL(job->path, file.Get(), options.Get(), &writer);
    if (SUCCEEDED(hr))
        hr = capture(job, writer.Get());
    writer.Reset();
    file.Reset();
    discardIncompleteRecording(job->path, hr);
    return hr;
}

static HMODULE mediaPlatform;

// Start Media Foundation on the UI thread only when the first recording is requested.
HRESULT initializeRecorder(void) {
    if (mediaPlatform)
        return S_OK;
    TICAP_CHECK_HR(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    mediaPlatform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HRESULT hr = mediaPlatform ? MFStartup(MF_VERSION) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    if (FAILED(hr)) {
        if (mediaPlatform)
            FreeLibrary(mediaPlatform);
        mediaPlatform = nullptr;
        CoUninitialize();
    }
    return hr;
}

// Release the shared platform after the last recording has finished.
void shutdownRecorder(void) {
    if (!mediaPlatform)
        return;
    MFShutdown();
    FreeLibrary(mediaPlatform);
    mediaPlatform = nullptr;
    CoUninitialize();
}

// Keep the writer and its COM apartment local to each recording.
DWORD WINAPI recordVideo(void *context) {
    Recording *job = static_cast<Recording *>(context);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        HMODULE writer = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        hr = writer ? saveVideo(job) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        if (writer) FreeLibrary(writer);
        CoUninitialize();
    }
    if (!PostMessageW(job->toolbar, RECORD_DONE, (WPARAM)hr, 0))
        SendMessageW(job->toolbar, RECORD_DONE, (WPARAM)hr, 0);
    return 0;
}
