# TiCap for macOS

This preview targets macOS 14 or later. Use Xcode 15.3 or newer, CMake 3.20+ and Ninja. From the repository root, build a universal app for Apple silicon and Intel.

```sh
cmake --preset dev -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build --preset dev
```

The `dev` preset uses the local build timestamp as the app version. Use `release` in both commands to build with the project version.

Move `bin/TiCap.app` to Applications before opening it. The build uses a local ad hoc signature. Allow screen recording in System Settings when prompted and reopen TiCap.

## Controls and settings

Right-click the toolbar to hide it. Click the menu bar icon or reopen TiCap to bring it back. During recording, clicking the icon brings the timer to that display. Right-click or Control-click the icon to open the menu at any time.

Click the red square to stop and save. Click × to choose **Continue** or **Discard** while recording continues. Discarding deletes this recording and leaves the clipboard unchanged.

Use Language to switch between English and Simplified Chinese. In Settings, click a shortcut and press one or two modifiers with a letter, number, symbol, function key or navigation key. Escape cancels the change. Clear disables a shortcut and Reset restores its default. Global shortcuts do not trigger captures or toggle the toolbar while Settings has focus.

Recording cleanup is off by default. When enabled, TiCap checks the selected folder at launch and moves older TiCap recordings to the Trash. The retention period uses the file's last modification time and defaults to 7 days. Type a value from 1 to 365 or use the Up and Down keys. Subfolders, hidden files, links and read-only files are skipped.

## Code map

Each module declares its interface next to its implementation. [TiCap.h](TiCap.h) holds the shared actions, labels and version lookup.

| # | Area | Entry points |
| --- | --- | --- |
| 1 | App lifecycle, permissions and action routing | [main.m](main.m) |
| 2 | Display snapshots, coordinates and selection | [Desktop.m](capture/Desktop.m), [Selector.m](capture/Selector.m) |
| 3 | Annotations, text editing and undo | [Editor.m](capture/Editor.m) |
| 4 | Recording lifecycle, display changes, streams and MP4 encoding | [Recorder.m](capture/Recorder.m) |
| 5 | Recording filenames and cleanup | [RecordingFiles.m](capture/RecordingFiles.m) |
| 6 | Shared panels, buttons, tooltips and screenshot tool options | [Toolbar.m](ui/Toolbar.m), [ScreenshotTools.m](ui/ScreenshotTools.m) |
| 7 | Menu bar icon and menu items | [StatusMenu.m](ui/StatusMenu.m) |
| 8 | Floating controls, recording timer, border and clipboard feedback | [Controls.m](ui/Controls.m) |
| 9 | Shortcut registration, conflicts and rebinding | [Hotkeys.m](settings/Hotkeys.m) |
| 10 | Preferences window, recording settings and launch at login | [Preferences.m](settings/Preferences.m) |

Selection uses global AppKit points. Only the recorder converts to display-local, top-left coordinates. It combines the selected displays on a serial queue and writes silent H.264 video at up to 1920 × 1080 and 24 fps.

## Checks on a Mac

CI uses the `release` preset with `-DBUILD_TESTING=ON` and runs `ctest --test-dir bin/build --output-on-failure --no-tests=error` after building. The eight suites use synthetic images, hidden text controls and generated video frames. They do not capture the desktop or write to the clipboard.

Both leak tests run 50 rounds after five warmups. Every ten rounds they check that sessions were released and measure file descriptors and memory footprint. For the extended check run `cmake -E env TICAP_LEAK_ROUNDS=500 ctest --test-dir bin/build -R "_leak$" -V --no-tests=error`.

- Test dragging across displays at different scales, Return and Option+Return.
- Drag both live and committed text across displays, then edit, delete and undo. Verify Escape cancels composition or a gesture first. During text entry, one press should keep the text and deselect the tool together.
- Press Return during a mosaic stroke and check the pasted image includes the entire visible stroke.
- Edit and delete text underneath a mosaic, then undo. Check the masked region follows each change.
- Check that the editor, initial timer and completion notices use the display containing most of the capture. For all-display captures they follow the pointer.
- Record a region and verify the pointer appears in the MP4 while the border and timer stay out. Stop from the menu, a shortcut and Control Center.
- Change an unrelated display during recording. Recording should continue until a display in the selected area changes.
