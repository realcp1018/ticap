#pragma once
#include <windows.h>

static const WCHAR settingsKey[] = L"Software\\TiCap";

void loadSettings(HWND hwnd, BOOL isInstalled);
void showSettings(void);
void refreshSettingsLanguage(void);
HWND settingsWindow(void);
BOOL processSettingsMessage(MSG *message);
void placeFolder(void);
void shortcutWarning(HWND field, const WCHAR *message);
LRESULT handleHotkey(HWND hwnd, WPARAM key);
const WCHAR *recordingFolder(void);
BOOL recordAudioEnabled(void);
BOOL copyVideoEnabled(void);
