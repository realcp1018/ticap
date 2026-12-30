# TiCap for Windows

Start with [main.c](main.c). `wWinMain` handles single-instance startup, installation decisions, and the message loop. `windowProc` routes commands. [app_messages.h](app_messages.h) documents message parameters and lifetimes. Each module’s public declarations live in the matching header beside its implementation.

## Where to make changes

| # | Task | Entry points |
| --- | --- | --- |
| 1 | Screen dimming, region selection, Enter and Alt+Enter | [capture/selection.c](capture/selection.c) shares `selectDesktop`, `selectProc`, `invalidateDrag`, `drawPreview`, and `finish` between screenshots and recordings. |
| 2 | Recording lifecycle, display changes, shutdown and sign-out | [capture/recording_session.c](capture/recording_session.c) owns the stop event, worker handle, and snapshot of displays in the recording area. |
| 3 | Output dimensions, frame capture, H.264 encoding and MP4 finalization | See `recordingSize`, `capture`, and `recordVideo` in [capture/mp4_writer.cpp](capture/mp4_writer.cpp). |
| 4 | Folder limits, filenames and retention | See `recordingFolderFits`, `prepareRecordingPath`, and `cleanRecordings` in [capture/recording_files.cpp](capture/recording_files.cpp). |
| 5 | Floating toolbar, tray menu, recording timer and dashed border | See [ui/toolbar.c](ui/toolbar.c), [ui/tray.c](ui/tray.c), and [ui/record_overlay.c](ui/record_overlay.c). The toolbar and selection hint share [ui/toolbar_style.h](ui/toolbar_style.h). |
| 6 | Clipboard access and completion notices | See `publishClipboard`, `showCaptureSuccess`, and `showRecordingResult` in [ui/capture_result.c](ui/capture_result.c). |
| 7 | Preferences, folder picker and hotkey registration | [settings/settings.c](settings/settings.c) manages preferences and the dialog. [settings/hotkeys.c](settings/hotkeys.c) handles registration and rollback, keeping saved combinations separate from active ones. |
| 8 | Installation, in-place updates and removal | [install/dialogs.c](install/dialogs.c) handles user choices. [install/install.c](install/install.c) compares versions, replaces files, and rolls back failed updates. |
| 9 | Dialogs, controls, icons and localization | See [resources/ticap.rc](resources/ticap.rc), [resources/resource.h](resources/resource.h), [ui/dialog_controls.c](ui/dialog_controls.c), and [language.h](language.h). |
| 10 | Screenshot editing and undo | [capture/screenshot_editor.c](capture/screenshot_editor.c) owns the annotation bitmap and history. [ui/screenshot_tools.c](ui/screenshot_tools.c) handles the two toolbar rows, tooltips and monitor placement. |

## Selection and painting

Both capture modes use the same frozen desktop bitmap. Draw the shade, border, and hint only on the preview. Coordinates are physical pixels with exclusive right and bottom edges. `finish` converts the selection to virtual desktop coordinates before handing it to the recorder.

During a drag, `invalidateDrag` marks the strips swept by the moving edges, including the previous border. A diagonal drag can leave an L-shaped update region. Keep the clip region supplied by `BeginPaint` intact when copying pixels. `drawPreview` excludes the selection before painting the shade so the interior never goes through a black or dimmed frame.

`lockSelection` starts recordings immediately. For screenshots it keeps the desktop frozen until confirmation. Undo replays the remaining gestures on a single selection-sized bitmap. Escape cancels a gesture in progress first. Otherwise it deselects the active tool, committing any live text in the same step. Only confirmation transfers a bitmap to the clipboard.

## Recording and thread ownership

- The UI thread sends `RECORD_START` synchronously. The receiver copies the rectangle immediately. The recording worker posts `RECORD_READY` when the UI can show the recording controls. Initialization failure or early cancellation may skip that message.
- After requesting a stop, wait for `RECORD_DONE` before releasing handles, publishing the file to the clipboard, and restoring the toolbar. The worker uses Media Foundation to create and close the stream. Close the stream before deleting an empty output or sharing a completed file.
- Use `recordingSize` in both the selector and encoder. Use `recordingFolderFits` in both the folder picker and recording path preparation.

## Verifying changes

To run the CI tests, configure with `cmake --preset release -DBUILD_TESTING=ON`, build the release preset, then run `ctest --test-dir bin/build --output-on-failure --no-tests=error`. The tests use synthetic images and temporary files.

1. From a Visual Studio Developer PowerShell at the repository root, run `cmake --preset dev`, then `cmake --build --preset dev`. The `dev` preset uses the local build timestamp as the version. The `release` preset uses the project version. Both write `bin/ticap.exe`.
2. Add new source files to [CMakeLists.txt](../CMakeLists.txt). For consumers of the generated `ticap_version.h`, also update `OBJECT_DEPENDS`. Run an incremental build and compare versions in the EXE, tray menu, Settings, and update dialog.
3. For selection changes, test both capture modes. Grow and shrink a selection, cross the drag origin, and try both directions on offset monitors. Check for flicker and stale borders, retry a region that is too small, and verify single-display and all-display shortcuts.
4. For recording and installation changes, check cancellation before the first frame, exclusion of the recording border, hotkey conflicts, and preference retention across updates.
