#include "dialogs.h"
#include "install.h"
#include "app_messages.h"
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
        if (useEnglish) {
            SetDlgItemTextW(dlg, IDC_SETUP_TITLE, L"Uninstall TiCap?");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE1, L"Screenshots and recordings will be kept.");
            SetDlgItemTextW(dlg, IDC_KEEP_SETTINGS_LABEL, L"Keep personal settings");
            SetDlgItemTextW(dlg, IDC_KEEP_SETTINGS, L"Keep personal settings");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE2, L"Includes hotkeys, language and recording folder.");
            SetDlgItemTextW(dlg, IDCANCEL, L"Cancel");
            SetDlgItemTextW(dlg, IDOK, L"Uninstall");
        }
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
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"English", REG_DWORD, &useEnglish, sizeof(useEnglish));
    return result == IDOK;
}

// Return the launch path set only after a successful installation.
const WCHAR *pendingInstallation(void) {
    return launchAfterInstall;
}

// Use the existing shutdown request so earlier builds can refuse while capturing.
static BOOL stopInstalled(void) {
    HWND hwnd = FindWindowW(L"TiCap", L"TiCap");
    DWORD pid = 0;
    DWORD_PTR accepted = 0;
    if (hwnd) GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
    BOOL stopped = process &&
        SendMessageTimeoutW(hwnd, QUIT_FOR_UNINSTALL, 0, 0, SMTO_ABORTIFHUNG, 3000, &accepted) &&
        accepted && WaitForSingleObject(process, 5000) == WAIT_OBJECT_0;
    if (process) CloseHandle(process);
    return stopped;
}

// Return IDOK to replace the old copy, IDCANCEL to use it, or -1 if busy.
int confirmUpdate(BOOL running, const WCHAR *version) {
    BOOL capturing = running && (FindWindowW(L"TiCapSelection", L"TiCap") || FindWindowW(L"TiCapRecordBar", L"TiCap"));
    BOOL confirmed = !capturing &&
        DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_UPDATE), NULL, updateProc, (LPARAM)version) == IDOK;
    if (capturing || (confirmed && running && !stopInstalled())) {
        MessageBoxW(NULL, UI("请先完成截图或录屏并关闭设置窗口，再重新打开新版 TiCap。",
                              "Finish any capture and close Settings, then open the new TiCap again."),
                    L"TiCap", MB_ICONWARNING);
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
    if (running && !stopInstalled()) {
        MessageBoxW(NULL, UI("请先完成截图或录屏，关闭设置窗口并从托盘退出 TiCap 后再卸载。",
                              "Finish any capture, close Settings and quit TiCap from the tray before uninstalling."),
                    L"TiCap", MB_ICONWARNING);
        return 1;
    }
    if (!uninstallTiCap(target)) {
        MessageBoxW(NULL, UI("无法卸载 TiCap，请检查安装目录和文件权限后重试。",
                              "Could not uninstall TiCap. Check the installation folder and file permissions, then try again."),
                    L"TiCap", MB_ICONWARNING);
        return 1;
    }
    if (!keepSettings) {
        LSTATUS status = RegDeleteKeyW(HKEY_CURRENT_USER, settingsKey);
        if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND)
            MessageBoxW(NULL, UI("TiCap 已卸载，但无法删除个人设置。",
                                  "TiCap was uninstalled, but personal settings could not be removed."),
                        L"TiCap", MB_ICONWARNING);
    }
    return 0;
}
