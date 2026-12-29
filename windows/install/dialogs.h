#pragma once
#include <windows.h>

BOOL offerInstall(HWND owner);
const WCHAR *pendingInstallation(void);
int confirmUpdate(BOOL running, const WCHAR *version);
int confirmUninstall(const WCHAR *target, BOOL running);
