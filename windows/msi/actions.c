#include <windows.h>
#include <msiquery.h>
#include <shlobj.h>
#include <strsafe.h>
#include "install/install.h"
#include "language.h"

// Report a blocked operation through Windows Installer, including its silent log.
static UINT cancelSetup(MSIHANDLE session, const WCHAR *message) {
    MSIHANDLE record = MsiCreateRecord(0);
    MsiRecordSetStringW(record, 0, message);
    MsiProcessMessage(session, INSTALLMESSAGE_ERROR, record);
    MsiCloseHandle(record);
    return ERROR_INSTALL_USEREXIT;
}

// Set the localized message before Windows Installer evaluates the downgrade condition.
__declspec(dllexport) UINT __stdcall LocalizeDowngrade(MSIHANDLE session) {
    WCHAR name[64], message[256];
    DWORD length = ARRAYSIZE(name);
    loadLanguage();
    if (MsiGetPropertyW(session, L"ProductName", name, &length) != ERROR_SUCCESS ||
        FAILED(StringCchPrintfW(message, ARRAYSIZE(message), UI(WIN_MSI_DOWNGRADE), name)) ||
        MsiSetPropertyW(session, L"DowngradeMessage", message) != ERROR_SUCCESS)
        return ERROR_INSTALL_FAILURE;
    return ERROR_SUCCESS;
}

// Refuse a second installation method before either wizard or silent setup proceeds.
__declspec(dllexport) UINT __stdcall CheckInstall(MSIHANDLE session) {
    WCHAR path[MAX_PATH];
    BOOL current;
    if (!findInstallation(path, &current))
        return ERROR_SUCCESS;
    loadLanguage();
    const WCHAR *message = UI(WIN_EXE_ALREADY_INSTALLED);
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
    return cancelSetup(session, UI(WIN_EXIT_FAILED));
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
        {L"WizardHeading", upgrade ? UI(WIN_UPDATE_TITLE) : UI(WIN_INSTALL_TITLE)},
        {L"WizardNote", upgrade ? UI(WIN_MSI_UPDATE_NOTE) : UI(WIN_MSI_INSTALL_NOTE)},
        {L"DesktopText", UI(WIN_DESKTOP_SHORTCUT)},
        {L"StartupText", UI(WIN_LAUNCH_AT_SIGN_IN)},
        {L"LaunchText", UI(WIN_LAUNCH_AFTER_INSTALL)},
        {L"CurrentText", UI(WIN_CURRENT_VERSION)},
        {L"NewText", UI(WIN_NEW_VERSION)},
        {L"CurrentVersion", version},
        {L"ConfirmText", upgrade ? UI(WIN_UPDATE_NOW) : UI(WIN_INSTALL)},
        {L"CancelText", UI(CANCEL)},
        {L"ProgressHeading", upgrade ? UI(WIN_UPDATING) : UI(WIN_INSTALLING)},
        {L"ProgressNote", UI(WIN_INSTALL_PROGRESS_NOTE)},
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
