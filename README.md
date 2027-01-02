<h1 align="center">
  <img src="docs/images/logo.png" alt="" width="96" height="96"><br>
  TiCap
</h1>

<p align="center">
  English | <a href="README_zh.md">简体中文</a>
</p>

**TiCap (Tiny Capture)** is a lightweight screenshot and screen recording app for Windows. It works offline, needs no account, and has no ads.

TiCap copies each screenshot or recording by default. **Switch back to your chat and press `Ctrl+V` to paste it.**

![TiCap's screenshot toolbar with separate rectangle and ellipse buttons and the arrow tool selected. On a sample boarding pass, the passenger name is pixelated and a red arrow points to the circled gate B12.](docs/images/screenshot.png)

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

- **Take a screenshot** by clicking the camera and dragging to select an area. Drag the green handles to resize the selection. Choose **Rectangle**, **Ellipse**, or **Arrow** on the toolbar. Set the line width and color in the options bar, then drag to draw. You can also add text or pixelate sensitive details. Click the check mark to copy the screenshot.
- **Take a scrolling screenshot** by clicking the icon next to the text tool before adding annotations. Move the pointer into the selection and scroll up, down, left or right with your mouse or trackpad. The first successful match sets the direction. If you scroll too far, scroll back until the content overlaps the preview, then continue in the original direction. Click the check mark to finish and copy the image.
- **Record your screen** by clicking the round button on the right and dragging to select an area. Release the mouse to start. A blinking dashed border marks the recording area. Click the red square next to the timer to stop and save.
- **Record audio** by turning on **Settings → Recording → Record audio with screen recordings**. TiCap mixes system audio and your microphone into the same MP4. Audio is off by default. Click the speaker on the timer to mute or unmute just the current recording.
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
<summary>Screenshot editing tips</summary>

- Hold `Shift` while drawing an arrow to snap it to 45° increments.
- With the text tool selected, click existing text to edit it or drag its border to move it. Click a blank spot inside the selection to add another text box.
- While typing, `Enter`, `Shift+Enter`, `Ctrl+Enter`, and `Alt+Enter` all start a new line. Press `Esc` to keep the text and exit the text tool.
- If you’re dragging, drawing, or composing text with an input method, `Esc` cancels that action first.
- The options row hides when you start an annotation. Keep drawing with the same style or click the active tool to show its options again.
- When no edit is in progress, press `Esc` to clear the selection and annotations and select a new area.

</details>

## Updates

Use the same installation method for updates. To switch between EXE and MSI, uninstall TiCap first.

**EXE** users can download `ticap.exe` from [Releases](https://github.com/realcp1018/ticap/releases). If you have TiCap installed, open the new file and confirm the update. TiCap keeps your settings.

**MSI** users can double-click the new `ticap-x64.msi`, check both versions and click **Update now**. TiCap closes automatically and restarts after the update. If TiCap can't close, finish any screenshot or recording and close Settings before trying again. If you're upgrading from 1.2.0, quit TiCap from the system tray first.

To uninstall the MSI version, search for TiCap under **Apps** in Windows Settings. Your preferences and recordings are kept.
