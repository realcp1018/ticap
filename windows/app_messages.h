#pragma once
#include <windows.h>

// Shell notifications use lParam for the mouse message.
enum {
    TRAY_MESSAGE = WM_APP + 1,
    // Worker to UI, posted with the HRESULT in wParam after closing the file.
    // If posting fails, the worker sends the same message synchronously.
    RECORD_DONE = WM_APP + 2,
    // Selection to UI, synchronous only. The RECT* in lParam is borrowed for this call.
    // LOWORD(wParam) restores the toolbar, HIWORD(wParam) marks a mouse selection.
    RECORD_START = WM_APP + 3,
    SHOW_TOOLBAR = WM_APP + 4, // Posted by another instance or the tray.
    PLACE_FOLDER = WM_APP + 5, // Posted by the UI thread's folder picker hook.
    RECORD_READY = WM_APP + 6, // Worker to UI, posted with GetTickCount() in wParam.
    QUIT_FOR_UNINSTALL = WM_APP + 7 // Synchronous across instances. TRUE accepts exit.
};

// WM_COMMAND identifiers shared by toolbar buttons, tray menus and hotkeys.
enum { TOGGLE = 1, QUIT, SETTINGS, REGION, FULL_SCREEN, RECORD, RECORD_FULL, USE_CHINESE, USE_ENGLISH, DISCARD_RECORDING, RESET_POSITION };
