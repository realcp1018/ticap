#include "check.h"
#include "app_messages.h"
#include "capture/mp4_writer.h"
#include "capture/recording_files.h"

extern "C" HWND recordingWindow;
extern "C" BOOL failCapture;

// Stop or interrupt the writer after three complete synthetic frames.
static BOOL testStretchBlt(HDC dc, int x, int y, int w, int h, HDC, int, int, int, int, DWORD) {
    static thread_local int frames;
    if (failCapture && frames == 3)
        return FALSE;
    return PatBlt(dc, x, y, w, h, frames % 2 ? WHITENESS : BLACKNESS) &&
           (++frames != 4 || PostMessageW(recordingWindow, WM_COMMAND, RECORD, 0));
}

// Exercise cursor drawing at a fixed point without querying the user's cursor.
static BOOL testCursorInfo(CURSORINFO *cursor) {
    cursor->flags = CURSOR_SHOWING;
    cursor->hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cursor->ptScreenPos = {16, 16};
    return cursor->hCursor != nullptr;
}

// Substitute only the desktop inputs while compiling the production writer for tests.
#define StretchBlt testStretchBlt
#define GetCursorInfo testCursorInfo
#include "capture/mp4_writer.cpp"
#undef GetCursorInfo
#undef StretchBlt

// Decode the saved H.264 track and inspect luminance away from the cursor.
extern "C" void checkVideo(const WCHAR *path) {
    ComPtr<IMFSourceReader> reader;
    CHECK(SUCCEEDED(MFCreateSourceReaderFromURL(path, nullptr, &reader)));
    constexpr DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    ComPtr<IMFMediaType> type;
    CHECK(SUCCEEDED(reader->GetNativeMediaType(stream, 0, &type)));
    GUID codec;
    UINT32 width, height;
    CHECK(SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &codec)) && codec == MFVideoFormat_H264);
    CHECK(SUCCEEDED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)));
    CHECK(width == 320 && height == 180);
    PROPVARIANT duration = {};
    CHECK(SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                     MF_PD_DURATION, &duration)));
    CHECK(duration.vt == VT_UI8 && duration.uhVal.QuadPart > 0 && duration.uhVal.QuadPart < 100000000);
    CHECK(SUCCEEDED(MFCreateMediaType(type.ReleaseAndGetAddressOf())));
    CHECK(SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)));
    CHECK(SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12)));
    CHECK(SUCCEEDED(reader->SetCurrentMediaType(stream, nullptr, type.Get())));
    LONGLONG previous = -1;
    int frames = 0;
    for (;;) {
        ComPtr<IMFSample> sample;
        DWORD flags;
        LONGLONG time;
        CHECK(SUCCEEDED(reader->ReadSample(stream, 0, nullptr, &flags, &time, &sample)));
        CHECK(!(flags & MF_SOURCE_READERF_ERROR));
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        if (!sample)
            continue;
        CHECK(time > previous && static_cast<ULONGLONG>(time) < duration.uhVal.QuadPart);
        previous = time;
        ComPtr<IMFMediaBuffer> buffer;
        CHECK(SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)));
        BYTE *data;
        DWORD length;
        CHECK(SUCCEEDED(buffer->Lock(&data, nullptr, &length)) && length >= width * height);
        CHECK(frames % 2 ? data[width / 2] > 200 : data[width / 2] < 48);
        CHECK(SUCCEEDED(buffer->Unlock()));
        ++frames;
    }
    CHECK(frames >= 3);
}

// Exercise the deletion predicate with synthetic metadata, never the user's files.
extern "C" void testRecordingCleanup(void) {
    WIN32_FIND_DATAW file = {};
    wcscpy_s(file.cFileName, L"TiCap-20260102-030405-006.mp4");
    file.ftLastWriteTime = {9, 1};
    constexpr ULONGLONG cutoff = (1ULL << 32) + 10;
    CHECK(expiredRecording(file, cutoff));
    CHECK(!expiredRecording(file, cutoff - 1));
    CHECK(!expiredRecording(file, cutoff - 2));
    file.ftLastWriteTime = {};
    CHECK(!expiredRecording(file, cutoff));
    file.ftLastWriteTime = {9, 1};
    const DWORD protectedFiles[] = {FILE_ATTRIBUTE_DIRECTORY, FILE_ATTRIBUTE_REPARSE_POINT,
                                    FILE_ATTRIBUTE_READONLY, FILE_ATTRIBUTE_HIDDEN, FILE_ATTRIBUTE_SYSTEM};
    for (DWORD attribute : protectedFiles) {
        file.dwFileAttributes = attribute;
        CHECK(!expiredRecording(file, cutoff));
    }
    file.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
    const WCHAR *otherFiles[] = {L"family.mp4", L"TiCap-20260102-030405-00x.mp4",
        L"TiCap-20260102-030405-006.mp4.bak", L"TiCap-20260102-030405.mp4"};
    for (auto name : otherFiles) {
        wcscpy_s(file.cFileName, name);
        CHECK(!expiredRecording(file, cutoff));
    }
}

// Cover the minimum size before and after scaling, odd pixels and portrait video.
extern "C" void testRecordingSize(void) {
    CHECK(!recordingSize({0, 0, 15, 100}).cx);
    CHECK(!recordingSize({0, 0, 3840, 30}).cx);
    SIZE size = recordingSize({-20, -10, -4, 7});
    CHECK(size.cx == 16 && size.cy == 16);
    size = recordingSize({-1920, 0, 1920, 2160});
    CHECK(size.cx == 1920 && size.cy == 1080);
    size = recordingSize({0, 0, 1080, 1920});
    CHECK(size.cx == 606 && size.cy == 1080);
}

// Only give the real cleanup path a unique file created inside the test directory.
static void checkOutput(HRESULT result, bool content, bool keep) {
    WCHAR path[MAX_PATH];
    CHECK(GetTempFileNameW(L".", L"tic", 0, path));
    if (content) {
        HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(file != INVALID_HANDLE_VALUE);
        DWORD written;
        CHECK(WriteFile(file, "x", 1, &written, nullptr) && written == 1);
        CHECK(CloseHandle(file));
    }
    discardIncompleteRecording(path, result);
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (keep) {
        CHECK(GetFileAttributesExW(path, GetFileExInfoStandard, &data));
        CHECK(data.nFileSizeLow == 1 && !data.nFileSizeHigh);
        CHECK(DeleteFileW(path));
    } else {
        CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
    }
}

// Stop before opening an encoder, then check cancellation and failed finalization.
extern "C" void testRecordingStop(void) {
    Recording job = {};
    wcscpy_s(job.path, L".");
    job.stop = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    CHECK(job.stop);
    CHECK(saveVideo(&job) == S_FALSE);
    CHECK(!wcscmp(job.path, L"."));
    CloseHandle(job.stop);
    checkOutput(S_FALSE, true, false);
    checkOutput(E_FAIL, false, false);
    checkOutput(E_FAIL, true, true);
    checkOutput(S_OK, true, true);
}
