#pragma once
#include <windows.h>
#include <commctrl.h>
#include "capture/mp4_writer.h"

BOOL recordBarVisible(void);
void showRecordBar(Recording *job, DWORD start);
void showRecordBorder(RECT area, HDSA displays);
void hideRecordingControls(void);
