#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Encode a desktop rectangle until stop is signaled, then notify the toolbar.
typedef struct {
    HWND toolbar;
    HANDLE stop;
    volatile LONG audio; // Odd while enabled. Each click advances the counter.
    RECT area;
    BOOL fileCreated;
    WCHAR path[MAX_PATH];
} Recording;

// Initialize on first use and shut down on the UI thread at application exit.
HRESULT initializeRecorder(void);
void shutdownRecorder(void);

// Return the even output size, or zero if the region cannot be encoded.
SIZE recordingSize(RECT area);

DWORD WINAPI recordVideo(void *context);

#ifdef __cplusplus
}
HRESULT saveVideo(Recording *job);
#endif
