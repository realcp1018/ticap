#pragma once
#include <windows.h>

// Draw the shared setup window and handle cancellation.
INT_PTR setupDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp, int initialFocus);
// Initialize the install options and handle toggle labels.
INT_PTR installDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp);
// Show the installed and incoming versions before an update.
INT_PTR CALLBACK updateProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp);
// Explain why a standalone EXE cannot install over an MSI.
void showMsiNotice(const WCHAR *version);

BOOL offerInstall(HWND owner);
const WCHAR *pendingInstallation(void);
int confirmUpdate(BOOL running, const WCHAR *version);
int confirmUninstall(const WCHAR *target, BOOL running);
