#pragma once
#include <windows.h>

BOOL recordingActive(void);
void handleRecordingMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void checkRecordingDisplays(HWND hwnd);
void revealRecordBar(void);
void stopRecording(UINT command);
void endRecordingSession(void);
