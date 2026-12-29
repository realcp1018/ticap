#pragma once
#include <windows.h>

// Pass ownership to the system only on success.
BOOL publishClipboard(HWND window, UINT format, HANDLE data);

// Show brief feedback on the monitor containing the captured area.
void showCaptureSuccess(RECT area, const WCHAR *message, UINT duration);

void dismissCaptureNotice(void);
void showRecordingResult(HWND hwnd, RECT area, const WCHAR *path, HRESULT result, BOOL displayChanged, BOOL copyVideo);
