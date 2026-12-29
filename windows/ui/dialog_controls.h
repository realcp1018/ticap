#pragma once
#include <windows.h>
#include <commctrl.h>

enum { SHORTCUT_TEXT = 1, SHORTCUT_ACTION };

static const COLORREF footerColor = RGB(246, 247, 249);
static const COLORREF mutedColor = RGB(97, 107, 122);
static const COLORREF textColor = RGB(32, 40, 54);
static const COLORREF accentColor = RGB(0, 103, 192);

int formatShortcut(WORD key, WCHAR label[84]);
RECT shortcutButton(RECT field);

// Reuse the caller's subclass when updating hover state.
LRESULT handleDialogControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot, SUBCLASSPROC proc);
LRESULT CALLBACK setupControl(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot);
