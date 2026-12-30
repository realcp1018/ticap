<h1 align="center">
  <img src="docs/images/logo.png" alt="" width="96" height="96"><br>
  TiCap
</h1>

<p align="center">
  English | <a href="README_zh.md">简体中文</a>
</p>

**TiCap (Tiny Capture)** is a lightweight screenshot and screen recording app for Windows. It works offline, needs no account, and has no ads.

TiCap copies each screenshot or recording by default. **Switch back to your chat and press `Ctrl+V` to paste it.**

![TiCap's screenshot toolbar and a sample boarding pass with the passenger name pixelated and a red arrow pointing to the circled gate](docs/images/screenshot.png)

## Getting started

Download either Windows x64 package from [Releases](https://github.com/realcp1018/ticap/releases).

| Installation method | Name in Programs and Features | Getting started |
| --- | --- | --- |
| **EXE** | `TiCap` | Double-click `ticap.exe`. Choose **Install** to set up TiCap or **Not now** to use it without installing it. |
| **MSI** | `TiCap (MSI)` | Double-click `ticap-x64.msi`. Choose whether to create a desktop shortcut, launch at sign-in, and open TiCap after installation. Click **Install**. You can find TiCap by searching the Start menu. |

**Not now** applies only to the current session. While TiCap is running, double-clicking `ticap.exe` again just brings back the toolbar. If you quit TiCap from the system tray, the installation prompt returns the next time you open `ticap.exe`. To install TiCap right away, right-click the tray icon and choose **Settings → Install TiCap…**.

<p align="center">
  <img src="docs/images/toolbar.png" alt="TiCap toolbar with a draggable cat, a camera button and a record button" width="100">
</p>

Drag the cat to move the toolbar. Right-click the toolbar to hide it or choose **Restore default position**.

- **Take a screenshot** by clicking the camera and dragging to select an area. Drag the green handles to resize the selection. You can circle a detail, draw an arrow, add a note, or pixelate text. Click the check mark to copy the image.
- **Record your screen** by clicking the round button on the right and dragging to select an area. Release the mouse to start. A blinking dashed border marks the recording area. Click the red square next to the timer to stop and save.
- **Cancel a recording** by clicking × on the timer. Recording continues while you decide. Choose **Continue** to return to the timer or **Discard** to delete this recording and leave the clipboard unchanged.

![A dashed border marks the recording area. Above it, a red stop button and a cancel button (×) sit beside the timer.](docs/images/recording.png)

TiCap saves recordings as MP4 files in `Videos\TiCap` by default. To change the folder or keyboard shortcuts, right-click the TiCap icon in the system tray and choose **Settings**.

## Keyboard shortcuts

| Action | Default shortcut |
| --- | --- |
| Take a screenshot | `Ctrl+Alt+S` |
| Start or stop recording | `Ctrl+Alt+R` |
| Show or hide the toolbar | `Ctrl+Alt+H` |

<details>
<summary>Full screen, multiple displays, and editing</summary>

- Before dragging, press `Enter` to select the screen under your pointer or `Alt+Enter` to select all screens.
- While editing a screenshot, press `Ctrl+Z` to undo. Hold `Shift` while drawing an arrow to snap it to 45° increments.
- With the text tool selected, click existing text to edit it, drag its border to move it, or click the `×` in the upper-right corner to delete it.
- While typing, press `Enter`, `Alt+Enter`, `Ctrl+Enter`, or `Shift+Enter` to start a new line. Click the checkmark to copy the screenshot.
- With no text box open, press `Enter` to confirm the screenshot.
- While typing, press `Esc` once to keep the text, close the text box, and deselect the text tool. Click a blank area instead to add another text box.
- During input method composition, a drag, or a stroke, `Esc` cancels that action first.
- If a tool is highlighted, `Esc` deselects it and keeps your annotations. With no tool selected, `Esc` clears the selection and annotations. Press it again to exit.

</details>

## Updates

Use the same installation method for updates. To switch between EXE and MSI, uninstall TiCap first.

**EXE** users can download `ticap.exe` from [Releases](https://github.com/realcp1018/ticap/releases). If you have TiCap installed, open the new file and confirm the update. TiCap keeps your settings.

**MSI** users can quit TiCap from the tray, run the newer `ticap-x64.msi`, check both versions and click **Update now**. To uninstall, search for TiCap under **Apps** in Windows Settings. Your preferences and recordings are kept.
