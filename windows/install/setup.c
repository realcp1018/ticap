#include "dialogs.h"
#include "language.h"
#include "resources/resource.h"
#include "ui/dialog_controls.h"
#include "ticap_version.h"
#include <strsafe.h>

// Direct standalone downloads to the matching MSI without replacing its files.
void showMsiNotice(const WCHAR *version) {
    WCHAR message[256];
    const WCHAR *text = UI("已通过 MSI 安装 TiCap。请使用 MSI 安装包更新。如需改用 EXE，请先卸载当前版本。",
                           "TiCap is installed via MSI. Use an MSI to update, or uninstall TiCap before switching to EXE.");
    if (version && SUCCEEDED(StringCchPrintfW(message, ARRAYSIZE(message),
            UI("已通过 MSI 安装 TiCap %s。要更新到 %s，请下载对应的 MSI 安装包。",
               "TiCap %s is installed via MSI. To update to %s, download the matching MSI package."),
            version, L"" TICAP_VERSION)))
        text = message;
    MessageBoxW(NULL, text, L"TiCap", MB_ICONINFORMATION);
}

// Share the title, controls and keyboard behavior of the setup dialogs.
INT_PTR setupDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp, int initialFocus) {
    static HFONT title;
    if (msg == WM_INITDIALOG) {
        LOGFONTW lf;
        GetObjectW((HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0), sizeof(lf), &lf);
        lf.lfHeight = MulDiv(lf.lfHeight, 4, 3);
        lf.lfWeight = FW_BOLD;
        title = CreateFontIndirectW(&lf);
        SendDlgItemMessageW(dlg, IDC_SETUP_TITLE, WM_SETFONT, (WPARAM)title, FALSE);
        const int controls[] = {IDC_DESKTOP_LINK, IDC_AUTOSTART, IDC_KEEP_SETTINGS, IDC_LAUNCH, IDCANCEL, IDOK};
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

// Share the initial choices and label clicks between the two installers.
INT_PTR installDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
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
    return setupDialog(dlg, msg, wp, lp, IDOK);
}

// Show both versions before asking the running copy to exit.
INT_PTR CALLBACK updateProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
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
