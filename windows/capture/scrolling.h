#pragma once
#include <windows.h>

// Keep the selection window alive for keyboard commands and the current capture session.
const WCHAR *beginScrolling(HWND window, RECT area);
int scrollingMessage(HWND window, UINT msg, WPARAM wp, LPARAM lp);
HBITMAP endScrolling(HWND window, BOOL copy);
