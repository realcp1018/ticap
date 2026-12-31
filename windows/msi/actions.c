#include <windows.h>
#include <msiquery.h>
#include <shlobj.h>
#include <strsafe.h>
#include "install/install.h"
#include "language.h"

DWORD useEnglish;

// Read the same language preference in interactive and silent installer actions.
static void loadLanguage(void) {
    DWORD bytes = sizeof(useEnglish);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\TiCap", L"English", RRF_RT_REG_DWORD,
                     NULL, &useEnglish, &bytes) != ERROR_SUCCESS)
        useEnglish = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
}

// Report a blocked operation through Windows Installer, including its silent log.
static UINT cancelSetup(MSIHANDLE session, const WCHAR *message) {
    MSIHANDLE record = MsiCreateRecord(0);
    MsiRecordSetStringW(record, 0, message);
    MsiProcessMessage(session, INSTALLMESSAGE_ERROR, record);
    MsiCloseHandle(record);
    return ERROR_INSTALL_USEREXIT;
}

// Refuse a second installation method before either wizard or silent setup proceeds.
__declspec(dllexport) UINT __stdcall CheckInstall(MSIHANDLE session) {
    WCHAR path[MAX_PATH];
    BOOL current;
    if (!findInstallation(path, &current))
        return ERROR_SUCCESS;
    loadLanguage();
    const WCHAR *message = UI("TiCap 已通过 EXE 安装。要更新到新版本，请继续使用 EXE 安装包。\r\n如需改用 MSI 安装，请先卸载当前版本。",
                              "TiCap was installed using the EXE. To update it, run the latest EXE.\r\nTo switch to MSI, uninstall the current version first.");
    if (MsiEvaluateConditionW(session, L"UILevel = 5") != MSICONDITION_TRUE)
        return cancelSetup(session, message);
    MessageBoxW(NULL, message, L"TiCap", MB_ICONINFORMATION);
    return ERROR_INSTALL_USEREXIT;
}

// Close the registered MSI copy before Windows Installer checks for locked files.
__declspec(dllexport) UINT __stdcall StopTiCap(MSIHANDLE session) {
    WCHAR path[MAX_PATH];
    DWORD length = ARRAYSIZE(path);
    if (MsiGetTargetPathW(session, L"InstallFolder", path, &length) != ERROR_SUCCESS ||
        FAILED(StringCchCatW(path, ARRAYSIZE(path), L"ticap.exe")))
        return ERROR_INSTALL_FAILURE;
    if (stopInstalled(path))
        return ERROR_SUCCESS;
    loadLanguage();
    return cancelSetup(session, UI("无法自动退出 TiCap。请先完成截图或录屏，关闭设置窗口后重试。若仍无法退出，请从托盘手动退出 TiCap。",
                                   "TiCap couldn't close automatically. Finish any capture or recording, close Settings and try again. If the problem persists, quit TiCap from the system tray."));
}

// Populate Windows Installer's native controls without opening a separate window.
__declspec(dllexport) UINT __stdcall PrepareWizard(MSIHANDLE session) {
    loadLanguage();
    WCHAR previous[39], version[32] = L"";
    DWORD length = ARRAYSIZE(previous);
    if (MsiGetPropertyW(session, L"WIX_UPGRADE_DETECTED", previous, &length) != ERROR_SUCCESS)
        return ERROR_INSTALL_FAILURE;
    BOOL upgrade = length != 0;
    if (upgrade) {
        WCHAR target[MAX_PATH], name[64];
        DWORD bytes = sizeof(target);
        length = ARRAYSIZE(name);
        if (MsiGetPropertyW(session, L"ProductName", name, &length) == ERROR_SUCCESS &&
            RegGetValueW(HKEY_CURRENT_USER, L"Software\\TiCap.MSI", name, RRF_RT_REG_SZ,
                         NULL, target, &bytes) == ERROR_SUCCESS)
            updateAvailable(target, version);
        length = ARRAYSIZE(version);
        if (!*version && MsiGetProductInfoW(previous, INSTALLPROPERTY_VERSIONSTRING, version, &length) != ERROR_SUCCESS)
            return ERROR_INSTALL_FAILURE;
    }
    const struct { const WCHAR *name, *value; } properties[] = {
        {L"WizardHeading", upgrade ? UI("更新 TiCap", "Update TiCap") : UI("安装 TiCap", "Install TiCap")},
        {L"WizardNote", upgrade ? UI("TiCap 将自动重启，并保留个人设置和快捷方式。", "TiCap will restart and keep your settings and shortcuts.")
                                : UI("安装后，可在开始菜单中搜索 TiCap。", "After installation, find TiCap in the Start menu.")},
        {L"DesktopText", UI("创建桌面快捷方式", "Create a desktop shortcut")},
        {L"StartupText", UI("开机启动", "Launch at sign-in")},
        {L"LaunchText", UI("安装完成后启动 TiCap", "Launch TiCap after installation")},
        {L"CurrentText", UI("当前版本", "Current version")},
        {L"NewText", UI("新版本", "New version")},
        {L"CurrentVersion", version},
        {L"ConfirmText", upgrade ? UI("立即更新", "Update now") : UI("一键安装", "Install")},
        {L"CancelText", UI("取消", "Cancel")},
        {L"ProgressHeading", upgrade ? UI("正在更新 TiCap", "Updating TiCap") : UI("正在安装 TiCap", "Installing TiCap")},
        {L"ProgressNote", UI("完成后此窗口将自动关闭。", "This window will close automatically when finished.")},
        {L"TICAP_STARTUP", upgrade ? L"" : L"1"},
        {L"TICAP_LAUNCH", L"1"}
    };
    for (int i = 0; i < ARRAYSIZE(properties); ++i)
        if (MsiSetPropertyW(session, properties[i].name, properties[i].value) != ERROR_SUCCESS)
            return ERROR_INSTALL_FAILURE;
    return ERROR_SUCCESS;
}

// Preserve shortcut changes made in Settings or Explorer between MSI upgrades.
__declspec(dllexport) UINT __stdcall KeepShortcuts(MSIHANDLE session) {
    WCHAR name[64];
    DWORD length = ARRAYSIZE(name);
    if (MsiGetPropertyW(session, L"ProductName", name, &length) != ERROR_SUCCESS)
        return ERROR_INSTALL_FAILURE;
    const int folders[] = {CSIDL_DESKTOPDIRECTORY, CSIDL_STARTUP};
    const WCHAR *properties[] = {L"TICAP_DESKTOP", L"TICAP_STARTUP"};
    for (int i = 0; i < ARRAYSIZE(folders); ++i) {
        WCHAR folder[MAX_PATH], path[MAX_PATH];
        if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, SHGFP_TYPE_CURRENT, folder)) ||
            FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s.lnk", folder, name)))
            return ERROR_INSTALL_FAILURE;
        BOOL exists = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
        if (MsiSetPropertyW(session, properties[i], exists ? L"1" : L"") != ERROR_SUCCESS)
            return ERROR_INSTALL_FAILURE;
    }
    return ERROR_SUCCESS;
}
