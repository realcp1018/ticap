#pragma once
#include <windows.h>

extern const WCHAR settingsKey[];

void loadSettings(HWND hwnd, BOOL isInstalled);
void showSettings(void);
HWND settingsWindow(void);
BOOL processSettingsMessage(MSG *message);
void placeFolder(void);
void shortcutWarning(HWND field, const WCHAR *message);
LRESULT handleHotkey(HWND hwnd, WPARAM key);
const WCHAR *recordingFolder(void);
BOOL copyVideoEnabled(void);
