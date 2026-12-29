#pragma once
#include <windows.h>

#ifdef __cplusplus
#define TICAP_CHECK_HR(call) do { HRESULT result = (call); if (FAILED(result)) return result; } while (0)

HRESULT prepareRecordingPath(WCHAR path[MAX_PATH]);
bool expiredRecording(const WIN32_FIND_DATAW &file, ULONGLONG cutoff);
void discardIncompleteRecording(const WCHAR *path, HRESULT result);

extern "C" {
#endif

// Reserve space for the separator, timestamped MP4 name and terminator.
BOOL recordingFolderFits(const WCHAR *folder);

// Schedule a cleanup of expired recordings in the selected folder.
void cleanRecordings(const WCHAR *folder, DWORD days);

#ifdef __cplusplus
}
#endif
