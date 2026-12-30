#include <windows.h>
#include "app_messages.h"
#include "language.h"
#include "capture/mp4_writer.h"
#include "capture/recording_session.h"
#include "capture/selection.h"
#include "install/dialogs.h"
#include "install/install.h"
#include "settings/hotkeys.h"
#include "settings/settings.h"
#include "ui/toolbar.h"
#include "ui/tray.h"

DWORD useEnglish;
static BOOL installed, msi;

// Route notifications, dragging and button interactions on the UI thread.
static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_DISPLAYCHANGE:
        checkRecordingDisplays(hwnd);
        return toolbarProc(hwnd, msg, wp, lp);
    case WM_HOTKEY:
        return handleHotkey(hwnd, wp);
    case WM_RBUTTONUP:
        showMenu(hwnd, FALSE, recordingActive());
        return 0;
    case PLACE_FOLDER:
        placeFolder();
        return 0;
    case SHOW_TOOLBAR:
        if (!recordingActive() && !desktopSelectionActive() && !IsWindowVisible(hwnd))
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        return 0;
    case QUIT_FOR_UNINSTALL:
        if (!(wp ? msi : installed) || recordingActive() || desktopSelectionActive() || settingsWindow() || !IsWindowEnabled(hwnd))
            return FALSE;
        return DestroyWindow(hwnd);
    case TRAY_MESSAGE: {
        HWND dialog = settingsWindow();
        if (!recordingActive() && dialog && !IsWindowEnabled(dialog)) {
            SetForegroundWindow(GetLastActivePopup(dialog));
            return 0;
        }
        if (lp == WM_RBUTTONUP)
            showMenu(hwnd, TRUE, recordingActive());
        else if (lp == WM_LBUTTONUP) {
            if (recordingActive())
                revealRecordBar();
            else
                SendMessageW(hwnd, SHOW_TOOLBAR, 0, 0);
        }
        return 0;
    }
    case RECORD_START:
    case RECORD_READY:
    case RECORD_DONE:
        handleRecordingMessage(hwnd, msg, wp, lp);
        return 0;
    case WM_COMMAND:
        if (recordingActive()) {
            if (LOWORD(wp) == RECORD || LOWORD(wp) == QUIT || LOWORD(wp) == DISCARD_RECORDING)
                stopRecording(LOWORD(wp));
            return 0;
        }
        if (LOWORD(wp) == REGION || LOWORD(wp) == FULL_SCREEN)
            selectDesktop(hwnd, LOWORD(wp) == FULL_SCREEN, FALSE);
        else if (LOWORD(wp) == RECORD || LOWORD(wp) == RECORD_FULL)
            selectDesktop(hwnd, LOWORD(wp) == RECORD_FULL, TRUE);
        else if (LOWORD(wp) == TOGGLE)
            ShowWindow(hwnd, IsWindowVisible(hwnd) ? SW_HIDE : SW_SHOWNOACTIVATE);
        else if (LOWORD(wp) == RESET_POSITION)
            resetToolbarPosition(hwnd);
        else if (LOWORD(wp) == USE_CHINESE || LOWORD(wp) == USE_ENGLISH) {
            DWORD next = LOWORD(wp) == USE_ENGLISH;
            if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"English", REG_DWORD,
                                &next, sizeof(next)) == ERROR_SUCCESS) {
                useEnglish = next;
                refreshTrayTip(recordingActive());
                refreshToolbarTips(hwnd);
            } else {
                MessageBoxW(hwnd, UI("无法保存语言设置。", "Could not save the language setting."), L"TiCap", MB_ICONWARNING);
            }
        } else if (LOWORD(wp) == SETTINGS) {
            showSettings();
        } else if (LOWORD(wp) == QUIT)
            DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp)
            endRecordingSession();
        return 0;
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        if (settingsWindow())
            DestroyWindow(settingsWindow());
        unregisterHotkeys(hwnd);
        removeTray();
        PostQuitMessage(0);
        return 0;
    default:
        restoreTray(msg);
        return toolbarProc(hwnd, msg, wp, lp);
    }
}

// Start the tray and toolbar without a background worker or polling loop.
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR args, int show) {
    (void)previous;
    (void)show;
    BOOL trayOnly = lstrcmpW(args, L"--tray") == 0;
    HANDLE singleton = CreateMutexW(NULL, FALSE, L"Local\\TiCap.SingleInstance");
    if (!singleton)
        return 1;
    BOOL running = GetLastError() == ERROR_ALREADY_EXISTS;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *setContext)(DPI_AWARENESS_CONTEXT) =
        (BOOL (WINAPI *)(DPI_AWARENESS_CONTEXT))GetProcAddress(user32, "SetProcessDpiAwarenessContext");
    if (!setContext || !setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        SetProcessDPIAware();
    DWORD languageSize = sizeof(useEnglish);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"English", RRF_RT_REG_DWORD,
                     NULL, &useEnglish, &languageSize) != ERROR_SUCCESS)
        useEnglish = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
    WCHAR target[MAX_PATH], msiTarget[MAX_PATH];
    BOOL hasMsi = findMsiInstallation(msiTarget, &msi);
    BOOL found = !msi && findInstallation(target, &installed);
    if (!lstrcmpW(args, L"--uninstall")) {
        int result = installed ? confirmUninstall(target, running) : 1;
        CloseHandle(singleton);
        return result;
    }
    WCHAR version[32];
    if (hasMsi && !msi && !found) {
        BOOL newer = !*args && updateAvailable(msiTarget, version);
        if (newer || !running) {
            if (!trayOnly)
                showMsiNotice(newer ? version : NULL);
            CloseHandle(singleton);
            return 0;
        }
    }
    if (found && !installed && !*args && updateAvailable(target, version)) {
        HANDLE update = CreateMutexW(NULL, FALSE, L"Local\\TiCap.Update");
        if (!update || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (update) CloseHandle(update);
            CloseHandle(singleton);
            return 0;
        }
        int decision = confirmUpdate(running, version);
        if (decision < 0) {
            CloseHandle(singleton);
            CloseHandle(update);
            return 1;
        }
        if (decision == IDOK) {
            int result = launchInstalled(singleton, target, FALSE, version);
            CloseHandle(update);
            return result;
        }
        CloseHandle(update);
    }
    if (running) {
        HWND existing = FindWindowW(L"TiCap", L"TiCap");
        if (existing && !trayOnly)
            PostMessageW(existing, SHOW_TOOLBAR, 0, 0);
        CloseHandle(singleton);
        return 0;
    }
    if (found) {
        if (!installed)
            return launchInstalled(singleton, target, trayOnly, NULL);
    } else if (!msi && !trayOnly && offerInstall(NULL)) {
        return launchInstalled(singleton, pendingInstallation(), FALSE, NULL);
    }
    HWND hwnd = createToolbar(instance, windowProc);
    if (!hwnd || !createTray(hwnd))
        return 1;
    showToolbar(hwnd, trayOnly);
    loadSettings(hwnd, installed || msi);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (processSettingsMessage(&msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    shutdownRecorder();
    if (pendingInstallation()[0])
        return launchInstalled(singleton, pendingInstallation(), FALSE, NULL);
    CloseHandle(singleton);
    return 0;
}
