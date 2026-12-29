#include "hotkeys.h"
#include "settings.h"
#include "app_messages.h"
#include "language.h"
#include "resources/resource.h"
#include "ui/dialog_controls.h"

static const UINT hotkeyActions[KEY_COUNT] = {REGION, RECORD, TOGGLE};
static const WORD defaultKeys[KEY_COUNT] = {
    MAKEWORD('S', HOTKEYF_CONTROL | HOTKEYF_ALT), MAKEWORD('R', HOTKEYF_CONTROL | HOTKEYF_ALT),
    MAKEWORD('H', HOTKEYF_CONTROL | HOTKEYF_ALT)
};
static WORD keys[KEY_COUNT], registeredKeys[KEY_COUNT];

// Require one or two modifiers followed by a non-modifier key.
BOOL validShortcut(WORD key) {
    BYTE vk = LOBYTE(key), flags = HIBYTE(key);
    return flags > 0 && flags < (HOTKEYF_CONTROL | HOTKEYF_ALT | HOTKEYF_SHIFT) &&
           vk && vk != VK_CONTROL && vk != VK_MENU && vk != VK_SHIFT &&
           vk != VK_LWIN && vk != VK_RWIN && (vk < VK_LSHIFT || vk > VK_RMENU);
}

// Acquire new combinations first so a rejected change leaves all old bindings intact.
static BOOL bindKeys(HWND owner, HWND dialog, WORD next[KEY_COUNT]) {
    WCHAR message[512] = L"", label[84];
    const WCHAR *actions[] = {UI("截图", "Screenshot"), UI("录屏", "Record"), UI("切换浮窗", "Toggle toolbar")};
    HWND conflict = NULL;
    BOOL added[KEY_COUNT] = {0};
    WORD active[KEY_COUNT] = {0};
    for (int i = 0; i < KEY_COUNT; ++i)
        if (!validShortcut(next[i]))
            next[i] = 0;
    for (int i = 1; i < KEY_COUNT; ++i) {
        for (int j = 0; j < i; ++j) {
            if (!next[i] || next[i] != next[j])
                continue;
            int edit = next[i] == keys[i] ? j : i;
            int other = edit == i ? j : i;
            formatShortcut(next[edit], label);
            wsprintfW(message, UI("%s 已用于「%s」，请更换", "%s is already used by %s. Try another shortcut."),
                      label, actions[other]);
            if (dialog != owner)
                conflict = GetDlgItem(dialog, IDC_KEY_SCREENSHOT + edit);
            goto rollback;
        }
    }
    for (int i = 0; i < KEY_COUNT; ++i) {
        WORD key = next[i];
        if (key == keys[i]) {
            active[i] = registeredKeys[i];
            continue;
        }
        if (!key || key == registeredKeys[0] || key == registeredKeys[1] || key == registeredKeys[2]) {
            active[i] = key;
            continue;
        }
        BYTE flags = HIBYTE(key);
        UINT mods = MOD_NOREPEAT;
        if (flags & HOTKEYF_CONTROL) mods |= MOD_CONTROL;
        if (flags & HOTKEYF_SHIFT) mods |= MOD_SHIFT;
        if (flags & HOTKEYF_ALT) mods |= MOD_ALT;
        if (!RegisterHotKey(owner, key, mods, LOBYTE(key))) {
            DWORD error = GetLastError();
            formatShortcut(key, label);
            if (dialog != owner) {
                if (error == ERROR_HOTKEY_ALREADY_REGISTERED)
                    wsprintfW(message, key == defaultKeys[i]
                        ? UI("默认快捷键 %s 已被其他软件或系统占用", "Default shortcut %s is in use by another app or Windows.")
                        : UI("%s 已被其他软件或系统占用，请更换", "%s is in use by another app or Windows. Try another shortcut."), label);
                else
                    wsprintfW(message, UI("无法注册 %s，请换一组键", "Could not register %s. Try another shortcut."), label);
                conflict = GetDlgItem(dialog, IDC_KEY_SCREENSHOT + i);
                goto rollback;
            }
            wsprintfW(message + lstrlenW(message), L"%s  %s\n", actions[i], label);
            continue;
        }
        active[i] = key;
        added[i] = TRUE;
    }
    if (dialog != owner && RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"Hotkeys",
            REG_BINARY, next, sizeof(keys)) != ERROR_SUCCESS) {
        goto rollback;
    }
    for (int i = 0; i < KEY_COUNT; ++i) {
        WORD key = registeredKeys[i];
        if (key && key != active[0] && key != active[1] && key != active[2])
            UnregisterHotKey(owner, key);
    }
    CopyMemory(keys, next, sizeof(keys));
    CopyMemory(registeredKeys, active, sizeof(active));
    if (message[0]) {
        lstrcatW(message, UI("\n以上快捷键已被占用或不可用，请在托盘菜单的「设置」中更换。",
                           "\nThese shortcuts are in use or unavailable. Change them in Settings from the tray menu."));
        MessageBoxW(dialog, message, UI("TiCap · 快捷键冲突", "TiCap · Shortcut conflict"), MB_OK | MB_ICONWARNING);
    }
    return TRUE;

rollback:
    for (int i = 0; i < KEY_COUNT; ++i)
        if (added[i])
            UnregisterHotKey(owner, next[i]);
    if (conflict) {
        shortcutWarning(conflict, message);
    } else if (message[0])
        MessageBoxW(dialog, message, UI("TiCap · 快捷键冲突", "TiCap · Shortcut conflict"), MB_OK | MB_ICONWARNING);
    else
        shortcutWarning(GetFocus(), UI("保存失败，已保留原快捷键", "Could not save. Previous shortcut kept."));
    return FALSE;
}

// Restore both current settings and older two-key configurations.
void loadHotkeys(HWND hwnd) {
    WORD saved[KEY_COUNT] = {0};
    DWORD size = sizeof(saved);
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"Hotkeys", RRF_RT_REG_BINARY,
                                  NULL, saved, &size);
    WORD toggle = defaultKeys[2];
    if (status == ERROR_FILE_NOT_FOUND) {
        CopyMemory(saved, defaultKeys, sizeof(saved));
        bindKeys(hwnd, hwnd, saved);
    } else if (status == ERROR_SUCCESS && (size == sizeof(saved) || size == 2 * sizeof(WORD))) {
        if (size == 2 * sizeof(WORD) && saved[0] != toggle && saved[1] != toggle)
            saved[2] = toggle;
        bindKeys(hwnd, hwnd, saved);
    }
}

// Unregister only the combinations acquired by this process.
void unregisterHotkeys(HWND hwnd) {
    for (int i = 0; i < KEY_COUNT; ++i)
        if (registeredKeys[i])
            UnregisterHotKey(hwnd, registeredKeys[i]);
}

// Map a registered key to its toolbar command.
UINT hotkeyCommand(WPARAM key) {
    for (int i = 0; i < KEY_COUNT; ++i)
        if (key && key == registeredKeys[i])
            return hotkeyActions[i];
    return 0;
}

// Read the saved combination or the restore-button default.
WORD shortcutKey(int index, BOOL useDefault) {
    return useDefault ? defaultKeys[index] : keys[index];
}

// Change one key while keeping unavailable combinations in the saved configuration.
BOOL changeShortcut(HWND owner, HWND dialog, int index, WORD key) {
    if (keys[index] == key)
        return FALSE;
    WORD next[KEY_COUNT];
    CopyMemory(next, keys, sizeof(next));
    next[index] = key;
    return bindKeys(owner, dialog, next);
}
