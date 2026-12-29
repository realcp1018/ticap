#include "dialogs.h"
#include "install.h"
#include "app_messages.h"
#include "language.h"
#include "resources/resource.h"
#include "settings/settings.h"
#include "ui/dialog_controls.h"
#include "ticap_version.h"

static WCHAR launchAfterInstall[MAX_PATH];

// Share the title, controls and keyboard behavior of the setup dialogs.
static INT_PTR setupDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp, int initialFocus) {
    static HFONT title;
    if (msg == WM_INITDIALOG) {
        LOGFONTW lf;
        GetObjectW((HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0), sizeof(lf), &lf);
        lf.lfHeight = MulDiv(lf.lfHeight, 4, 3);
        lf.lfWeight = FW_BOLD;
        title = CreateFontIndirectW(&lf);
        SendDlgItemMessageW(dlg, IDC_SETUP_TITLE, WM_SETFONT, (WPARAM)title, FALSE);
        const int controls[] = {IDC_DESKTOP_LINK, IDC_AUTOSTART, IDC_KEEP_SETTINGS, IDCANCEL, IDOK};
        for (int i = 0; i < ARRAYSIZE(controls); ++i) {
            HWND control = GetDlgItem(dlg, controls[i]);
            if (control)
                SetWindowSubclass(control, setupControl, controls[i], 0);
        }
        SetFocus(GetDlgItem(dlg, initialFocus));
        return FALSE;
    }
    if (msg == WM_ERASEBKGND) {
        HDC dc = (HDC)wp;
        RECT area;
        GetClientRect(dlg, &area);
        FillRect(dc, &area, GetStockObject(WHITE_BRUSH));
        RECT line = {15, 89, 205, 89};
        MapDialogRect(dlg, &line);
        line.bottom++;
        SetDCBrushColor(dc, RGB(235, 237, 241));
        FillRect(dc, &line, GetStockObject(DC_BRUSH));
        return TRUE;
    }
    if (msg == WM_CTLCOLORSTATIC) {
        int id = GetDlgCtrlID((HWND)lp);
        SetTextColor((HDC)wp, id == IDC_SETUP_LINE1 || id == IDC_SETUP_LINE2 ? mutedColor : textColor);
        SetBkMode((HDC)wp, TRANSPARENT);
        return (INT_PTR)GetStockObject(WHITE_BRUSH);
    }
    if (msg == WM_DRAWITEM) {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        SendMessageW(item->hwndItem, WM_PRINTCLIENT, (WPARAM)item->hDC, PRF_CLIENT);
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    if (msg == WM_DESTROY)
        DeleteObject(title);
    return FALSE;
}

// Offer a single per-user install, keeping both optional choices local until confirmation.
static INT_PTR CALLBACK installProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        if (useEnglish) {
            SetDlgItemTextW(dlg, IDC_SETUP_TITLE, L"Install TiCap");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE1, L"Find TiCap in Start or press Win and type TiCap.");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE2, L"After installation you can delete the downloaded file.");
            SetDlgItemTextW(dlg, IDC_DESKTOP_LINK_LABEL, L"Create a desktop shortcut");
            SetDlgItemTextW(dlg, IDC_DESKTOP_LINK, L"Create a desktop shortcut");
            SetDlgItemTextW(dlg, IDC_SIGN_IN_LABEL, L"Launch at sign-in");
            SetDlgItemTextW(dlg, IDC_AUTOSTART, L"Launch at sign-in");
            SetDlgItemTextW(dlg, IDCANCEL, L"Not now");
            SetDlgItemTextW(dlg, IDOK, L"Install");
        }
        CheckDlgButton(dlg, IDC_AUTOSTART, BST_CHECKED);
    }
    if (msg == WM_COMMAND && HIWORD(wp) == STN_CLICKED && (LOWORD(wp) == IDC_DESKTOP_LINK_LABEL || LOWORD(wp) == IDC_SIGN_IN_LABEL)) {
        SendDlgItemMessageW(dlg, LOWORD(wp) == IDC_DESKTOP_LINK_LABEL ? IDC_DESKTOP_LINK : IDC_AUTOSTART, BM_CLICK, 0, 0);
        return TRUE;
    }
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
    return setupDialog(dlg, msg, wp, lp, IDOK);
}

// Show both versions before asking the running copy to exit.
static INT_PTR CALLBACK updateProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetDlgItemTextW(dlg, IDC_CURRENT_VERSION, (const WCHAR *)lp);
        SetDlgItemTextW(dlg, IDC_NEW_VERSION, L"" TICAP_VERSION);
        if (useEnglish) {
            SetDlgItemTextW(dlg, IDC_SETUP_TITLE, L"TiCap update available");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE1, L"Current version");
            SetDlgItemTextW(dlg, IDC_SETUP_LINE2, L"New version");
            SetDlgItemTextW(dlg, IDC_UPDATE_NOTICE, L"All personal settings will be kept.");
            SetDlgItemTextW(dlg, IDCANCEL, L"Not now");
            SetDlgItemTextW(dlg, IDOK, L"Update now");
        }
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    return setupDialog(dlg, msg, wp, lp, IDOK);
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

// Save the setup language on installation and remember a portable choice until then.
BOOL offerInstall(HWND owner) {
    INT_PTR result = DialogBoxW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_INSTALL), owner, installProc);
    if (result == IDCANCEL) {
        DWORD declined = 1;
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"InstallDeclined", REG_DWORD, &declined, sizeof(declined));
    } else if (result == IDOK) {
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"English", REG_DWORD, &useEnglish, sizeof(useEnglish));
        RegDeleteKeyValueW(HKEY_CURRENT_USER, settingsKey, L"InstallDeclined");
    }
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
