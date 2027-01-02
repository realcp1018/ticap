#include "dialog_controls.h"
#include "language.h"
#include "resources/resource.h"

// Use the same key names in the input, restore hint and conflict messages.
int formatShortcut(WORD key, WCHAR label[84]) {
    BYTE flags = HIBYTE(key);
    WCHAR name[64] = L"";
    LONG scan = (LONG)(MapVirtualKeyW(LOBYTE(key), MAPVK_VK_TO_VSC) << 16);
    if (flags & HOTKEYF_EXT) scan |= 1 << 24;
    GetKeyNameTextW(scan, name, ARRAYSIZE(name));
    return wsprintfW(label, L"%s%s%s%s", flags & HOTKEYF_CONTROL ? L"Ctrl + " : L"",
                     flags & HOTKEYF_ALT ? L"Alt + " : L"", flags & HOTKEYF_SHIFT ? L"Shift + " : L"", name);
}

// Share the trailing button bounds between drawing, mouse input and the tip.
RECT shortcutButton(RECT field) {
    field.left = field.right - MulDiv(field.bottom - field.top, 7, 6);
    return field;
}

// Draw the clear or restore icon at 4x scale, like the settings switches.
static void drawShortcutButton(HDC target, RECT area, BOOL clear, BOOL hot) {
    int size = MulDiv(area.bottom - area.top, 8, 15), d = size * 4;
    int x = (area.left + area.right - size) / 2, y = (area.top + area.bottom - size) / 2;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP image = CreateCompatibleBitmap(target, d, d);
    HBITMAP old = SelectObject(dc, image);
    RECT box = {0, 0, d, d};
    SetDCBrushColor(dc, GetDCBrushColor(target));
    FillRect(dc, &box, GetStockObject(DC_BRUSH));
    COLORREF gray = hot ? RGB(96, 96, 96) : RGB(133, 133, 133);
    HPEN pen = CreatePen(PS_SOLID, d / 10, clear ? GetDCBrushColor(target) : gray);
    if (clear) {
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, hot ? gray : RGB(170, 170, 170));
        Ellipse(dc, 0, 0, d, d);
        SelectObject(dc, pen);
        int a = d / 3, b = d - a;
        MoveToEx(dc, a, a, NULL);
        LineTo(dc, b, b);
        MoveToEx(dc, a, b, NULL);
        LineTo(dc, b, a);
    } else {
        int inset = d / 12;
        SelectObject(dc, pen);
        Arc(dc, inset, inset, d - inset, d - inset, 0, d, 0, d / 4);
        POINT arrow[] = {{inset, inset}, {inset, d / 3}, {d / 3, d / 3}};
        Polyline(dc, arrow, ARRAYSIZE(arrow));
    }
    SetStretchBltMode(target, HALFTONE);
    SetBrushOrgEx(target, 0, 0, NULL);
    StretchBlt(target, x, y, size, size, dc, 0, 0, d, d, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(image);
    DeleteDC(dc);
    DeleteObject(pen);
}

// Display the shortcut as plain text, fitting long names inside the field.
static void drawBinding(HWND field, HDC dc, RECT area, int unit, BOOL hot) {
    WORD key = (WORD)SendMessageW(field, HKM_GETHOTKEY, 0, 0);
    RECT button = shortcutButton(area);
    drawShortcutButton(dc, button, key != 0, hot);
    area.left += 2 * unit;
    area.right = button.left;
    UINT format = DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX;
    if (!key) {
        BOOL focused = GetFocus() == field;
        SetTextColor(dc, focused ? accentColor : RGB(148, 148, 148));
        DrawTextW(dc, focused ? UI(WIN_PRESS_KEYS) : UI(WIN_SHORTCUT_NOT_SET), -1, &area, format);
        return;
    }
    WCHAR label[84];
    int length = formatShortcut(key, label);
    SIZE size;
    GetTextExtentPoint32W(dc, label, length, &size);
    HFONT font = NULL, old = GetCurrentObject(dc, OBJ_FONT);
    if (size.cx > area.right - area.left) {
        LOGFONTW lf;
        GetObjectW(old, sizeof(lf), &lf);
        lf.lfHeight = MulDiv(lf.lfHeight, area.right - area.left, size.cx);
        font = CreateFontIndirectW(&lf);
        if (font)
            SelectObject(dc, font);
    }
    SetTextColor(dc, textColor);
    DrawTextW(dc, label, length, &area, format);
    if (font) {
        SelectObject(dc, old);
        DeleteObject(font);
    }
}

// Draw the pill and its outer focus ring at 4x scale for smooth edges.
static void drawSwitch(HDC target, RECT r, BOOL on, BOOL focus, BOOL hot) {
    int w = r.right * 4, h = r.bottom * 4;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP image = CreateCompatibleBitmap(target, w, h);
    HBITMAP old = SelectObject(dc, image);
    PatBlt(dc, 0, 0, w, h, WHITENESS);
    SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    if (focus) {
        SetDCBrushColor(dc, accentColor);
        RoundRect(dc, 0, 0, w, h, h, h);
        int gap = h / 23;
        SetDCBrushColor(dc, RGB(255, 255, 255));
        RoundRect(dc, gap, gap, w - gap, h - gap, h - 2 * gap, h - 2 * gap);
    }
    int pad = h / 9, diameter = h - 2 * pad;
    SetDCBrushColor(dc, on ? (hot ? RGB(0, 87, 173) : accentColor)
                           : (hot ? RGB(95, 106, 120) : RGB(123, 134, 150)));
    RoundRect(dc, pad, pad, w - pad, h - pad, diameter, diameter);
    int inset = pad + diameter / 6;
    int x = on ? w - h : 0;
    SetDCBrushColor(dc, RGB(255, 255, 255));
    Ellipse(dc, x + inset, inset, x + h - inset, h - inset);
    SetStretchBltMode(target, HALFTONE);
    SetBrushOrgEx(target, 0, 0, NULL);
    StretchBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, w, h, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(image);
    DeleteDC(dc);
}

// Share the paint, hover and focus behavior of native dialog controls.
LRESULT handleDialogControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot, SUBCLASSPROC proc) {
    BOOL field = id >= IDC_KEY_SCREENSHOT && id <= IDC_KEY_TOGGLE;
    BOOL toggle = id == IDC_AUTOSTART || id == IDC_COPY_VIDEO || id == IDC_RECORD_AUDIO || id == IDC_CLEAN_RECORDINGS ||
                  id == IDC_DESKTOP_LINK || id == IDC_KEEP_SETTINGS || id == IDC_LAUNCH;
    if (msg == WM_UPDATEUISTATE && !field) {
        InvalidateRect(hwnd, NULL, FALSE);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND)
        return TRUE;
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
        int saved = SaveDC(dc);
        RECT r;
        GetClientRect(hwnd, &r);
        int unit = max(3, r.bottom / 6);
        BOOL focus = GetFocus() == hwnd;
        if (toggle) {
            drawSwitch(dc, r, SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED, focus, hot != 0);
            RestoreDC(dc, saved);
            if (msg == WM_PAINT)
                EndPaint(hwnd, &ps);
            return 0;
        }
        BOOL pressed = !field && (SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED);
        SelectObject(dc, (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0));
        SelectObject(dc, GetStockObject(DC_PEN));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SetBkMode(dc, TRANSPARENT);
        SetDCBrushColor(dc, RGB(255, 255, 255));
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        COLORREF fill = pressed ? RGB(231, 236, 242) : hot ? RGB(247, 250, 254) : RGB(255, 255, 255);
        COLORREF edge = focus ? accentColor : hot ? RGB(129, 151, 178) : RGB(201, 208, 218);
        if (field) {
            fill = RGB(239, 239, 239);
            edge = focus ? accentColor : fill;
        }
        BOOL selected = id == IDOK || (!field && focus && id != IDCANCEL);
        if (selected)
            fill = edge = pressed ? RGB(0, 78, 151) : hot ? RGB(0, 117, 211) : accentColor;
        SetDCPenColor(dc, edge);
        SetDCBrushColor(dc, fill);
        int curve = 2 * unit;
        RoundRect(dc, 0, 0, r.right, r.bottom, curve, curve);
        if (field) {
            if (focus)
                RoundRect(dc, 1, 1, r.right - 1, r.bottom - 1, 2 * unit, 2 * unit);
            drawBinding(hwnd, dc, r, unit, hot == SHORTCUT_ACTION);
        } else {
            WCHAR label[32];
            GetWindowTextW(hwnd, label, ARRAYSIZE(label));
            SetTextColor(dc, selected ? RGB(255, 255, 255) : textColor);
            DrawTextW(dc, label, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        RestoreDC(dc, saved);
        if (msg == WM_PAINT)
            EndPaint(hwnd, &ps);
        return 0;
    }
    if ((msg == WM_MOUSEMOVE && !hot) || msg == WM_MOUSELEAVE) {
        if (!hot) {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
        }
        SetWindowSubclass(hwnd, proc, id, msg == WM_MOUSEMOVE);
        InvalidateRect(hwnd, NULL, FALSE);
    }
    LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
    if (field && msg == WM_SETFOCUS)
        HideCaret(hwnd);
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == BM_SETSTATE || msg == BM_SETSTYLE || msg == BM_SETCHECK)
        InvalidateRect(hwnd, NULL, FALSE);
    return result;
}

// Let Enter activate the focused setup button, including an option switch.
LRESULT CALLBACK setupControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot) {
    if ((msg == WM_GETDLGCODE || msg == WM_KEYDOWN) && wp == VK_RETURN) {
        if (msg == WM_GETDLGCODE)
            return DefSubclassProc(hwnd, msg, wp, lp) | DLGC_WANTMESSAGE;
        if (!(lp & (1L << 30)))
            SendMessageW(hwnd, BM_CLICK, 0, 0);
        return 0;
    }
    return handleDialogControl(hwnd, msg, wp, lp, id, hot, setupControl);
}
