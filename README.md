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

Double-click `ticap.exe` to open the floating toolbar. Installation is optional.

<p align="center">
  <img src="docs/images/toolbar.png" alt="TiCap toolbar with the screenshot button on the left and the record button on the right" width="99">
</p>

- **Take a screenshot** by clicking the camera and dragging to select an area. You can circle a detail, draw an arrow, add a note, or pixelate text. Click the check mark to copy the image.
- **Record your screen** by clicking the round button on the right and dragging to select an area. Release the mouse to start. Click the red square next to the timer to stop and save.
- **Cancel a recording** by clicking × on the timer. Recording continues while you decide. Choose **Continue** to return to the timer or **Discard** to delete this recording and leave the clipboard unchanged.

![A dashed border marks the recording area, with the timer and stop button above it](docs/images/recording.png)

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

When a new version is available, download `ticap.exe` from [Releases](https://github.com/realcp1018/ticap/releases). If you have TiCap installed, open the new file and confirm the update. TiCap keeps your settings.
