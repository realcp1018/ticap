#include "recording_files.h"
#include <shellapi.h>
#include <shlobj.h>
#include <strsafe.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
constexpr WCHAR recordingPattern[] = L"TiCap-########-######-###.mp4";

// Include the filename's terminating null in the MAX_PATH budget.
BOOL recordingFolderFits(const WCHAR *folder) {
    size_t length = lstrlenW(folder);
    return length + (length && folder[length - 1] != L'\\') + ARRAYSIZE(recordingPattern) <= MAX_PATH;
}

// Resolve the same Videos subfolder for recording and cleanup.
static HRESULT defaultFolder(WCHAR *path, DWORD flags) {
    PWSTR folder = nullptr;
    HRESULT hr = SHGetKnownFolderPath(FOLDERID_Videos, flags, nullptr, &folder);
    if (SUCCEEDED(hr))
        hr = StringCchPrintfW(path, MAX_PATH, L"%s\\TiCap", folder);
    CoTaskMemFree(folder);
    return hr == STRSAFE_E_INSUFFICIENT_BUFFER ? HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE) : hr;
}

// Match only TiCap's timestamped MP4 files, never folders, links or protected files.
bool expiredRecording(const WIN32_FIND_DATAW &file, ULONGLONG cutoff) {
    if (file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                                 FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
        return false;
    for (size_t i = 0; i < ARRAYSIZE(recordingPattern); ++i) {
        WCHAR c = file.cFileName[i];
        if (recordingPattern[i] == L'#' ? (c < L'0' || c > L'9') : c != recordingPattern[i])
            return false;
    }
    ULARGE_INTEGER modified;
    modified.LowPart = file.ftLastWriteTime.dwLowDateTime;
    modified.HighPart = file.ftLastWriteTime.dwHighDateTime;
    return modified.QuadPart && modified.QuadPart < cutoff;
}

// Recycle old files in this folder only, leaving the UI thread free.
static HRESULT recycleRecordings(WCHAR *folder, DWORD days) {
    if (!folder[0])
        TICAP_CHECK_HR(defaultFolder(folder, 0));
    DWORD attributes = GetFileAttributesW(folder);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return S_FALSE;
    WCHAR path[MAX_PATH];
    TICAP_CHECK_HR(StringCchCopyW(path, MAX_PATH, folder));
    if (path[lstrlenW(path) - 1] != L'\\')
        TICAP_CHECK_HR(StringCchCatW(path, MAX_PATH, L"\\"));
    size_t offset = lstrlenW(path);
    TICAP_CHECK_HR(StringCchCatW(path, MAX_PATH, L"TiCap-*.mp4"));
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER ticks;
    ticks.LowPart = now.dwLowDateTime;
    ticks.HighPart = now.dwHighDateTime;
    ULONGLONG cutoff = ticks.QuadPart - days * 86400ULL * 10000000;
    WIN32_FIND_DATAW file;
    HANDLE search = FindFirstFileW(path, &file);
    if (search == INVALID_HANDLE_VALUE)
        return S_FALSE;
    ComPtr<IFileOperation> operation;
    bool queued = false;
    do {
        if (!expiredRecording(file, cutoff) ||
            FAILED(StringCchCopyW(path + offset, MAX_PATH - offset, file.cFileName)))
            continue;
        if (!operation) {
            if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation))) ||
                FAILED(operation->SetOperationFlags(FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO | FOF_WANTNUKEWARNING |
                                                    FOF_NO_UI | FOF_NORECURSION)))
                break;
        }
        ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(path, nullptr, IID_PPV_ARGS(&item))) &&
            SUCCEEDED(operation->DeleteItem(item.Get(), nullptr)))
            queued = true;
    } while (FindNextFileW(search, &file));
    FindClose(search);
    return queued ? operation->PerformOperations() : S_FALSE;
}

struct Cleanup {
    WCHAR folder[MAX_PATH];
    DWORD days;
};

// Run shell operations in a separate apartment with a snapshot of the settings.
static DWORD WINAPI cleanupWorker(void *context) {
    auto job = static_cast<Cleanup *>(context);
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        recycleRecordings(job->folder, job->days);
        CoUninitialize();
    }
    HeapFree(GetProcessHeap(), 0, context);
    return 0;
}

void cleanRecordings(const WCHAR *folder, DWORD days) {
    auto job = static_cast<Cleanup *>(HeapAlloc(GetProcessHeap(), 0, sizeof(Cleanup)));
    if (!job)
        return;
    StringCchCopyW(job->folder, MAX_PATH, folder);
    job->days = days;
    HANDLE thread = CreateThread(nullptr, 0, cleanupWorker, job, 0, nullptr);
    if (thread)
        CloseHandle(thread);
    else
        HeapFree(GetProcessHeap(), 0, job);
}

// Resolve the directory and reserve space for a unique timestamped MP4 name.
HRESULT prepareRecordingPath(WCHAR path[MAX_PATH]) {
    if (!path[0])
        TICAP_CHECK_HR(defaultFolder(path, KF_FLAG_CREATE));
    if (!recordingFolderFits(path))
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    if (!CreateDirectoryW(path, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return HRESULT_FROM_WIN32(GetLastError());
    SYSTEMTIME t;
    GetLocalTime(&t);
    WCHAR name[64];
    TICAP_CHECK_HR(StringCchPrintfW(name, ARRAYSIZE(name), L"\\TiCap-%04u%02u%02u-%02u%02u%02u-%03u.mp4",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds));
    TICAP_CHECK_HR(StringCchCatW(path, MAX_PATH, name + (path[lstrlenW(path) - 1] == L'\\')));
    return S_OK;
}

// Remove canceled recordings and empty outputs after the stream closes.
void discardIncompleteRecording(const WCHAR *path, HRESULT hr) {
    if (hr == S_FALSE) {
        DeleteFileW(path);
    } else if (FAILED(hr)) {
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &data) && !data.nFileSizeHigh && !data.nFileSizeLow)
            DeleteFileW(path);
    }
}
