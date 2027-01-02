#pragma once
#include <windows.h>

BOOL createTray(HWND hwnd);
void restoreTray(UINT msg);
void removeTray(void);
void updateTray(BOOL active);
void refreshTrayTip(BOOL active);
void showTrayNotice(const WCHAR *title, const WCHAR *message);
void showMenu(HWND hwnd, BOOL fromTray, BOOL active);
