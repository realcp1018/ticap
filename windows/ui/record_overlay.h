#pragma once
#include <windows.h>
#include <commctrl.h>

BOOL recordBarVisible(void);
void showRecordBar(HWND owner, RECT area, HANDLE stop, DWORD start);
void showRecordBorder(RECT area, HDSA displays);
void hideRecordingControls(void);
