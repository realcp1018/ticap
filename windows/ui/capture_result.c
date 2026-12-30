#include "capture_result.h"
#include <shellapi.h>
#include <shlobj.h>
#include "tray.h"
#include "toolbar_style.h"
#include "language.h"
#include "capture/selection.h"

static HWND notice;
static HFONT noticeFont;
static DWORD noticeStart;
static BYTE noticeOpacity;

// Paint a check mark and fade the notification without blocking input.
static LRESULT CALLBACK noticeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TIMER) {
        DWORD elapsed = GetTickCount() - noticeStart;
        if (elapsed >= wp) {
            DestroyWindow(hwnd);
        } else {
            DWORD fade = min(elapsed, (DWORD)wp - elapsed);
            noticeOpacity = (BYTE)(240 * min(fade, 120) / 120);
            redrawBar(hwnd);
            SetTimer(hwnd, wp, fade > 120 ? (UINT)wp - elapsed - 120 : 16, NULL);
        }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        HDC dc = CreateCompatibleDC(target);
        HBITMAP bitmap = CreateCompatibleBitmap(target, r.right, r.bottom);
        SelectObject(dc, bitmap);
        int u = r.bottom / 8;
        SetDCBrushColor(dc, barColor(BAR_NAVY));
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        HPEN pen = CreatePen(PS_SOLID, max(2, u / 2), barColor(BAR_MINT));
        HPEN old = SelectObject(dc, pen);
        POINT check[] = {{3*u, 4*u}, {4*u, 5*u}, {6*u, 3*u}};
        Polyline(dc, check, ARRAYSIZE(check));
        SelectObject(dc, old);
        DeleteObject(pen);
        WCHAR text[96];
        GetWindowTextW(hwnd, text, ARRAYSIZE(text));
        SelectObject(dc, noticeFont);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, barColor(BAR_TEXT));
        RECT label = {8 * u, 0, r.right, r.bottom};
        DrawTextW(dc, text, -1, &label, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        compositeBar(dc, hwnd, NULL, r, r.bottom / 5.0, 0, noticeOpacity);
        DeleteDC(dc);
        DeleteObject(bitmap);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_DESTROY) {
        DeleteObject(noticeFont);
        notice = NULL;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Remove the previous completion message before taking a new snapshot.
void dismissCaptureNotice(void) {
    if (notice)
        DestroyWindow(notice);
}

void showCaptureSuccess(RECT area, const WCHAR *message, UINT duration) {
    dismissCaptureNotice();
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(captureMonitor(area), &info))
        return;
    RECT screen = info.rcMonitor;
    WNDCLASSW wc = {.lpfnWndProc = noticeProc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"TiCapNotice"};
    RegisterClassW(&wc);
    notice = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        wc.lpszClassName, message, WS_POPUP, screen.left, screen.top, 1, 1, NULL, NULL, wc.hInstance, NULL);
    if (!notice)
        return;
    HDC dc = GetDC(notice);
    UINT (WINAPI *windowDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    int dpi = windowDpi ? (int)windowDpi(notice) : GetDeviceCaps(dc, LOGPIXELSY);
    noticeFont = CreateFontW(-MulDiv(14, dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT old = SelectObject(dc, noticeFont);
    SIZE size;
    GetTextExtentPoint32W(dc, message, lstrlenW(message), &size);
    SelectObject(dc, old);
    ReleaseDC(notice, dc);
    int u = MulDiv(5, dpi, 96), w = size.cx + 11 * u, h = 8 * u;
    noticeOpacity = 0;
    SetWindowPos(notice, HWND_TOPMOST, (screen.left + screen.right - w) / 2, screen.top + MulDiv(48, dpi, 96),
                 w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    noticeStart = GetTickCount();
    if (!SetTimer(notice, duration, 16, NULL))
        DestroyWindow(notice);
}

// Transfer clipboard data to Windows, allowing a busy clipboard to clear.
BOOL publishClipboard(HWND window, UINT format, HANDLE data) {
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(window)) {
            BOOL ok = EmptyClipboard() && SetClipboardData(format, data);
            CloseClipboard();
            return ok;
        }
        Sleep(10);
    }
    return FALSE;
}

// Put a double-null-terminated file list on the clipboard without reading the MP4.
static BOOL copyRecording(HWND hwnd, const WCHAR *path) {
    SIZE_T bytes = (lstrlenW(path) + 1) * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GHND, sizeof(DROPFILES) + bytes + sizeof(WCHAR));
    if (!data)
        return FALSE;
    DROPFILES *drop = GlobalLock(data);
    if (drop) {
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        CopyMemory(drop + 1, path, bytes);
        GlobalUnlock(data);
        if (publishClipboard(hwnd, CF_HDROP, data))
            return TRUE;
    }
    GlobalFree(data);
    return FALSE;
}

// Publish a completed file only after the recording worker has closed it.
void showRecordingResult(HWND hwnd, RECT area, const WCHAR *path, HRESULT result, BOOL displayChanged, BOOL copyVideo) {
    if (result == S_FALSE) {
        if (displayChanged)
            MessageBoxW(hwnd, UI("显示器布局已更改，录屏已取消。", "Display layout changed. Recording canceled."), L"TiCap", MB_ICONINFORMATION);
    } else if (result == HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE)) {
        MessageBoxW(hwnd, UI("保存路径过长，请选择其他目录。", "Path too long. Choose another recording folder."), L"TiCap", MB_ICONWARNING);
    } else if (FAILED(result)) {
        WCHAR message[160];
        wsprintfW(message, UI("录屏失败 (0x%08X)。请检查选区大小、系统媒体组件和视频目录写入权限。", "Recording failed (0x%08X). Check the region size, media components and write access to the recording folder."), (UINT)result);
        MessageBoxW(hwnd, message, L"TiCap", MB_ICONWARNING);
    } else if (copyVideo && !copyRecording(hwnd, path)) {
        notifyCopyFailure(path, displayChanged);
    } else if (displayChanged) {
        showCaptureSuccess(area, UI("显示器布局已更改，录屏已停止并保存", "Display layout changed. Recording stopped and saved."), 3000);
    } else {
        showCaptureSuccess(area, copyVideo ? UI("录屏已保存并复制到剪贴板", "Recording saved and copied to clipboard")
                                               : UI("录屏已保存到本地", "Recording saved locally"), 2000);
    }
}
