#define COBJMACROS
#include "settings.h"
#include "hotkeys.h"
#include <shlobj.h>
#include <strsafe.h>
#include "app_messages.h"
#include "language.h"
#include "capture/recording_files.h"
#include "capture/recording_session.h"
#include "capture/selection.h"
#include "install/dialogs.h"
#include "install/install.h"
#include "resources/resource.h"
#include "ui/dialog_controls.h"
#include "ticap_version.h"

static HWND settingsOwner;
static HWND settings;
static HWND shortcutTip;
static HWND hintField;
static BOOL awaitingKey;
static DWORD recordAudio;
static DWORD copyVideo = 1;
static DWORD cleanOnStartup;
static DWORD cleanupDays = 7;
static WCHAR videoFolder[MAX_PATH];
static BOOL installed;

// Center the caption in the rounded body, excluding the pointer below it.
static LRESULT CALLBACK tipControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR height) {
    (void)id;
    if (msg == WM_ERASEBKGND)
        return TRUE;
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT)
        return DefSubclassProc(hwnd, msg, wp, lp);
    PAINTSTRUCT ps;
    HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
    int saved = SaveDC(dc);
    RECT r;
    WCHAR message[512];
    GetClientRect(hwnd, &r);
    GetWindowTextW(hwnd, message, ARRAYSIZE(message));
    SetDCBrushColor(dc, RGB(38, 38, 38));
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    r.bottom = (LONG)height;
    SelectObject(dc, (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0));
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, message, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    RestoreDC(dc, saved);
    if (msg == WM_PAINT)
        EndPaint(hwnd, &ps);
    return 0;
}

// Keep hover hints over their target and leave timed warnings in place on mouse leave.
static void showShortcutTip(HWND field, const WCHAR *message, DWORD_PTR part) {
    if (shortcutTip) {
        KillTimer(settings, 1);
        DestroyWindow(shortcutTip);
        shortcutTip = NULL;
        hintField = NULL;
    }
    if (!message)
        return;
    RECT r;
    GetWindowRect(field, &r);
    if (part == SHORTCUT_ACTION)
        r = shortcutButton(r);
    HFONT font = (HFONT)SendMessageW(field, WM_GETFONT, 0, 0);
    HDC dc = GetDC(field);
    HFONT old = SelectObject(dc, font);
    SIZE size;
    GetTextExtentPoint32W(dc, message, lstrlenW(message), &size);
    SelectObject(dc, old);
    ReleaseDC(field, dc);
    int pad = (r.bottom - r.top) / 6;
    int w = size.cx + 4 * pad, h = size.cy + 2 * pad;
    int point = pad + pad / 3;
    int x = (r.left + r.right - w) / 2;
    if (!part)
        x = min(r.right - w, x);
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (GetMonitorInfoW(MonitorFromWindow(field, MONITOR_DEFAULTTONEAREST), &info))
        x = max(info.rcWork.left, min(x, info.rcWork.right - w));
    int arrow = (r.left + r.right) / 2 - x;
    shortcutTip = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", message,
        WS_POPUP | SS_CENTER | SS_CENTERIMAGE, x, r.top - h - 2 * pad, w, h + point,
        settings, NULL, GetModuleHandleW(NULL), NULL);
    if (!shortcutTip)
        return;
    SetWindowSubclass(shortcutTip, tipControl, 0, h);
    SendMessageW(shortcutTip, WM_SETFONT, (WPARAM)font, FALSE);
    HRGN shape = CreateRoundRectRgn(0, 0, w + 1, h + 1, pad * 2, pad * 2);
    POINT points[] = {{arrow - point, h}, {arrow, h + point}, {arrow + point, h}};
    HRGN tail = CreatePolygonRgn(points, 3, WINDING);
    CombineRgn(shape, shape, tail, RGN_OR);
    DeleteObject(tail);
    if (!SetWindowRgn(shortcutTip, shape, FALSE))
        DeleteObject(shape);
    ShowWindow(shortcutTip, SW_SHOWNOACTIVATE);
    if (part)
        hintField = field;
    else
        SetTimer(settings, 1, 2500, NULL);
}

// Show a temporary warning, or dismiss the current tip.
void shortcutWarning(HWND field, const WCHAR *message) {
    showShortcutTip(field, message, 0);
}

// Commit a single binding only after registration and storage both succeed.
static void applyShortcut(HWND field, WORD key) {
    int index = GetDlgCtrlID(field) - IDC_KEY_SCREENSHOT;
    awaitingKey = FALSE;
    shortcutWarning(NULL, NULL);
    if (changeShortcut(settingsOwner, settings, index, key)) {
        SendMessageW(field, HKM_SETHOTKEY, key, 0);
        InvalidateRect(field, NULL, FALSE);
    }
}

// Move by row, entering paired controls at the left button.
static void navigateSettings(UINT_PTR id, UINT key) {
    static const int rows[][2] = {
        {IDC_KEY_SCREENSHOT, 0}, {IDC_KEY_RECORD, 0}, {IDC_KEY_TOGGLE, 0}, {IDC_DEFAULT_FOLDER, IDC_PICK_FOLDER},
        {IDC_RECORD_AUDIO, 0}, {IDC_COPY_VIDEO, 0}, {IDC_CLEAN_RECORDINGS, IDC_CLEANUP_DAYS},
        {IDC_AUTOSTART, 0}, {IDC_INSTALL_APP, 0}
    };
    const int count = ARRAYSIZE(rows) - (installed ? 1 : 0);
    for (int i = 0; i < count; ++i) {
        if (id != rows[i][0] && id != rows[i][1])
            continue;
        int target;
        if (key == VK_LEFT || key == VK_RIGHT) {
            if (!rows[i][1])
                return;
            target = rows[i][id == rows[i][0]];
        } else {
            int step = key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? -1 : 1;
            int row = i + step;
            if (key == VK_TAB)
                row = (row + count) % count;
            if (row < 0 || row >= count)
                return;
            target = rows[row][0];
        }
        HWND control = GetDlgItem(settings, target);
        if (IsWindowEnabled(control))
            SendMessageW(settings, WM_NEXTDLGCTL, (WPARAM)control, TRUE);
        return;
    }
}

// Reject partial numbers, including non-numeric text pasted into the edit control.
static DWORD retentionDays(HWND dlg) {
    WCHAR text[4];
    int length = GetDlgItemTextW(dlg, IDC_CLEANUP_DAYS, text, ARRAYSIZE(text));
    DWORD value = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] < L'0' || text[i] > L'9')
            return 0;
        value = value * 10 + text[i] - L'0';
    }
    return value;
}

// Commit a complete retention value, restoring the last saved value on failure.
static void saveRetention(HWND dlg) {
    DWORD days = retentionDays(dlg);
    if (days == cleanupDays)
        return;
    BOOL valid = days && days <= 365;
    if (valid && RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"CleanupDays", REG_DWORD,
                                &days, sizeof(days)) == ERROR_SUCCESS) {
        cleanupDays = days;
        return;
    }
    SetDlgItemInt(dlg, IDC_CLEANUP_DAYS, cleanupDays, FALSE);
    shortcutWarning(GetDlgItem(dlg, IDC_CLEANUP_DAYS),
                    valid ? UI(WIN_SAVE_RETENTION_FAILED) : UI(INVALID_RETENTION_DAYS));
}

// Keep native keyboard and button behavior while painting the settings controls.
static LRESULT CALLBACK settingsControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot) {
    BOOL field = id >= IDC_KEY_SCREENSHOT && id <= IDC_KEY_TOGGLE;
    if (msg == WM_GETDLGCODE || msg == WM_KEYDOWN) {
        BOOL arrow = wp >= VK_LEFT && wp <= VK_DOWN;
        BOOL navigate = GetParent(hwnd) == settings && (wp == VK_TAB || (arrow && (!field ||
                        (GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0))));
        if (navigate || (!field && wp == VK_RETURN)) {
            if (msg == WM_GETDLGCODE)
                return DefSubclassProc(hwnd, msg, wp, lp) | DLGC_WANTMESSAGE;
            if (id == IDC_CLEANUP_DAYS && (wp == VK_UP || wp == VK_DOWN)) {
                int days = (int)retentionDays(settings) + (wp == VK_UP ? 1 : -1);
                SetDlgItemInt(settings, IDC_CLEANUP_DAYS, max(1, min(365, days)), FALSE);
                SendMessageW(hwnd, EM_SETSEL, 0, -1);
            } else if (id == IDC_CLEANUP_DAYS && wp == VK_RETURN) {
                saveRetention(settings);
                SendMessageW(hwnd, EM_SETSEL, 0, -1);
            } else if (navigate)
                navigateSettings(id, (UINT)wp);
            else if (!(lp & (1L << 30)))
                SendMessageW(hwnd, BM_CLICK, 0, 0);
            return 0;
        }
    }
    if (id == IDC_CLEANUP_DAYS && msg == WM_CHAR && (wp == VK_RETURN || wp == VK_TAB))
        return 0;
    if (id == IDC_CLEANUP_DAYS)
        return DefSubclassProc(hwnd, msg, wp, lp);
    if (field && msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (field && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_LBUTTONUP ||
                  msg == WM_MOUSEMOVE || msg == WM_MOUSEHOVER)) {
        RECT r;
        GetClientRect(hwnd, &r);
        RECT button = shortcutButton(r);
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        BOOL action = PtInRect(&button, pt);
        int index = (int)id - IDC_KEY_SCREENSHOT;
        TRACKMOUSEEVENT track = {sizeof(track), TME_HOVER | TME_LEAVE, hwnd, 300};
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
            shortcutWarning(NULL, NULL);
            track.dwFlags = TME_CANCEL | TME_HOVER;
            TrackMouseEvent(&track);
            if (!action)
                SetFocus(hwnd);
            else if (msg == WM_LBUTTONDOWN)
                SetCapture(hwnd);
            return 0;
        }
        if (msg == WM_LBUTTONUP) {
            if (GetCapture() == hwnd) {
                ReleaseCapture();
                if (action) {
                    SetFocus(hwnd);
                    WORD next = shortcutKey(index, FALSE) ? 0 : shortcutKey(index, TRUE);
                    applyShortcut(hwnd, next);
                    if (shortcutKey(index, FALSE) == next) {
                        SetFocus(GetDlgItem(settings, IDC_SHORTCUTS_HEADING));
                        TrackMouseEvent(&track);
                    }
                }
            }
            return 0;
        }
        DWORD_PTR part = action ? SHORTCUT_ACTION : SHORTCUT_TEXT;
        if (msg == WM_MOUSEHOVER && !GetCapture() && !shortcutTip && !awaitingKey) {
            WCHAR restore[128], label[84];
            const WCHAR *message = action ? UI(CLEAR_SHORTCUT) : UI(WIN_CHANGE_SHORTCUT);
            if (action && !shortcutKey(index, FALSE)) {
                formatShortcut(shortcutKey(index, TRUE), label);
                StringCchPrintfW(restore, ARRAYSIZE(restore), UI(RESTORE_SHORTCUT), label);
                message = restore;
            }
            showShortcutTip(hwnd, message, part);
        }
        if (msg == WM_MOUSEMOVE && hot != part) {
            if (hintField == hwnd)
                shortcutWarning(NULL, NULL);
            TrackMouseEvent(&track);
            SetWindowSubclass(hwnd, settingsControl, id, part);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    if (msg == WM_MOUSELEAVE && hintField == hwnd)
        shortcutWarning(NULL, NULL);
    if (field && (msg == WM_SETFOCUS || msg == WM_KILLFOCUS)) {
        // Receive foreground key presses even when Windows routes the shortcut to another app.
        RAWINPUTDEVICE keyboard = {1, 6, msg == WM_SETFOCUS ? 0 : RIDEV_REMOVE, msg == WM_SETFOCUS ? hwnd : NULL};
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
    }
    if (field && msg == WM_INPUT && awaitingKey && GetFocus() == hwnd) {
        RAWINPUT input;
        UINT bytes = sizeof(input);
        if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &input, &bytes, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            input.header.dwType == RIM_TYPEKEYBOARD && !(input.data.keyboard.Flags & RI_KEY_BREAK)) {
            UINT vk = input.data.keyboard.VKey;
            if (vk != VK_CONTROL && vk != VK_MENU && vk != VK_SHIFT && vk != 255)
                SendMessageW(hwnd, WM_KEYDOWN, vk, 1);
        }
    }
    if (field && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)) {
        if (lp & (1L << 30))
            return 0;
        awaitingKey = FALSE;
        if (wp == VK_LWIN || wp == VK_RWIN || GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) {
            shortcutWarning(hwnd, UI(WIN_UNSUPPORTED_WIN_KEY));
            return 0;
        }
        BYTE flags = 0;
        if (GetKeyState(VK_CONTROL) < 0) flags |= HOTKEYF_CONTROL;
        if (GetKeyState(VK_MENU) < 0) flags |= HOTKEYF_ALT;
        if (GetKeyState(VK_SHIFT) < 0) flags |= HOTKEYF_SHIFT;
        if (flags == (HOTKEYF_CONTROL | HOTKEYF_ALT | HOTKEYF_SHIFT)) {
            shortcutWarning(hwnd, UI(WIN_TOO_MANY_KEYS));
            return 0;
        }
        if (wp == VK_CONTROL || wp == VK_MENU || wp == VK_SHIFT) {
            awaitingKey = TRUE;
            shortcutWarning(hwnd, NULL);
            return 0;
        }
        WORD key = MAKEWORD(wp, flags);
        if (wp == VK_BACK && !flags)
            key = 0;
        else if (!validShortcut(key)) {
            shortcutWarning(hwnd, UI(WIN_START_WITH_MODIFIER));
            return 0;
        }
        applyShortcut(hwnd, key);
        return 0;
    }
    if (field && (msg == WM_KEYUP || msg == WM_SYSKEYUP) && awaitingKey &&
        GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
        awaitingKey = FALSE;
        shortcutWarning(hwnd, UI(WIN_HOLD_MODIFIER));
    }
    if (field && (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR || msg == WM_SYSCHAR))
        return 0;
    if (field && msg == WM_KILLFOCUS) {
        awaitingKey = FALSE;
        shortcutWarning(hwnd, NULL);
    }
    return handleDialogControl(hwnd, msg, wp, lp, id, hot, settingsControl);
}

static RECT folderBounds;
static HWND folderWindow;
static POINT folderCursor;

// Remember the folder picker only until this process exits.
static LRESULT CALLBACK folderHook(int code, WPARAM wp, LPARAM lp) {
    if (code < 0)
        return CallNextHookEx(NULL, code, wp, lp);
    const CWPRETSTRUCT *msg = (const CWPRETSTRUCT *)lp;
    HWND dialog = msg->hwnd;
    if (msg->message == WM_DESTROY && dialog == folderWindow && !IsIconic(dialog) && !IsZoomed(dialog))
        GetWindowRect(dialog, &folderBounds);
    if (msg->message == WM_WINDOWPOSCHANGED && !folderWindow &&
        (((WINDOWPOS *)msg->lParam)->flags & SWP_SHOWWINDOW) &&
        GetWindow(dialog, GW_OWNER) == settings && GetClassLongPtrW(dialog, GCW_ATOM) == 32770) {
        folderWindow = dialog;
        PostMessageW(settingsOwner, PLACE_FOLDER, 0, 0);
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

// Limit the hook to the UI thread while the native picker is open.
static HRESULT showFolderDialog(IFileDialog *dialog, HWND hwnd) {
    folderWindow = NULL;
    GetCursorPos(&folderCursor);
    HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROCRET, folderHook, NULL, GetCurrentThreadId());
    HRESULT result = IFileDialog_Show(dialog, hwnd);
    if (hook)
        UnhookWindowsHookEx(hook);
    folderWindow = NULL;
    return result;
}

// Position the picker after Windows finishes applying its saved layout.
void placeFolder(void) {
    HWND dialog = folderWindow;
    if (!dialog)
        return;
    MONITORINFO info = {.cbSize = sizeof(info)};
    HMONITOR monitor = MonitorFromRect(&folderBounds, MONITOR_DEFAULTTONULL);
    BOOL center = IsRectEmpty(&folderBounds) || !monitor;
    if (center)
        monitor = MonitorFromPoint(folderCursor, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(monitor, &info) && !IsZoomed(dialog)) {
        RECT work = info.rcWork, r = folderBounds;
        if (center) {
            // Moving between monitors can change the dialog's DPI and size.
            if (MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST) != monitor)
                SetWindowPos(dialog, NULL, work.left, work.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            GetWindowRect(dialog, &r);
        }
        int w = min(r.right - r.left, work.right - work.left);
        int h = min(r.bottom - r.top, work.bottom - work.top);
        int x = center ? work.left + (work.right - work.left - w) / 2
                       : max(work.left, min(r.left, work.right - w));
        int y = center ? work.top + (work.bottom - work.top - h) / 2
                       : max(work.top, min(r.top, work.bottom - h));
        SetWindowPos(dialog, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// Publish a folder change only after Windows has saved it.
static void chooseFolder(HWND hwnd, BOOL reset) {
    WCHAR path[MAX_PATH] = L"";
    if (!reset) {
        if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)))
            return;
        BOOL selected = FALSE;
        IFileDialog *dialog;
        if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                       &IID_IFileDialog, (void **)&dialog))) {
            FILEOPENDIALOGOPTIONS options;
            IShellItem *item;
            IFileDialog_SetTitle(dialog, UI(WIN_CHOOSE_FOLDER));
            if (SUCCEEDED(IFileDialog_GetOptions(dialog, &options)) &&
                SUCCEEDED(IFileDialog_SetOptions(dialog, options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_DONTADDTORECENT)) &&
                SUCCEEDED(showFolderDialog(dialog, hwnd)) &&
                SUCCEEDED(IFileDialog_GetResult(dialog, &item))) {
                PWSTR folder;
                if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &folder))) {
                    if (recordingFolderFits(folder)) {
                        lstrcpyW(path, folder);
                        selected = TRUE;
                    } else
                        shortcutWarning(GetDlgItem(hwnd, IDC_PICK_FOLDER),
                            UI(WIN_FOLDER_PATH_TOO_LONG));
                    CoTaskMemFree(folder);
                }
                IShellItem_Release(item);
            }
            IFileDialog_Release(dialog);
        }
        CoUninitialize();
        if (!selected)
            return;
    }
    if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"VideoFolder", REG_SZ,
                        path, (lstrlenW(path) + 1) * sizeof(WCHAR)) != ERROR_SUCCESS) {
        shortcutWarning(GetDlgItem(hwnd, reset ? IDC_DEFAULT_FOLDER : IDC_PICK_FOLDER),
                        UI(WIN_SAVE_FOLDER_FAILED));
        return;
    }
    lstrcpyW(videoFolder, path);
    SetDlgItemTextW(hwnd, IDC_FOLDER_PATH, path[0] ? path : UI(WIN_DEFAULT_FOLDER));
}

// Update the open dialog without resetting hotkeys or the retention field.
void refreshSettingsLanguage(void) {
    if (!settings)
        return;
    shortcutWarning(NULL, NULL);
    WCHAR title[128];
    StringCchPrintfW(title, ARRAYSIZE(title), L"TiCap " TICAP_VERSION L" · %s", UI(SETTINGS));
    SetWindowTextW(settings, title);
    SetDlgItemTextW(settings, IDC_SCREENSHOT_LABEL, UI(SCREENSHOT));
    SetDlgItemTextW(settings, IDC_TOGGLE_LABEL, UI(TOGGLE_TOOLBAR));
    SetDlgItemTextW(settings, IDC_RECORD_LABEL, UI(RECORD));
    SetDlgItemTextW(settings, IDC_SHORTCUTS_HEADING, UI(WIN_KEYBOARD_SHORTCUTS));
    SetDlgItemTextW(settings, IDC_RECORDING_HEADING, UI(WIN_RECORDING));
    SetDlgItemTextW(settings, IDC_GENERAL_HEADING, UI(WIN_GENERAL));
    SetDlgItemTextW(settings, IDC_FOLDER_LABEL, UI(WIN_SAVE_FOLDER));
    SetDlgItemTextW(settings, IDC_AUDIO_LABEL, UI(RECORD_AUDIO));
    SetDlgItemTextW(settings, IDC_RECORD_AUDIO, UI(RECORD_AUDIO));
    SetDlgItemTextW(settings, IDC_COPY_LABEL, UI(WIN_COPY_RECORDING));
    SetDlgItemTextW(settings, IDC_AUTOSTART_LABEL, UI(WIN_LAUNCH_AT_SIGN_IN));
    SetDlgItemTextW(settings, IDC_COPY_VIDEO, UI(WIN_COPY_RECORDING));
    SetDlgItemTextW(settings, IDC_AUTOSTART, UI(WIN_LAUNCH_AT_SIGN_IN));
    SetDlgItemTextW(settings, IDC_INSTALL_LABEL, UI(WIN_ADD_TO_START));
    SetDlgItemTextW(settings, IDC_INSTALL_APP, UI(WIN_INSTALL_APP));
    SetDlgItemTextW(settings, IDC_RETENTION_PREFIX, UI(WIN_RETENTION_PREFIX));
    SetDlgItemTextW(settings, IDC_RETENTION_SUFFIX, UI(WIN_RETENTION_SUFFIX));
    SetDlgItemTextW(settings, IDC_CLEAN_RECORDINGS, UI(WIN_CLEAN_RECORDINGS));
    SetDlgItemTextW(settings, IDC_DEFAULT_FOLDER, UI(RESET));
    SetDlgItemTextW(settings, IDC_PICK_FOLDER, UI(WIN_BROWSE));
    SetDlgItemTextW(settings, IDC_FOLDER_PATH, videoFolder[0] ? videoFolder : UI(WIN_DEFAULT_FOLDER));
    RedrawWindow(settings, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// Edit the bindings in native hotkey controls and keep the dialog open on conflict.
static INT_PTR CALLBACK settingsProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    static HFONT heading;
    if (msg == WM_INITDIALOG) {
        settings = dlg;
        refreshSettingsLanguage();
        LOGFONTW lf;
        GetObjectW((HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0), sizeof(lf), &lf);
        lf.lfWeight = FW_BOLD;
        heading = CreateFontIndirectW(&lf);
        for (int i = IDC_SHORTCUTS_HEADING; i <= IDC_GENERAL_HEADING; ++i)
            SendDlgItemMessageW(dlg, i, WM_SETFONT, (WPARAM)heading, FALSE);
        CheckDlgButton(dlg, IDC_RECORD_AUDIO, recordAudio ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_COPY_VIDEO, copyVideo ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_AUTOSTART, autoStartEnabled() ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_CLEAN_RECORDINGS, cleanOnStartup ? BST_CHECKED : BST_UNCHECKED);
        SendDlgItemMessageW(dlg, IDC_CLEANUP_DAYS, EM_SETLIMITTEXT, 3, 0);
        SetDlgItemInt(dlg, IDC_CLEANUP_DAYS, cleanupDays, FALSE);
        EnableWindow(GetDlgItem(dlg, IDC_CLEANUP_DAYS), cleanOnStartup);
        if (installed) {
            ShowWindow(GetDlgItem(dlg, IDC_INSTALL_LABEL), SW_HIDE);
            ShowWindow(GetDlgItem(dlg, IDC_INSTALL_APP), SW_HIDE);
            RECT row = {0, 0, 0, 21}, r;
            MapDialogRect(dlg, &row);
            GetWindowRect(dlg, &r);
            SetWindowPos(dlg, NULL, 0, 0, r.right - r.left, r.bottom - r.top - row.bottom,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        for (int i = IDC_DEFAULT_FOLDER; i <= IDC_INSTALL_APP; ++i)
            SetWindowSubclass(GetDlgItem(dlg, i), settingsControl, i, 0);
        for (int i = 0; i < KEY_COUNT; ++i) {
            HWND field = GetDlgItem(dlg, IDC_KEY_SCREENSHOT + i);
            SetWindowLongW(field, GWL_EXSTYLE, GetWindowLongW(field, GWL_EXSTYLE) & ~WS_EX_CLIENTEDGE);
            SetWindowPos(field, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            SendMessageW(field, HKM_SETHOTKEY, shortcutKey(i, FALSE), 0);
            SetWindowSubclass(field, settingsControl, IDC_KEY_SCREENSHOT + i, 0);
        }
        SetFocus(GetDlgItem(dlg, IDC_SHORTCUTS_HEADING));
        return FALSE;
    }
    if (msg == WM_DRAWITEM) {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        DWORD_PTR hot;
        if (item->CtlType == ODT_BUTTON && GetWindowSubclass(item->hwndItem, settingsControl, item->CtlID, &hot)) {
            SendMessageW(item->hwndItem, WM_PRINTCLIENT, (WPARAM)item->hDC, PRF_CLIENT);
            return TRUE;
        }
    }
    if ((msg == WM_TIMER && wp == 1) || msg == WM_WINDOWPOSCHANGING || msg == WM_DESTROY) {
        shortcutWarning(NULL, NULL);
        if (msg == WM_DESTROY) {
            DeleteObject(heading);
            settings = NULL;
        }
    }
    if ((msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORSTATIC) && (HWND)lp == GetDlgItem(dlg, IDC_CLEANUP_DAYS)) {
        BOOL enabled = IsWindowEnabled((HWND)lp);
        COLORREF bg = enabled ? RGB(237, 240, 245) : RGB(245, 246, 248);
        SetTextColor((HDC)wp, enabled ? textColor : mutedColor);
        SetBkColor((HDC)wp, bg);
        SetDCBrushColor((HDC)wp, bg);
        return (INT_PTR)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_CTLCOLORSTATIC) {
        int id = GetDlgCtrlID((HWND)lp);
        SetTextColor((HDC)wp, id == IDC_FOLDER_PATH ? mutedColor : textColor);
        SetBkMode((HDC)wp, TRANSPARENT);
        if (id >= IDC_SHORTCUTS_HEADING && id <= IDC_GENERAL_HEADING) {
            SetDCBrushColor((HDC)wp, footerColor);
            return (INT_PTR)GetStockObject(DC_BRUSH);
        }
        return (INT_PTR)GetStockObject(WHITE_BRUSH);
    }
    if (msg == WM_ERASEBKGND) {
        HDC dc = (HDC)wp;
        int saved = SaveDC(dc);
        RECT r;
        GetClientRect(dlg, &r);
        SetDCBrushColor(dc, footerColor);
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        SetDCPenColor(dc, RGB(222, 226, 232));
        RECT groups[] = {{12,20,248,83}, {12,103,248,202}, {12,222,248,installed ? 245 : 266}};
        for (int i = 0; i < ARRAYSIZE(groups); ++i) {
            RECT card = groups[i];
            MapDialogRect(dlg, &card);
            RoundRect(dc, card.left, card.top, card.right, card.bottom, r.right / 32, r.right / 32);
        }
        SetDCPenColor(dc, RGB(235, 237, 241));
        int lines[] = {41, 62, 133, 156, 179, 245};
        for (int i = 0; i < ARRAYSIZE(lines); ++i) {
            if (installed && lines[i] == 245)
                continue;
            RECT line = {22, lines[i], 238, lines[i]};
            MapDialogRect(dlg, &line);
            MoveToEx(dc, line.left, line.top, NULL);
            LineTo(dc, line.right, line.top);
        }
        RECT box = {67, 184, 89, 197};
        MapDialogRect(dlg, &box);
        HWND edit = GetDlgItem(dlg, IDC_CLEANUP_DAYS);
        BOOL enabled = IsWindowEnabled(edit);
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, enabled ? RGB(237, 240, 245) : RGB(245, 246, 248));
        SetDCPenColor(dc, GetFocus() == edit ? accentColor : enabled ? RGB(176, 187, 202) : RGB(222, 226, 232));
        RoundRect(dc, box.left, box.top, box.right, box.bottom, r.right / 60, r.right / 60);
        RestoreDC(dc, saved);
        return TRUE;
    }
    int id = msg == WM_COMMAND && HIWORD(wp) == BN_CLICKED ? LOWORD(wp) : 0;
    DWORD *value = NULL;
    const WCHAR *name = NULL;
    switch (id) {
    case IDC_RECORD_AUDIO: value = &recordAudio; name = L"RecordAudio"; break;
    case IDC_COPY_VIDEO: value = &copyVideo; name = L"CopyVideo"; break;
    case IDC_CLEAN_RECORDINGS: value = &cleanOnStartup; name = L"CleanOnStartup"; break;
    }
    if (value) {
        DWORD next = IsDlgButtonChecked(dlg, id) == BST_CHECKED;
        if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, name, REG_DWORD, &next, sizeof(next)) != ERROR_SUCCESS) {
            CheckDlgButton(dlg, id, *value ? BST_CHECKED : BST_UNCHECKED);
            shortcutWarning(GetDlgItem(dlg, id), UI(WIN_SAVE_SETTING_FAILED));
            return TRUE;
        }
        *value = next;
        if (id == IDC_CLEAN_RECORDINGS) {
            EnableWindow(GetDlgItem(dlg, IDC_CLEANUP_DAYS), next);
            InvalidateRect(dlg, NULL, TRUE);
        }
        return TRUE;
    }
    if (id == IDC_AUTOSTART) {
        if (!setAutoStart(IsDlgButtonChecked(dlg, IDC_AUTOSTART) == BST_CHECKED, NULL))
            MessageBoxW(dlg, UI(WIN_STARTUP_FAILED), L"TiCap", MB_ICONWARNING);
        CheckDlgButton(dlg, IDC_AUTOSTART, autoStartEnabled() ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }
    if (id == IDC_INSTALL_APP && !installed) {
        if (recordingActive() || desktopSelectionActive()) {
            shortcutWarning(GetDlgItem(dlg, IDC_INSTALL_APP), UI(WIN_FINISH_CAPTURE));
            return TRUE;
        }
        EnableWindow(settingsOwner, FALSE);
        BOOL done = offerInstall(dlg);
        EnableWindow(settingsOwner, TRUE);
        if (done)
            PostMessageW(settingsOwner, WM_COMMAND, QUIT, 0);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_CLEANUP_DAYS) {
        if (HIWORD(wp) == EN_CHANGE)
            shortcutWarning(NULL, NULL);
        if (HIWORD(wp) == EN_KILLFOCUS)
            saveRetention(dlg);
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
            RECT box = {67, 184, 89, 197};
            MapDialogRect(dlg, &box);
            InvalidateRect(dlg, &box, TRUE);
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDC_PICK_FOLDER || LOWORD(wp) == IDC_DEFAULT_FOLDER)) {
        if (LOWORD(wp) == IDC_PICK_FOLDER)
            UpdateWindow(GetDlgItem(dlg, IDC_PICK_FOLDER));
        chooseFolder(dlg, LOWORD(wp) == IDC_DEFAULT_FOLDER);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK)
        return TRUE;
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        if (GetFocus() == GetDlgItem(dlg, IDC_CLEANUP_DAYS))
            SetFocus(dlg);
        DestroyWindow(dlg);
        return TRUE;
    }
    return FALSE;
}

// Load preferences in startup order and schedule optional recording cleanup.
void loadSettings(HWND hwnd, BOOL isInstalled) {
    settingsOwner = hwnd;
    installed = isInstalled;
    DWORD bytes = sizeof(videoFolder);
    RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"VideoFolder", RRF_RT_REG_SZ | RRF_ZEROONFAILURE,
                 NULL, videoFolder, &bytes);
    bytes = sizeof(recordAudio);
    RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"RecordAudio", RRF_RT_REG_DWORD | RRF_ZEROONFAILURE,
                 NULL, &recordAudio, &bytes);
    bytes = sizeof(copyVideo);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"CopyVideo", RRF_RT_REG_DWORD,
                     NULL, &copyVideo, &bytes) != ERROR_SUCCESS)
        copyVideo = 1;
    loadHotkeys(hwnd);
    bytes = sizeof(cleanupDays);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"CleanupDays", RRF_RT_REG_DWORD,
                     NULL, &cleanupDays, &bytes) != ERROR_SUCCESS || !cleanupDays || cleanupDays > 365)
        cleanupDays = 7;
    bytes = sizeof(cleanOnStartup);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"CleanOnStartup", RRF_RT_REG_DWORD,
                     NULL, &cleanOnStartup, &bytes) == ERROR_SUCCESS && cleanOnStartup == 1)
        cleanRecordings(videoFolder, cleanupDays);
}

// Bring the existing modeless dialog forward or create it on demand.
void showSettings(void) {
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_HOTKEY_CLASS};
    InitCommonControlsEx(&controls);
    if (!settings)
        CreateDialogW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_SETTINGS), NULL, settingsProc);
    if (settings) {
        ShowWindow(settings, SW_SHOW);
        SetForegroundWindow(settings);
    }
}

// Return the active settings dialog, including when a modal picker disables it.
HWND settingsWindow(void) {
    return settings;
}

// Keep keyboard navigation inside the modeless dialog.
BOOL processSettingsMessage(MSG *message) {
    if (settings && message->message == WM_KEYDOWN && message->hwnd == GetDlgItem(settings, IDC_SHORTCUTS_HEADING) &&
        (message->wParam == VK_TAB || message->wParam == VK_DOWN)) {
        int first = message->wParam == VK_TAB && GetKeyState(VK_SHIFT) < 0
            ? (installed ? IDC_AUTOSTART : IDC_INSTALL_APP) : IDC_KEY_SCREENSHOT;
        SendMessageW(settings, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(settings, first), TRUE);
        return TRUE;
    }
    return settings && IsDialogMessageW(settings, message);
}

// Route global shortcuts to the focused editor or the toolbar.
LRESULT handleHotkey(HWND hwnd, WPARAM key) {
    if (!key || !IsWindowEnabled(hwnd) || desktopSelectionActive())
        return 0;
    UINT command = hotkeyCommand(key);
    if (!recordingActive() && settings && GetActiveWindow() == settings) {
        HWND field = GetFocus();
        int id = GetDlgCtrlID(field);
        if (id >= IDC_KEY_SCREENSHOT && id <= IDC_KEY_TOGGLE && command)
            applyShortcut(field, (WORD)key);
        return 0;
    }
    return command ? SendMessageW(hwnd, WM_COMMAND, command, 0) : 0;
}

// Return the current folder for the next recording.
const WCHAR *recordingFolder(void) {
    return videoFolder;
}

// Each recording starts with the saved sound preference.
BOOL recordAudioEnabled(void) {
    return recordAudio != 0;
}

// Read the copy preference at the time a recording finishes.
BOOL copyVideoEnabled(void) {
    return copyVideo != 0;
}
