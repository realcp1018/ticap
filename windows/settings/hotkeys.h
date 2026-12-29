#pragma once
#include <windows.h>

enum { KEY_COUNT = 3 };

BOOL validShortcut(WORD key);
void loadHotkeys(HWND hwnd);
void unregisterHotkeys(HWND hwnd);
UINT hotkeyCommand(WPARAM key);
WORD shortcutKey(int index, BOOL useDefault);
BOOL changeShortcut(HWND owner, HWND dialog, int index, WORD key);
