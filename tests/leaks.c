#include "check.h"
#include "app_messages.h"
#include "capture/mp4_writer.h"
#include "capture/recording_session.h"
#include "settings/settings.h"
#include "ui/capture_result.h"
#include "ui/record_overlay.h"
#include "ui/screenshot_tools.h"
#include "ui/tray.h"
#include <psapi.h>

void testEditor(int command);
DWORD useEnglish = 1;
HWND recordingWindow;
static BOOL discard;
static WCHAR folder[MAX_PATH];

// Keep test recordings out of the user's video folder.
const WCHAR *recordingFolder(void) { return folder; }

// Leave the clipboard untouched even on successful recordings.
BOOL copyVideoEnabled(void) { return FALSE; }

// The message-only owner has no tray icon.
void updateTray(BOOL active) { (void)active; }

// Do not draw recording controls on the desktop.
void showRecordBar(HWND owner, RECT area, HANDLE stop, DWORD start) {
    (void)owner;
    (void)area;
    (void)stop;
    (void)start;
}

// The synthetic recording region needs no border.
void showRecordBorder(RECT area, HDSA displays) {
    (void)area;
    (void)displays;
}

// The test does not create overlay windows.
void hideRecordingControls(void) {}

// Verify finalization and delete only the file created for this recording.
void showRecordingResult(HWND hwnd, RECT area, const WCHAR *path, HRESULT result, BOOL changed, BOOL copy) {
    (void)hwnd;
    (void)area;
    if (result != S_OK)
        fprintf(stderr, "Recording failed: 0x%08lx\n", (DWORD)result);
    CHECK(!discard && result == S_OK && !changed && !copy);
    WIN32_FILE_ATTRIBUTE_DATA data;
    CHECK(GetFileAttributesExW(path, GetFileExInfoStandard, &data) && data.nFileSizeLow);
    CHECK(DeleteFileW(path));
}

// Drive the same worker, stop event and completion handler used by the toolbar.
static void recordOnce(HWND owner) {
    RECT area = {0, 0, 320, 180};
    CHECK(CreateDirectoryW(folder, NULL));
    handleRecordingMessage(owner, RECORD_START, 0, (LPARAM)&area);
    CHECK(recordingActive());
    HANDLE worker = NULL;
    while (recordingActive()) {
        MSG msg;
        CHECK(GetMessageW(&msg, owner, 0, 0) > 0);
        if (msg.message == WM_COMMAND && msg.wParam == RECORD) {
            worker = OpenThread(SYNCHRONIZE, FALSE, (DWORD)msg.lParam);
            stopRecording(discard ? DISCARD_RECORDING : RECORD);
            if (discard)
                stopRecording(RECORD);
        } else if (msg.message == RECORD_READY || msg.message == RECORD_DONE) {
            handleRecordingMessage(owner, msg.message, msg.wParam, msg.lParam);
        }
    }
    CHECK(RemoveDirectoryW(folder));
    // RECORD_DONE can precede release of the worker's USER objects at thread exit.
    CHECK(worker);
    DWORD wait = WaitForSingleObject(worker, 3000);
    CHECK(CloseHandle(worker));
    CHECK(wait == WAIT_OBJECT_0);
}

typedef struct {
    DWORD handles, gdi, user;
    SIZE_T privateBytes;
} Resources;

// Report current allocations and handles, keeping working set diagnostic only.
static Resources sample(int round) {
    HANDLE process = GetCurrentProcess();
    Resources current;
    PROCESS_MEMORY_COUNTERS_EX memory;
    CHECK(GetProcessHandleCount(process, &current.handles));
    SetLastError(ERROR_SUCCESS);
    current.gdi = GetGuiResources(process, GR_GDIOBJECTS);
    CHECK(current.gdi || GetLastError() == ERROR_SUCCESS);
    SetLastError(ERROR_SUCCESS);
    current.user = GetGuiResources(process, GR_USEROBJECTS);
    CHECK(current.user || GetLastError() == ERROR_SUCCESS);
    CHECK(GetProcessMemoryInfo(process, (PROCESS_MEMORY_COUNTERS *)&memory, sizeof(memory)));
    current.privateBytes = memory.PrivateUsage;
    printf("round=%d handles=%lu gdi=%lu user=%lu private=%zu KiB working_set=%zu KiB\n",
           round, current.handles, current.gdi, current.user, current.privateBytes / 1024, memory.WorkingSetSize / 1024);
    fflush(stdout);
    return current;
}

// Warm up one process, then measure repeated captures against the same baseline.
void testLeaks(BOOL recording) {
    WCHAR count[4];
    DWORD length = GetEnvironmentVariableW(L"TICAP_LEAK_ROUNDS", count, ARRAYSIZE(count));
    CHECK(!length || (length < ARRAYSIZE(count) && (!wcscmp(count, L"50") || !wcscmp(count, L"500"))));
    int rounds = length ? _wtoi(count) : 50;
    if (recording) {
        CHECK(SUCCEEDED(initializeRecorder()));
        WCHAR temp[MAX_PATH];
        DWORD n = GetTempPathW(MAX_PATH, temp);
        CHECK(n && n < MAX_PATH);
        CHECK(swprintf_s(folder, MAX_PATH, L"%sTiCap-test-%lu-%llu", temp, GetCurrentProcessId(), GetTickCount64()) > 0);
        recordingWindow = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
        CHECK(recordingWindow);
    }

    enum { warmup = 5, batch = 10 };
    // A 500-recording calibration peaked at +19 handles and +10.2 MiB after warmup.
    DWORD handleLimit = recording ? 32 : 4;
    SIZE_T memoryLimit = (recording ? 16 : 1) * 1024 * 1024;
    printf("%d rounds after %d warmups: growth < %lu handles, < %zu MiB private, no GDI/USER growth\n",
           rounds, warmup, handleLimit, memoryLimit / (1024 * 1024));
    Resources baseline = {0};
    for (int i = 1; i <= warmup + rounds; ++i) {
        if (recording) {
            discard = i == 1;
            recordOnce(recordingWindow);
        } else
            testEditor(i % 2 ? SHOT_COPY : SHOT_CANCEL);
        int round = i - warmup;
        if (round < 0 || round % batch)
            continue;
        // Media Foundation may still be cleaning up its own encoder threads.
        if (recording)
            Sleep(150);
        Resources current = sample(round);
        if (!round) {
            baseline = current;
            continue;
        }
        // Give late encoder threads up to one more second to release USER objects.
        for (int retry = 0; ; ++retry) {
            CHECK(current.handles < baseline.handles + handleLimit);
            CHECK(current.gdi <= baseline.gdi);
            CHECK(current.privateBytes < baseline.privateBytes + memoryLimit);
            if (!recording || current.user <= baseline.user || retry == 10)
                break;
            Sleep(100);
            current = sample(round);
        }
        CHECK(current.user <= baseline.user);
    }

    if (recording) {
        shutdownRecorder();
        CHECK(DestroyWindow(recordingWindow));
    }
}
