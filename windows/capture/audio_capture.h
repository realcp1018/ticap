#pragma once
#include "../../common/recording_audio.h"
#include "mp4_writer.h"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

struct AudioInput {
    Microsoft::WRL::ComPtr<IAudioClient> client;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> packets;
    LONGLONG next = 0;

    HRESULT open(IMMDeviceEnumerator *devices, EDataFlow flow);
    HRESULT read(RecordingMix &mix, LONGLONG start);
    void close();
};

struct AudioCapture {
    AudioInput inputs[2];
    RecordingMix mix = {};
    LONG state = 0;
    bool gap = false;

    Recording *job = nullptr;
    HANDLE pending = nullptr;

    ~AudioCapture();
    bool current() const;
    void switchInputs();
    static DWORD WINAPI prepare(void *context);
    void update(Recording *recording, LONGLONG start);
};
