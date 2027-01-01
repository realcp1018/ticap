#include "dialogs.h"
#include "language.h"
#include "resources/resource.h"
#include "ui/dialog_controls.h"
#include "ticap_version.h"
#include <strsafe.h>

// Direct standalone downloads to the matching MSI without replacing its files.
void showMsiNotice(const WCHAR *version) {
    WCHAR message[256];
    const WCHAR *text = UI(WIN_MSI_NOTICE);
    if (version && SUCCEEDED(StringCchPrintfW(message, ARRAYSIZE(message),
            UI(WIN_MSI_UPDATE_NOTICE), version, L"" TICAP_VERSION)))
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
        SetDlgItemTextW(dlg, IDC_SETUP_TITLE, UI(WIN_INSTALL_TITLE));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE1, UI(WIN_INSTALL_START_HINT));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE2, UI(WIN_INSTALL_DELETE_HINT));
        SetDlgItemTextW(dlg, IDC_DESKTOP_LINK_LABEL, UI(WIN_DESKTOP_SHORTCUT));
        SetDlgItemTextW(dlg, IDC_DESKTOP_LINK, UI(WIN_DESKTOP_SHORTCUT));
        SetDlgItemTextW(dlg, IDC_SIGN_IN_LABEL, UI(WIN_LAUNCH_AT_SIGN_IN));
        SetDlgItemTextW(dlg, IDC_AUTOSTART, UI(WIN_LAUNCH_AT_SIGN_IN));
        if (GetDlgItem(dlg, IDC_LAUNCH)) {
            SetDlgItemTextW(dlg, IDC_LAUNCH_LABEL, UI(WIN_LAUNCH_AFTER_INSTALL));
            SetDlgItemTextW(dlg, IDC_LAUNCH, UI(WIN_LAUNCH_AFTER_INSTALL));
        }
        SetDlgItemTextW(dlg, IDCANCEL, UI(WIN_SKIP_INSTALL));
        SetDlgItemTextW(dlg, IDOK, UI(WIN_INSTALL));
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
        SetDlgItemTextW(dlg, IDC_SETUP_TITLE, UI(WIN_UPDATE_AVAILABLE));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE1, UI(WIN_CURRENT_VERSION));
        SetDlgItemTextW(dlg, IDC_SETUP_LINE2, UI(WIN_NEW_VERSION));
        SetDlgItemTextW(dlg, IDC_UPDATE_NOTICE, UI(WIN_UPDATE_KEEP_SETTINGS));
        SetDlgItemTextW(dlg, IDCANCEL, UI(WIN_SKIP_UPDATE));
        SetDlgItemTextW(dlg, IDOK, UI(WIN_UPDATE_NOW));
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    return setupDialog(dlg, msg, wp, lp, IDOK);
}
