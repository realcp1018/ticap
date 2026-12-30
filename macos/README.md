# TiCap for macOS

This preview targets macOS 14 or later. Use Xcode 15.3 or newer, CMake 3.20+ and Ninja. From the repository root, build a universal app for Apple silicon and Intel.

```sh
cmake --preset dev -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build --preset dev
```

The `dev` preset uses the local build timestamp as the app version. Use `release` in both commands to build with the project version.

Move `bin/TiCap.app` to Applications before opening it. The build uses a local ad hoc signature. Allow screen recording in System Settings when prompted and reopen TiCap.

## Code map

| # | Area | Entry points |
| --- | --- | --- |
| 1 | Menu bar, permissions, clipboard and shutdown | [main.m](main.m) |
| 2 | Display snapshots, coordinates and selection | [Desktop.m](capture/Desktop.m), [Selector.m](capture/Selector.m) |
| 3 | Annotations, undo and tool placement | [Editor.m](capture/Editor.m) |
| 4 | ScreenCaptureKit streams and MP4 encoding | [Recorder.m](capture/Recorder.m) |
| 5 | Floating toolbar, recording timer and border | [Controls.m](ui/Controls.m) |
| 6 | Shortcuts, preferences and launch at login | [Preferences.m](settings/Preferences.m) |

Selection uses global AppKit points. Only the recorder converts to display-local, top-left coordinates. It combines the selected displays on a serial queue and writes silent H.264 video at up to 1920 × 1080 and 24 fps.

## Checks on a Mac

CI uses the `release` preset with `-DBUILD_TESTING=ON` and runs `ctest --test-dir bin/build --output-on-failure --no-tests=error` after building. The tests use synthetic images and start no screen streams.

- Test dragging across displays at different scales, Return and Option+Return.
- Check text input, undo and clipboard output. Verify Escape cancels composition or a gesture first. During text entry, one press should keep the text and deselect the tool together.
- Record a region and verify the pointer appears in the MP4 while the border and timer stay out. Stop from the menu, a shortcut and Control Center.
