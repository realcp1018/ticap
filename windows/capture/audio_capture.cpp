#include "audio_capture.h"
#include "recording_files.h"
#include "app_messages.h"

// Ask the shared engine to convert the default microphone or speaker mix to stereo.
HRESULT AudioInput::open(IMMDeviceEnumerator *devices, EDataFlow flow) {
    Microsoft::WRL::ComPtr<IMMDevice> device;
    TICAP_CHECK_HR(devices->GetDefaultAudioEndpoint(flow, eConsole, &device));
    TICAP_CHECK_HR(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client));
    WAVEFORMATEX format = {WAVE_FORMAT_IEEE_FLOAT, 2, AUDIO_RATE, AUDIO_RATE * 8, 8, 32, 0};
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (flow == eRender)
        flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    return client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 3000000, 0, &format, nullptr);
}

// WASAPI timestamps the first frame of each packet in 100 ns QPC units.
HRESULT AudioInput::read(RecordingMix &mix, LONGLONG start) {
    for (;;) {
        BYTE *bytes;
        UINT frames;
        DWORD flags;
        UINT64 time;
        TICAP_CHECK_HR(packets->GetBuffer(&bytes, &frames, &flags, nullptr, &time));
        if (!frames)
            return S_OK;
        LONGLONG first = ((LONGLONG)time - start) * AUDIO_RATE / 10000000;
        // Keep adjacent packets contiguous through timestamp jitter, but correct drift.
        if (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)
            first = next ? next : mix.written;
        else if (next && first > next - AUDIO_RATE / 1000 && first < next + AUDIO_RATE / 1000)
            first = next;
        next = first + frames;
        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
            const float *data = reinterpret_cast<const float *>(bytes);
            mixRecordingAudio(&mix, first, frames, data, data + 1, 2);
        }
        TICAP_CHECK_HR(packets->ReleaseBuffer(frames));
    }
}

// Release the endpoint on mute, including a partially initialized client.
void AudioInput::close() {
    if (client)
        client->Stop();
    packets.Reset();
    client.Reset();
    next = 0;
}

// Keep the recording and its stop event alive until the last device change finishes.
AudioCapture::~AudioCapture() {
    if (pending) {
        WaitForSingleObject(pending, INFINITE);
        CloseHandle(pending);
    }
}

// Ignore stale requests, including a mute followed immediately by another unmute.
bool AudioCapture::current() const {
    return state == InterlockedCompareExchange(&job->audio, 0, 0) &&
           WaitForSingleObject(job->stop, 0) == WAIT_TIMEOUT;
}

// The device worker exclusively owns the clients until the recording thread joins it.
void AudioCapture::switchInputs() {
    for (auto &input : inputs)
        input.close();
    if (!(state & 1) || !current())
        return;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
        return;
    for (int i = 0; i < 2 && current(); ++i) {
        if (FAILED(inputs[i].open(devices.Get(), i ? eCapture : eRender)))
            inputs[i].close();
    }
    for (auto &input : inputs) {
        if (input.client && current() && FAILED(input.client->Start()))
            input.close();
    }
    if (!current()) {
        for (auto &input : inputs)
            input.close();
    }
}

// Both workers share the MTA. Capture services stay on the recording thread.
DWORD WINAPI AudioCapture::prepare(void *context) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        static_cast<AudioCapture *>(context)->switchInputs();
        CoUninitialize();
    }
    return hr;
}

// Poll device changes without delaying video frames, then drain timestamped packets.
void AudioCapture::update(Recording *recording, LONGLONG start) {
    bool changed = pending != nullptr, failed = false;
    if (pending) {
        if (WaitForSingleObject(pending, 0) != WAIT_OBJECT_0)
            return;
        DWORD result;
        failed = !GetExitCodeThread(pending, &result) || FAILED((HRESULT)result);
        CloseHandle(pending);
        pending = nullptr;
    }
    LONG requested = InterlockedCompareExchange(&recording->audio, 0, 0);
    if (state != requested) {
        job = recording;
        state = requested;
        // Release each capture service on the same thread that called GetService.
        for (auto &input : inputs)
            input.packets.Reset();
        if (!current())
            return;
        pending = CreateThread(nullptr, 0, prepare, this, 0, nullptr);
        if (pending)
            return;
        changed = failed = true;
    }
    if (changed) {
        for (auto &input : inputs) {
            if (input.client && (failed || FAILED(input.client->GetService(IID_PPV_ARGS(&input.packets)))))
                input.close();
        }
    }
    if (!(state & 1))
        return;
    if (start) {
        for (auto &input : inputs) {
            if (input.packets && FAILED(input.read(mix, start))) {
                input.close();
                changed = true;
            }
        }
    }
    if (changed && current() && (!inputs[0].packets || !inputs[1].packets)) {
        if (!inputs[0].packets && !inputs[1].packets)
            InterlockedCompareExchange(&job->audio, state + 1, state);
        PostMessageW(job->toolbar, RECORD_AUDIO_ERROR, inputs[0].packets != nullptr, inputs[1].packets != nullptr);
    }
}
