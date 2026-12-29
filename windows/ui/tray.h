#pragma once
#include <windows.h>

BOOL createTray(HWND hwnd);
void restoreTray(UINT msg);
void removeTray(void);
void updateTray(BOOL active);
void refreshTrayTip(BOOL active);
void notifyCopyFailure(const WCHAR *path, BOOL displayChanged);
void showMenu(HWND hwnd, BOOL fromTray, BOOL active);
