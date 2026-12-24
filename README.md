# TapDeck

Move, snap and minimize windows with two fingers on your touchpad. Free, for Windows 10 and 11.

A see-through preview springs to where the window will land, and the window glides after it when you lift your fingers.

![TapDeck snapping, maximizing and minimizing a window with two-finger swipes](docs/overview.gif)

## Download

1. Get **TapDeck.zip** from the [latest release](../../releases/latest).
2. Right-click it, choose **Extract All**, and open **TapDeck.exe**. There is nothing to install.
3. Look for the TapDeck icon near the clock. Choose **Play demo** to see it in action.

Windows may say "Windows protected your PC", because the app isn't code-signed. Choose **More info > Run anyway**, or build it yourself from the code here.

**You need:** 64-bit Windows 10 or 11 and a Precision Touchpad (check Settings > Bluetooth & devices > Touchpad).

## Learn the gestures

Every gesture uses **two fingers on the touchpad**. What it does depends on where the cursor is, so point first, then swipe.

**Try this first:** put the cursor on the top bar of any window, swipe left with two fingers, and lift them. The window glides to the left half. Swipe left again to put it back.

- **Nothing happens until you lift your fingers.** You can change direction halfway and the preview follows.
- **Changed your mind?** Slide back to where you started, or press Esc.

The pictures below are illustrations of each gesture.

### On a window's title bar

<table>
<tr>
<td width="50%" valign="top"><b>Swipe left or right</b><br>Half of the screen<br><br><img src="docs/title-half.gif" alt="Swipe left or right: Half of the screen"></td>
<td width="50%" valign="top"><b>Swipe diagonally</b><br>Quarter of the screen<br><br><img src="docs/title-quarter.gif" alt="Swipe diagonally: Quarter of the screen"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Swipe up, or pinch out</b><br>Maximize<br><br><img src="docs/title-maximize.gif" alt="Swipe up, or pinch out: Maximize"></td>
<td width="50%" valign="top"><b>Swipe down</b><br>Minimize<br><br><img src="docs/title-minimize.gif" alt="Swipe down: Minimize"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Pinch in</b><br>Close<br><br><img src="docs/title-close.gif" alt="Pinch in: Close"></td>
<td width="50%" valign="top"><b>Same swipe again</b><br>Back to the original size<br><br><img src="docs/title-restore.gif" alt="Same swipe again: Back to the original size"></td>
</tr>
</table>

### On an app's taskbar icon

<table>
<tr>
<td width="50%" valign="top"><b>Swipe up</b><br>Open the minimized window, or bring it to the front<br><br><img src="docs/taskbar-open.gif" alt="Swipe up: Open the minimized window, or bring it to the front"></td>
<td width="50%" valign="top"><b>Swipe down</b><br>Minimize the app's windows<br><br><img src="docs/taskbar-minimize.gif" alt="Swipe down: Minimize the app's windows"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Swipe up and sideways</b><br>Open on that half of the screen<br><br><img src="docs/taskbar-side.gif" alt="Swipe up and sideways: Open on that half of the screen"></td>
<td width="50%" valign="top"><b>Swipe left or right</b><br>Flip through the app's windows<br><br><img src="docs/taskbar-flip.gif" alt="Swipe left or right: Flip through the app's windows"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Pinch out</b><br>Open maximized<br><br><img src="docs/taskbar-maximize.gif" alt="Pinch out: Open maximized"></td>
<td width="50%" valign="top"><b>Pinch in (a big pinch)</b><br>Close the current window<br><br><img src="docs/taskbar-close.gif" alt="Pinch in (a big pinch): Close the current window"></td>
</tr>
</table>

### On empty taskbar space

<table>
<tr>
<td width="50%" valign="top"><b>Swipe down</b><br>Show the desktop<br><br><img src="docs/desktop-show.gif" alt="Swipe down: Show the desktop"></td>
<td width="50%" valign="top"><b>Swipe up</b><br>Bring those windows back<br><br><img src="docs/desktop-back.gif" alt="Swipe up: Bring those windows back"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Swipe left or right</b><br>Next or previous virtual desktop<br><br><img src="docs/desktop-switch.gif" alt="Swipe left or right: Next or previous virtual desktop"></td>
</tr>
</table>

## Control pad

Hold **Ctrl** (left or right) and the touchpad becomes a control pad. Use one finger; let go of the key and it's a normal touchpad again. From the icon near the clock you can choose Right Ctrl only or Right Alt instead, or turn this off.

With Left Ctrl, tapping to Ctrl+click and scrolling to zoom still work. If you often Ctrl+click several links in a row, choose Right Ctrl only.

| Where | What it does |
|---|---|
| Right edge, slide | Volume |
| Left edge, slide | Screen brightness |
| Bottom edge, slide | Skip back or forward in a video |
| Top edge, slide and lift | Notes, Screenshot, Show desktop, Play/Pause, Mute |
| Middle, draw a circle | Task View |

In Chrome, Edge and Brave, the middle does this instead:

| Gesture | What it does |
|---|---|
| Swipe left or right | Previous or next tab |
| Swipe up | New tab |
| Pinch in with two fingers | Close the tab |
| Swipe up-left | Reopen the last closed tab |
| Swipe up-right | Search open tabs |
| Draw a circle | Reload the page |

## Settings

Click the TapDeck icon near the clock to turn gestures on or off, change the space between windows, start with Windows, or play the demo.

## Privacy

TapDeck collects nothing and never goes online. Its settings are kept on your computer.

## Known limits

- Windows that run as administrator can't be moved unless TapDeck runs as administrator too.
- Pinch out maximizes, because Windows has no fullscreen command that works in every app.
- A few unusual apps may not be recognized from their taskbar icon.

Found a problem? Open an issue with your Windows version and the app's name.

## Tuning the animation

Springs have two numbers: `response` (seconds, smaller is faster) and `damping` (1 = no bounce, lower = bouncier).

| What | Where | Values |
|---|---|---|
| Window glide | `src/mover.cpp`, `it.s.tune(...)` | .32, .88 |
| Preview | `src/overlay.cpp`, `preview_.tune(...)` | .30, .84 |
| Tooltip pop | `src/overlay.cpp`, `tipScale_` | .30, .68 |

Swipe distances (in millimetres) are at the bottom of `src/recognizer.h`.

## Build

Double-click `BUILD.bat`. The first time, it downloads a free C++ compiler (WinLibs) with winget.

With MinGW-w64 on Linux: `sh build.sh`

Gesture and spring tests: `g++ -std=c++17 tests/test_logic.cpp -o t && ./t`

## How it works

- `touchpad.cpp` reads finger positions from the touchpad (Raw Input + HID)
- `recognizer.h` turns them into an action
- `overlay.cpp` draws the preview and tooltip on the GPU (Direct2D + DirectComposition)
- `mover.cpp` glides the real window, once per screen refresh
- `taskbar.cpp` finds the app icon under the cursor and its windows (UI Automation)
- `padlogic.h` and `controlpad.h` run the control pad; `controls.cpp` sets volume and brightness
- `main.cpp` finds the title bar and handles the tray icon and settings

## Thanks

Inspired by [Swish](https://highlyopinionated.co/swish/) for macOS. TapDeck is a separate project with its own code and is not affiliated with Swish.

## License

[MIT](LICENSE)
