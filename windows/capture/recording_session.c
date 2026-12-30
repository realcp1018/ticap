#include "recording_session.h"
#include <commctrl.h>
#include "app_messages.h"
#include "language.h"
#include "mp4_writer.h"
#include "settings/settings.h"
#include "ui/capture_result.h"
#include "ui/record_overlay.h"
#include "ui/tray.h"

static Recording job;
static HANDLE recordingWorker;
static HDSA recordDisplays;
static BOOL displayChanged, discard;
static DWORD recordingStart;
static BOOL showAfterRecording, quitAfterRecording, regionRecording;

// Treat a recording as active until its file has been closed.
BOOL recordingActive(void) {
    return job.stop != NULL;
}

// Save displays intersecting the recording, or count matches after a display change.
static BOOL CALLBACK inspectDisplay(HMONITOR monitor, HDC dc, LPRECT rect, LPARAM matches) {
    (void)dc;
    (void)rect;
    MONITORINFOEXW info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, (MONITORINFO *)&info))
        return FALSE;
    if (!matches)
        return DSA_AppendItem(recordDisplays, &info) != DSA_ERR;
    for (int i = 0; i < DSA_GetItemCount(recordDisplays); ++i) {
        MONITORINFOEXW *saved = DSA_GetItemPtr(recordDisplays, i);
        if (EqualRect(&info.rcMonitor, &saved->rcMonitor) && !lstrcmpW(info.szDevice, saved->szDevice)) {
            ++*(int *)matches;
            return TRUE;
        }
    }
    return FALSE;
}

// Start a worker after the selection window and the toolbar have disappeared.
static void startRecording(HWND hwnd, RECT area, BOOL restore) {
    if (IsWindowVisible(hwnd))
        ShowWindow(hwnd, SW_HIDE);
    job.toolbar = hwnd;
    job.area = area;
    lstrcpyW(job.path, recordingFolder());
    showAfterRecording = restore;
    displayChanged = FALSE;
    discard = job.fileCreated = FALSE;
    recordingStart = GetTickCount();
    job.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    recordDisplays = DSA_Create(sizeof(MONITORINFOEXW), 2);
    if (job.stop && recordDisplays && EnumDisplayMonitors(NULL, &area, inspectDisplay, 0) &&
        DSA_GetItemCount(recordDisplays)) {
        HRESULT hr = initializeRecorder();
        if (FAILED(hr)) {
            SendMessageW(hwnd, RECORD_DONE, (WPARAM)hr, 0);
            return;
        }
        recordingWorker = CreateThread(NULL, 0, recordVideo, &job, 0, NULL);
    }
    if (!recordingWorker) {
        DSA_Destroy(recordDisplays);
        recordDisplays = NULL;
        if (job.stop)
            CloseHandle(job.stop);
        job.stop = NULL;
        if (restore)
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        MessageBoxW(hwnd, UI("无法启动录屏。", "Could not start recording."), L"TiCap", MB_ICONWARNING);
        return;
    }
    updateTray(TRUE);
}

// Restore the toolbar only after the writer has finalized the MP4 file.
static void recordingDone(HWND hwnd, HRESULT result) {
    hideRecordingControls();
    if (recordingWorker)
        CloseHandle(recordingWorker);
    recordingWorker = NULL;
    DSA_Destroy(recordDisplays);
    recordDisplays = NULL;
    CloseHandle(job.stop);
    job.stop = NULL;
    updateTray(FALSE);
    if (discard) {
        if (job.fileCreated && !DeleteFileW(job.path) && GetLastError() != ERROR_FILE_NOT_FOUND)
            MessageBoxW(hwnd, UI("录屏已取消，但无法删除本次录屏文件。", "Recording canceled, but the video file could not be deleted."),
                        L"TiCap", MB_ICONWARNING);
        else
            showCaptureSuccess(job.area, UI("已取消录屏", "Recording canceled"), 1500);
    } else
        showRecordingResult(hwnd, job.area, job.path, result, displayChanged, copyVideoEnabled());
    if (quitAfterRecording)
        DestroyWindow(hwnd);
    else if (showAfterRecording)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
}

// Reveal the timer without restarting the recording or its border.
void revealRecordBar(void) {
    showRecordBar(job.toolbar, job.area, job.stop, recordingStart);
}

// Keep the UI in charge of the recording handles and overlay lifetime.
void handleRecordingMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case RECORD_START:
        if (!job.stop) {
            regionRecording = HIWORD(wp);
            startRecording(hwnd, *(RECT *)lp, LOWORD(wp));
        }
        break;
    case RECORD_READY:
        recordingStart = (DWORD)wp;
        if (regionRecording && job.stop && WaitForSingleObject(job.stop, 0) == WAIT_TIMEOUT)
            showRecordBorder(job.area, recordDisplays);
        revealRecordBar();
        break;
    case RECORD_DONE:
        if (job.stop)
            recordingDone(hwnd, (HRESULT)wp);
        break;
    }
}

// Stop only when a display intersecting the recording has changed.
void checkRecordingDisplays(HWND hwnd) {
    if (job.stop && WaitForSingleObject(job.stop, 0) == WAIT_TIMEOUT) {
        int matches = 0;
        if (!EnumDisplayMonitors(NULL, &job.area, inspectDisplay, (LPARAM)&matches) ||
            matches != DSA_GetItemCount(recordDisplays)) {
            displayChanged = TRUE;
            SendMessageW(hwnd, WM_COMMAND, RECORD, 0);
        }
    }
}

// Request asynchronous finalization before restoring the toolbar or exiting.
void stopRecording(UINT command) {
    if (command == QUIT)
        quitAfterRecording = TRUE;
    if (!job.stop || WaitForSingleObject(job.stop, 0) != WAIT_TIMEOUT)
        return;
    discard = command == DISCARD_RECORDING;
    SetEvent(job.stop);
    hideRecordingControls();
}

// Give the writer up to three seconds during a confirmed shutdown or logoff.
void endRecordingSession(void) {
    if (job.stop) {
        SetEvent(job.stop);
        if (recordingWorker)
            WaitForSingleObject(recordingWorker, 3000);
    }
}
