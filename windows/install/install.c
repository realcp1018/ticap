#define COBJMACROS
#include <windows.h>
#include <winver.h>
#include <shlobj.h>
#include <strsafe.h>
#include "install.h"
#include "app_messages.h"
#include "language.h"
#include "ticap_version.h"

static const WCHAR runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const WCHAR uninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TiCap";
static WCHAR msiShortcut[64];

// Use Windows' per-user locations, including redirected desktops and Start menus.
static BOOL userPath(REFKNOWNFOLDERID id, DWORD flags, const WCHAR *suffix, WCHAR path[MAX_PATH]) {
    WCHAR *folder = NULL;
    HRESULT hr = SHGetKnownFolderPath(id, flags, NULL, &folder);
    if (SUCCEEDED(hr))
        hr = StringCchPrintfW(path, MAX_PATH, L"%s\\%s", folder, suffix);
    CoTaskMemFree(folder);
    return SUCCEEDED(hr);
}

// Resolve the running file without accepting a truncated path.
static BOOL currentExecutable(WCHAR path[MAX_PATH]) {
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    return length && length < MAX_PATH;
}

// Match the running file, so an MSI never redirects to or updates the standalone copy.
BOOL findMsiInstallation(WCHAR target[MAX_PATH], BOOL *current) {
    const WCHAR *names[] = {L"TiCap (MSI)", L"TiCap Dev (MSI)"};
    WCHAR path[MAX_PATH], source[MAX_PATH];
    *current = FALSE;
    target[0] = 0;
    for (int i = 0; i < ARRAYSIZE(names); ++i) {
        DWORD bytes = sizeof(path);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\TiCap.MSI", names[i], RRF_RT_REG_SZ,
                         NULL, path, &bytes) != ERROR_SUCCESS || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        *current = currentExecutable(source) && !lstrcmpiW(path, source);
        if (!*target || *current)
            lstrcpyW(target, path);
        if (*current)
            return SUCCEEDED(StringCchPrintfW(msiShortcut, ARRAYSIZE(msiShortcut), L"%s.lnk", names[i]));
    }
    return *target != 0;
}

// Check the installed file without creating any directories or relying on a past choice.
BOOL findInstallation(WCHAR target[MAX_PATH], BOOL *current) {
    *current = FALSE;
    if (!userPath(&FOLDERID_UserProgramFiles, KF_FLAG_DONT_VERIFY, L"TiCap\\ticap.exe", target))
        return FALSE;
    DWORD attributes = GetFileAttributesW(target);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
        return FALSE;
    WCHAR source[MAX_PATH];
    *current = currentExecutable(source) && !lstrcmpiW(source, target);
    return TRUE;
}

// Wait for a normal exit. An unrelated running copy does not block MSI removal.
BOOL stopInstalled(const WCHAR *msiTarget) {
    HWND hwnd = FindWindowW(L"TiCap", L"TiCap");
    if (!hwnd)
        return msiTarget != NULL;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (!process)
        return FALSE;
    DWORD_PTR accepted = 0;
    WCHAR path[MAX_PATH];
    DWORD length = ARRAYSIZE(path);
    BOOL stopped = FALSE;
    if (!msiTarget || QueryFullProcessImageNameW(process, 0, path, &length)) {
        if (msiTarget && lstrcmpiW(path, msiTarget))
            stopped = TRUE;
        else
            stopped = SendMessageTimeoutW(hwnd, QUIT_FOR_UNINSTALL, msiTarget != NULL, 0, SMTO_ABORTIFHUNG,
                                          3000, &accepted) && accepted && WaitForSingleObject(process, 5000) == WAIT_OBJECT_0;
    }
    CloseHandle(process);
    return stopped;
}

// Compare X.Y.Z numerically only when both copies are releases.
static BOOL newerVersion(const WCHAR *version, const WCHAR *buildTime) {
    const WCHAR *candidate = L"" TICAP_VERSION, *installed = version;
    int order = 0;
    for (int field = 0; field < 3; ++field) {
        if (field) {
            if (*candidate != L'.' || *installed != L'.')
                return FALSE;
            ++candidate;
            ++installed;
        }
        WCHAR *a, *b;
        unsigned long next = wcstoul(candidate, &a, 10);
        unsigned long current = wcstoul(installed, &b, 10);
        if (a == candidate || b == installed || (*a && *a != L'.') || (*b && *b != L'.'))
            return FALSE;
        if (!order && next != current)
            order = next > current ? 1 : -1;
        candidate = a;
        installed = b;
    }
    if (!*candidate && !*installed)
        return order > 0;
    if (*installed && (wcslen(installed + 1) != 6 || wcsspn(installed + 1, L"0123456789") != 6))
        return FALSE;
    // Older development builds only recorded their local YYYY.MM.DD.HHMMSS version.
    if (!buildTime)
        return *installed && wcscmp(L"" TICAP_LOCAL_VERSION, version) > 0;
    WCHAR *end;
    ULONGLONG previous = wcstoull(buildTime, &end, 10);
    return previous && !*end && wcstoull(L"" TICAP_BUILD_TIME, NULL, 10) > previous;
}

// Only offer to replace a recognizable TiCap executable at the installation path.
BOOL updateAvailable(const WCHAR *target, WCHAR version[32]) {
    DWORD bytes = GetFileVersionInfoSizeW(target, NULL);
    void *info = bytes ? HeapAlloc(GetProcessHeap(), 0, bytes) : NULL;
    if (!info)
        return FALSE;
    WCHAR *name, *value, *buildTime = NULL;
    UINT length;
    BOOL valid = GetFileVersionInfoW(target, 0, bytes, info) &&
        VerQueryValueW(info, L"\\StringFileInfo\\040904B0\\ProductName", (void **)&name, &length) &&
        !lstrcmpW(name, L"TiCap") &&
        VerQueryValueW(info, L"\\StringFileInfo\\040904B0\\ProductVersion", (void **)&value, &length) &&
        SUCCEEDED(StringCchCopyW(version, 32, value));
    if (valid && !VerQueryValueW(info, L"\\StringFileInfo\\040904B0\\BuildTime", (void **)&buildTime, &length))
        buildTime = NULL;
    BOOL newer = valid && newerVersion(version, buildTime);
    HeapFree(GetProcessHeap(), 0, info);
    return newer;
}

// Check the current user's startup entry without requiring administrator access.
BOOL autoStartEnabled(void) {
    if (*msiShortcut) {
        WCHAR path[MAX_PATH];
        return userPath(&FOLDERID_Startup, KF_FLAG_DONT_VERIFY, msiShortcut, path) &&
               GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
    }
    return RegGetValueW(HKEY_CURRENT_USER, runKey, L"TiCap", RRF_RT_REG_SZ,
                        NULL, NULL, NULL) == ERROR_SUCCESS;
}

// Both the installer and Settings use the same quoted executable path.
BOOL setAutoStart(BOOL enabled, const WCHAR *executable) {
    if (*msiShortcut) {
        // Windows Installer removes this optional shortcut on uninstall.
        WCHAR startup[MAX_PATH], link[MAX_PATH];
        if (!userPath(&FOLDERID_Startup, enabled ? KF_FLAG_CREATE : KF_FLAG_DONT_VERIFY, msiShortcut, startup))
            return FALSE;
        if (!enabled)
            return DeleteFileW(startup) || GetLastError() == ERROR_FILE_NOT_FOUND;
        return userPath(&FOLDERID_Programs, KF_FLAG_DONT_VERIFY, msiShortcut, link) &&
               CopyFileW(link, startup, TRUE);
    }
    if (!enabled) {
        if (!autoStartEnabled())
            return TRUE;
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"TiCap") == ERROR_SUCCESS;
    }
    WCHAR path[MAX_PATH], command[MAX_PATH + 2];
    if (!executable) {
        if (!currentExecutable(path))
            return FALSE;
        executable = path;
    }
    if (FAILED(StringCchPrintfW(command, ARRAYSIZE(command), L"\"%s\"", executable)))
        return FALSE;
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"TiCap", REG_SZ, command,
                           (lstrlenW(command) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}

// Create or remove only shortcuts pointing to the installed executable.
static BOOL updateShortcut(REFKNOWNFOLDERID folder, const WCHAR *target, const WCHAR *directory,
                           WCHAR *created) {
    WCHAR path[MAX_PATH];
    if (!userPath(folder, created ? KF_FLAG_CREATE : KF_FLAG_DONT_VERIFY, L"TiCap.lnk", path))
        return FALSE;
    IShellLinkW *link;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)))
        return FALSE;
    IPersistFile *file;
    BOOL ok = FALSE;
    if (SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file))) {
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            WCHAR existing[MAX_PATH] = L"";
            ok = SUCCEEDED(IPersistFile_Load(file, path, STGM_READ)) &&
                 IShellLinkW_GetPath(link, existing, MAX_PATH, NULL, SLGP_RAWPATH) == S_OK &&
                 !lstrcmpiW(existing, target);
        } else if (created && GetLastError() == ERROR_FILE_NOT_FOUND &&
                   SUCCEEDED(IShellLinkW_SetPath(link, target)) &&
                   SUCCEEDED(IShellLinkW_SetWorkingDirectory(link, directory)) &&
                   SUCCEEDED(IPersistFile_Save(file, path, TRUE))) {
            lstrcpyW(created, path);
            ok = TRUE;
        }
        IPersistFile_Release(file);
    }
    IShellLinkW_Release(link);
    if (ok && !created) {
        ok = DeleteFileW(path);
        if (ok) SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, path, NULL);
    }
    return ok;
}

// Refresh just the fields that change when the installed executable is replaced.
static BOOL setInstalledVersion(const WCHAR *target, const WCHAR *version) {
    WIN32_FILE_ATTRIBUTE_DATA file;
    if (!GetFileAttributesExW(target, GetFileExInfoStandard, &file))
        return FALSE;
    ULONGLONG fileBytes = ((ULONGLONG)file.nFileSizeHigh << 32) | file.nFileSizeLow;
    DWORD sizeKiB = (DWORD)((fileBytes + 1023) / 1024);
    return !RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"EstimatedSize", REG_DWORD, &sizeKiB, sizeof(sizeKiB)) &&
           !RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"DisplayVersion", REG_SZ, version,
                            (lstrlenW(version) + 1) * sizeof(WCHAR));
}

// Register the per-user command used by Windows Settings and Programs and Features.
static BOOL registerUninstall(const WCHAR *target, const WCHAR *directory) {
    WCHAR command[MAX_PATH + 16], existing[MAX_PATH + 16], installDate[9];
    DWORD bytes = sizeof(existing), yes = 1;
    if (!GetDateFormatEx(LOCALE_NAME_INVARIANT, 0, NULL, L"yyyyMMdd", installDate, ARRAYSIZE(installDate), NULL) ||
        FAILED(StringCchPrintfW(command, ARRAYSIZE(command), L"\"%s\" --uninstall", target)))
        return FALSE;
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, uninstallKey, L"UninstallString", RRF_RT_REG_SZ,
                                  NULL, existing, &bytes);
    if (status != ERROR_FILE_NOT_FOUND && (status != ERROR_SUCCESS || lstrcmpiW(existing, command)))
        return FALSE;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"UninstallString", REG_SZ, command,
                        (lstrlenW(command) + 1) * sizeof(WCHAR)) != ERROR_SUCCESS)
        return FALSE;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"DisplayName", REG_SZ, L"TiCap", sizeof(L"TiCap")) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"Publisher", REG_SZ, L"TiCap", sizeof(L"TiCap")) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"InstallDate", REG_SZ, installDate, sizeof(installDate)) ||
        !setInstalledVersion(target, L"" TICAP_VERSION) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"DisplayIcon", REG_SZ, target, (lstrlenW(target) + 1) * sizeof(WCHAR)) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"InstallLocation", REG_SZ, directory, (lstrlenW(directory) + 1) * sizeof(WCHAR)) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"NoModify", REG_DWORD, &yes, sizeof(yes)) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, L"NoRepair", REG_DWORD, &yes, sizeof(yes))) {
        RegDeleteKeyW(HKEY_CURRENT_USER, uninstallKey);
        return FALSE;
    }
    return TRUE;
}

// Install for this account only. Roll back only files created by this attempt.
const WCHAR *installTiCap(BOOL desktop, BOOL startup, WCHAR target[MAX_PATH]) {
    BOOL current;
    if (findMsiInstallation(target, &current))
        return UI("已通过 MSI 安装 TiCap。如需改用 EXE，请先卸载当前版本。",
                  "TiCap is installed via MSI. Uninstall it before switching to EXE.");
    WCHAR source[MAX_PATH], directory[MAX_PATH], startLink[MAX_PATH] = L"", desktopLink[MAX_PATH] = L"";
    if (!currentExecutable(source) ||
        !userPath(&FOLDERID_UserProgramFiles, KF_FLAG_CREATE, L"TiCap", directory) ||
        FAILED(StringCchPrintfW(target, MAX_PATH, L"%s\\ticap.exe", directory)))
        return UI("无法获取安装目录。", "Could not locate the installation folder.");
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)))
        return UI("无法初始化 Windows 快捷方式组件。", "Could not initialize Windows shortcuts.");

    const WCHAR *error = NULL;
    BOOL madeDirectory = CreateDirectoryW(directory, NULL);
    BOOL copied = FALSE;
    if (!madeDirectory && GetLastError() != ERROR_ALREADY_EXISTS)
        error = UI("无法创建安装目录，请检查写入权限。", "Cannot create the installation folder. Check write permissions.");
    else if (!(copied = CopyFileW(source, target, TRUE)))
        error = GetLastError() == ERROR_FILE_EXISTS
            ? UI("安装目录中已有 ticap.exe，请先检查该文件。", "The installation folder already contains ticap.exe. Check the existing file first.")
            : UI("无法复制 TiCap，请检查磁盘空间和写入权限。", "Cannot copy TiCap. Check free space and write permissions.");
    else if (!updateShortcut(&FOLDERID_Programs, target, directory, startLink))
        error = UI("无法添加到开始菜单，请检查是否有同名快捷方式。", "Cannot add TiCap to Start. Check for a shortcut with the same name.");
    else if (desktop && !updateShortcut(&FOLDERID_Desktop, target, directory, desktopLink))
        error = UI("无法创建桌面快捷方式，请检查同名文件或取消勾选。", "Cannot create the desktop shortcut. Check for an existing file or turn off this option.");
    else if (!registerUninstall(target, directory))
        error = UI("无法注册 Windows 卸载入口。", "Could not register TiCap with Windows for uninstall.");
    else if (!setAutoStart(startup, target)) {
        RegDeleteKeyW(HKEY_CURRENT_USER, uninstallKey);
        error = UI("无法更改开机启动设置。", "Could not change startup settings.");
    }

    if (error) {
        if (*desktopLink) DeleteFileW(desktopLink);
        if (*startLink) DeleteFileW(startLink);
        if (copied) DeleteFileW(target);
        if (madeDirectory) RemoveDirectoryW(directory);
        target[0] = 0;
    } else {
        if (*startLink) SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, startLink, NULL);
        if (*desktopLink) SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, desktopLink, NULL);
    }
    CoUninitialize();
    return error;
}

// Stage both copies on the target volume so the final rename never exposes a partial EXE.
static BOOL replaceInstalled(const WCHAR *target, const WCHAR *directory, WCHAR backup[MAX_PATH]) {
    WCHAR source[MAX_PATH], staged[MAX_PATH];
    if (!currentExecutable(source) || !GetTempFileNameW(directory, L"Tic", 0, staged))
        return FALSE;
    BOOL saved = CopyFileW(source, staged, FALSE) &&
                 SUCCEEDED(StringCchPrintfW(backup, MAX_PATH, L"%s.bak", staged)) &&
                 CopyFileW(target, backup, TRUE);
    if (saved && MoveFileExW(staged, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return TRUE;
    if (saved) DeleteFileW(backup);
    DeleteFileW(staged);
    return FALSE;
}

// Start the installed binary with its own working directory.
static BOOL startCopy(const WCHAR *path, const WCHAR *directory, BOOL trayOnly) {
    WCHAR command[MAX_PATH + 10];
    wsprintfW(command, L"\"%s\"%s", path, trayOnly ? L" --tray" : L"");
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process;
    if (!CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, directory, &startup, &process))
        return FALSE;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return TRUE;
}

// Keep the old file until the new version is registered and its process starts.
int launchInstalled(HANDLE singleton, const WCHAR *target, BOOL trayOnly, const WCHAR *previous) {
    WCHAR directory[MAX_PATH], backup[MAX_PATH];
    lstrcpyW(directory, target);
    *wcsrchr(directory, L'\\') = 0;
    BOOL replaced = previous && replaceInstalled(target, directory, backup);
    BOOL ready = !previous || (replaced && setInstalledVersion(target, L"" TICAP_VERSION));
    CloseHandle(singleton);
    if (ready && startCopy(target, directory, trayOnly)) {
        if (replaced) DeleteFileW(backup);
        return 0;
    }
    if (previous) {
        if (replaced) {
            if (!MoveFileExW(backup, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                WCHAR message[MAX_PATH + 128];
                StringCchPrintfW(message, ARRAYSIZE(message),
                    UI("更新失败，无法自动恢复。旧版备份保存在：\n%s", "Update failed. Restore the previous version from:\n%s"), backup);
                MessageBoxW(NULL, message, L"TiCap", MB_ICONWARNING);
                return 1;
            }
            setInstalledVersion(target, previous);
        }
        if (startCopy(target, directory, FALSE)) {
            MessageBoxW(NULL, UI("更新失败，已重新启动旧版 TiCap。", "Update failed. The previous version of TiCap has restarted."),
                        L"TiCap", MB_ICONWARNING);
            return 1;
        }
    }
    MessageBoxW(NULL, UI("无法启动已安装的 TiCap，请检查安装目录中的 ticap.exe。",
                         "Could not start the installed copy of TiCap. Check ticap.exe in the installation folder."),
                L"TiCap", MB_ICONWARNING);
    return 1;
}

// Retire the running EXE under a fixed name so cleanup cannot delete a fresh install.
BOOL uninstallTiCap(const WCHAR *target) {
    WCHAR directory[MAX_PATH], retired[MAX_PATH], shell[MAX_PATH];
    UINT length = GetSystemDirectoryW(shell, MAX_PATH);
    if (!length || length >= MAX_PATH ||
        FAILED(StringCchCatW(shell, MAX_PATH, L"\\WindowsPowerShell\\v1.0\\powershell.exe")) ||
        !userPath(&FOLDERID_UserProgramFiles, KF_FLAG_DONT_VERIFY, L"TiCap", directory) ||
        FAILED(StringCchPrintfW(retired, MAX_PATH, L"%s\\TiCap-uninstall.tmp", directory)) ||
        FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)))
        return FALSE;

    // Windows locks the image until this process exits. Only remove the empty folder.
    WCHAR cleanup[] =
        L"powershell.exe -NoLogo -NoProfile -NonInteractive -Command \""
        L"$d=[IO.DirectoryInfo][Environment]::CurrentDirectory; if($d.Name -ne 'TiCap'){exit 1};"
        L"$f=[IO.Path]::Combine($d.FullName,'TiCap-uninstall.tmp');"
        L"Set-Location -LiteralPath $d.Parent.FullName; [Environment]::CurrentDirectory=$d.Parent.FullName;"
        L"for($i=0;$i -lt 80;$i++){try{[IO.File]::Delete($f);break}catch{Start-Sleep -Milliseconds 100}};"
        L"try{$d.Delete()}catch{}\"";
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process = {0};
    BOOL ok = MoveFileW(target, retired);
    if (ok && !CreateProcessW(shell, cleanup, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, directory, &startup, &process)) {
        MoveFileW(retired, target);
        ok = FALSE;
    }
    if (ok) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        updateShortcut(&FOLDERID_Programs, target, NULL, NULL);
        updateShortcut(&FOLDERID_Desktop, target, NULL, NULL);
        WCHAR command[MAX_PATH + 2], expected[MAX_PATH + 2];
        DWORD bytes = sizeof(command);
        StringCchPrintfW(expected, ARRAYSIZE(expected), L"\"%s\"", target);
        if (RegGetValueW(HKEY_CURRENT_USER, runKey, L"TiCap", RRF_RT_REG_SZ, NULL, command, &bytes) == ERROR_SUCCESS &&
            !lstrcmpiW(command, expected))
            setAutoStart(FALSE, NULL);
        RegDeleteKeyW(HKEY_CURRENT_USER, uninstallKey);
    }
    CoUninitialize();
    return ok;
}
