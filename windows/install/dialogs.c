#include "dialogs.h"
#include "install.h"
#include "language.h"
#include "resources/resource.h"
#include "settings/settings.h"

static WCHAR launchAfterInstall[MAX_PATH];

// Keep the standalone installer open if copying or registering the EXE fails.
static INT_PTR CALLBACK installProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        WCHAR target[MAX_PATH];
        const WCHAR *error = installTiCap(IsDlgButtonChecked(dlg, IDC_DESKTOP_LINK) == BST_CHECKED,
                                         IsDlgButtonChecked(dlg, IDC_AUTOSTART) == BST_CHECKED, target);
        if (error)
            MessageBoxW(dlg, error, L"TiCap", MB_ICONWARNING);
        else {
            lstrcpyW(launchAfterInstall, target);
            EndDialog(dlg, IDOK);
        }
        return TRUE;
    }
    return installDialog(dlg, msg, wp, lp);
}

// Report the retention choice only when the user explicitly confirms uninstall.
static INT_PTR CALLBACK uninstallProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        SetDlgItemTextW(dlg, IDC_SETUP_TITLE, UI(WIN_UNINSTALL_TITLE));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE1, UI(WIN_UNINSTALL_KEEP_FILES));
        SetDlgItemTextW(dlg, IDC_KEEP_SETTINGS_LABEL, UI(WIN_KEEP_SETTINGS));
        SetDlgItemTextW(dlg, IDC_KEEP_SETTINGS, UI(WIN_KEEP_SETTINGS));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE2, UI(WIN_KEEP_SETTINGS_HINT));
        SetDlgItemTextW(dlg, IDCANCEL, UI(CANCEL));
        SetDlgItemTextW(dlg, IDOK, UI(WIN_UNINSTALL));
        CheckDlgButton(dlg, IDC_KEEP_SETTINGS, BST_CHECKED);
    }
    if (msg == WM_COMMAND && HIWORD(wp) == STN_CLICKED && LOWORD(wp) == IDC_KEEP_SETTINGS_LABEL) {
        SendDlgItemMessageW(dlg, IDC_KEEP_SETTINGS, BM_CLICK, 0, 0);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        BOOL *keep = (BOOL *)GetWindowLongPtrW(dlg, DWLP_USER);
        *keep = IsDlgButtonChecked(dlg, IDC_KEEP_SETTINGS) == BST_CHECKED;
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    return setupDialog(dlg, msg, wp, lp, IDCANCEL);
}

// Save the language after installation. "Not now" applies only to this session.
BOOL offerInstall(HWND owner) {
    INT_PTR result = DialogBoxW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_INSTALL), owner, installProc);
    if (result == IDOK)
        saveLanguage(tcLanguage);
    return result == IDOK;
}

// Return the launch path set only after a successful installation.
const WCHAR *pendingInstallation(void) {
    return launchAfterInstall;
}

// Return IDOK to replace the old copy, IDCANCEL to use it, or -1 if busy.
int confirmUpdate(BOOL running, const WCHAR *version) {
    BOOL capturing = running && (FindWindowW(L"TiCapSelection", L"TiCap") || FindWindowW(L"TiCapRecordBar", L"TiCap"));
    BOOL confirmed = !capturing &&
        DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_UPDATE), NULL, updateProc, (LPARAM)version) == IDOK;
    if (capturing || (confirmed && running && !stopInstalled(NULL))) {
        MessageBoxW(NULL, UI(WIN_BUSY_UPDATE), L"TiCap", MB_ICONWARNING);
        return -1;
    }
    return confirmed ? IDOK : IDCANCEL;
}

// Ask an idle installed copy to exit normally before removing its files.
int confirmUninstall(const WCHAR *target, BOOL running) {
    BOOL keepSettings = TRUE;
    if (DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_UNINSTALL), NULL, uninstallProc,
                        (LPARAM)&keepSettings) != IDOK)
        return 0;
    if (running && !stopInstalled(NULL)) {
        MessageBoxW(NULL, UI(WIN_BUSY_UNINSTALL), L"TiCap", MB_ICONWARNING);
        return 1;
    }
    if (!uninstallTiCap(target)) {
        MessageBoxW(NULL, UI(WIN_UNINSTALL_FAILED), L"TiCap", MB_ICONWARNING);
        return 1;
    }
    if (!keepSettings) {
        LSTATUS status = RegDeleteKeyW(HKEY_CURRENT_USER, settingsKey);
        if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND)
            MessageBoxW(NULL, UI(WIN_SETTINGS_REMOVAL_FAILED), L"TiCap", MB_ICONWARNING);
    }
    return 0;
}
