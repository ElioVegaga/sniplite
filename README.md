<div align="center">

<img src="pics/icon.png" width="96" alt="sniplite icon">

# sniplite

**A tiny, fast screenshot and pin tool, with its core written in assembly**

[![English](https://img.shields.io/badge/English-1677e5?style=flat-square)](README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](docs/README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](docs/README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](docs/README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](docs/README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](docs/README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](docs/README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](docs/README.es.md)

[![version](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=version&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![system](https://img.shields.io/badge/system-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#download) [![license](https://img.shields.io/badge/license-MIT-3b82f6?style=flat-square)](LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly repository of the week" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly repository of the day" width="250" height="55"></a>

[**Download**](#download) | [Default shortcuts](#default-shortcuts) | [FAQ](#faq)

<img src="pics/demo-edit.png" alt="Select an area and draw circles, arrows, text and numbers right on it" width="66%">
<br>
<img src="pics/demo-select.png" alt="Before a capture, the window or control under the mouse is found for you; the magnifier shows pixels and colors" width="32.5%"> <img src="pics/demo-pin.png" alt="Pin a screenshot or text on top of the screen; the wheel zooms" width="32.5%">
<br>
<img src="pics/demo-ocr.png" alt="Read the text of what you select; a table keeps its columns" width="66%">
<br>
<img src="pics/demo-long.png" alt="Scroll a page and it is stitched into one long screenshot" width="66%">

</div>

## Features

- **Fast**: press F1 to start a capture
- **Light**: about 410 KB, nothing else to install; the capture and drawing core is written in assembly
- **Pins**: pin a screenshot on top of every other window, so it stays in view while you work
- **Complete**: screenshots, pins, arrows, text, mosaic, spotlight, magnifier: it is all there
- **Text recognition**: read the text in a capture, tables included; an optional module that runs entirely on your computer
- **Long screenshots**: the page is scrolled for you and stitched together as it goes
- **Record**: select an area and press Ctrl+Shift+R to record it with the pointer into an MP4 (H.264, 30 fps); pause from the bar; the tray menu, or a hotkey you set on the Hotkeys page of Settings, starts a recording straight after you pick the area
- **Clean**: no ads, open source, no logs, no data collected
- **Multilingual**: 8 languages, following Windows unless you pick one

## Download

Get the latest installer from [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

The standard portable is `sniplite_<version>_portable_x64.exe`. For offline text recognition, run `sniplite_<version>_portable_with_OCR_x64.exe` from a writable folder. It creates the `ocr/` folder on first use. You can also extract the EXE with 7-Zip and run the `sniplite.exe` inside.

> [!TIP]
> The icon is at the right end of the taskbar; click the small arrow there if you do not see it. To keep it in view, search Windows Settings for "Other system tray icons" and turn sniplite on.

## Default shortcuts

| Key | What it does |
| --- | --- |
| **F1** | Capture |
| **Shift+F1** | Quick capture: the screen under the mouse straight into a file (the folder is set in Settings) |
| **C** (while capturing) | Copy the color under the cursor |
| **F3** | Pin the copied image or text to the screen |
| **Shift+F3** | Hide / show all pins |
| **F4** | Capture and read the text (with the text recognition module) |
| **Shift+F4** | Capture and copy the text |
| **Enter** | Copy the capture |
| **Ctrl+S** | Save the capture |
| **Ctrl+T** | Pin the capture to the screen |
| **Middle click** | Pin the capture to the screen |
| **Ctrl+O** | Recognize the text of the selection |
| **Ctrl+Shift+C** | Copy the text of the selection |
| **Ctrl+L** | Long screenshot: scrolls automatically, click the status text to pause |
| **Ctrl+R** | Type in the selection's position and size, or pick a preset |
| **Ctrl+Shift+G** | Open the recording bar in animated GIF mode |
| **Ctrl+Shift+R** | Open the recording bar (MP4, WMV, or GIF); Enter starts and Esc cancels before starting |
| **Ctrl+Shift+P** | Pause or resume while recording; the paused time is left out of the video |
| **Shift+F10** | Open More actions after selecting a region |
| **Tab / Shift+Tab** | Move between the toolbar buttons after selecting a region. Enter or Space activates the focused button. |
| **Esc** | Cancel the capture |
| **Arrow keys**, **W A S D** | Move the cursor or the selection by one pixel; with Shift, by ten |
| **Wheel** | Capturing: pick a bigger or smaller window; on a pin: zoom |
| **Double-click** | Close a pin |

Click a tool on the main toolbar to draw with it. Its second toolbar lets you switch between shapes or pens. For lines and arrows, click the line preview between the width and color controls. Choose a straight line, tapered arrow or uniform arrow in a solid, dashed or dotted style. Settings → Capture lets you choose whether each group remembers its tool.

The three dots select preset sizes. Drag the slider to their right or use the wheel for a custom pixel size. In the image editor, use Ctrl + wheel over the image.

A click on the size label above a selection opens the same box: the position and size in pixels, as `sniplite capture --rect` takes them, and presets such as 1920 × 1080.

With no tool chosen, anything drawn on a capture can be dragged to another place; with the text tool, a click on a text types into it and a drag moves it.

Rectangle and ellipse have **Outline** and **Solid fill** buttons at the right of the property bar. Choose a style before drawing, or select a shape to change it; color and fill changes can be undone. Right-click any of the eight swatches to change its color. To sample from the screenshot, select a swatch, click the eyedropper on the right and click a pixel. Esc or a right-click cancels sampling. The magnifier uses the selected color for its border. You can drag its source and enlarged view separately.

While typing a text, the arrow keys, Home, End and a click move the caret; Shift or a drag selects, and what you type replaces the selection.

With a pin focused, press Space or right-click and choose **Edit image**. Enter applies the changes to the pin and copies the result. Ctrl+T applies the changes to the pin only. Use Ctrl+T to pin a new capture directly and keep your clipboard. Outside a capture, F3 pins the current clipboard.

Capture and copy has no key until you set one on the Hotkeys page of Settings: with it, a selection is copied as soon as the mouse lets go of it, with no tool bar in between. The color picker has no key either until you set one there; it is also in the tray menu, and `sniplite pick` opens it. A click copies the color under the cursor as #RRGGBB, Shift switches between that and R, G, B, and Esc or a right click closes it.

To include controls exposed through Windows UI Automation when selecting an area, choose **Windows and UI elements** under **Settings → Capture → Detect**. Then hover over the target and use the wheel to cycle through the detected areas.

## FAQ

**How big is it?**

Tiny: under 1 MB.

**Why is it so fast?**

The parts that have to be fast (capture, composition, drawing and the capture overlay) are written in x86-64 assembly and the rest in C, with no C runtime. A screenshot is read straight from the graphics card and handed to Windows to compose on the GPU, which is much faster than the usual ways of capturing the screen on Windows.

**How does it compare with other tools?**

| Tool | Download | Memory when idle | Hotkey to ready |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | not measured |
| ShareX 22.4.0 | 139 MB | 58 MB | not measured |

<sub>This is an informal test, for reference only.</sub>

**How do I get the text out of a screenshot?**

Select an area and choose **Recognize text**, or press Ctrl+O: the text appears in a panel beside the selection, where you can select, edit and copy it. A table keeps its columns and pastes into a spreadsheet as cells, or as Markdown if you prefer. Ctrl+Shift+C copies the text straight away. It needs the text recognition module (12 MB; PaddleOCR PP-OCRv6 models on ONNX Runtime, running entirely on your computer): install it in Settings → OCR, tick it in the installer, or use the portable version with OCR. The text actions appear on the toolbar once the module is installed. F4 and Shift+F4 start a capture that reads or copies the text right away.

**How do I take a long screenshot?**

Select the area and press Ctrl+L: sniplite scrolls the page for you and stitches it as it goes. Click the status text on the bar to pause or resume, or scroll the page yourself. A strip beside the area shows the result so far. Enter copies it and Esc cancels; you can also save it, pin it or read its text.

Click the pencil on the long screenshot bar to edit the stitched image. Use the wheel to pan vertically and hold Shift to pan horizontally. Changing the view merges its annotations into the working copy, so Undo applies to the current view. Saving keeps the full image dimensions.

**How do I record the screen?**

Choose MP4 (H.264), WMV (WMV9), or GIF on the recording bar, or set your default in Settings → Recording. Ctrl+Shift+G opens the bar directly in GIF mode.

Select an area and press Ctrl+Shift+R (or Ctrl+Shift+G for GIF): a hollow frame lets you adjust the region and the recording bar gives quick toggles for format (MP4 / WMV / GIF), frame rate, audio source for MP4 (Off / System / Mic / Both), mouse cursor, click highlights, and a 3-second countdown. Press Enter or click Start to begin (click the countdown badge or press Enter to skip it). While recording, the draggable bar shows elapsed time, format, and live file size, with one-click toggles for cursor, mute, pause (`Ctrl+Shift+P`), discard, or stop. Settings → Recording has a separate **Recording save location** (leave it empty to use the default save location); the folder is created when it is gone. Recording prefers DXGI Desktop Duplication (falling back to GDI if unavailable) with Media Foundation (H.264/AAC MP4 or WMV9) or incremental dirty-rect WIC animated GIF output, needs Windows 10 or 11 and covers one monitor at a time; content protected by the hardware (some players, DRM video) shows as black. All recording UI overlays are excluded from the capture.

**How do I pick a color?**

Open the color picker from the tray menu or run `sniplite pick`. Its shortcut is unset by default. To use F2, assign it in **Settings → Hotkeys**. Click to copy a color and keep picking. Shift switches between `#RRGGBB` and `R, G, B`. Esc or a right click closes it. During a capture, C copies the color under the cursor. Built-in editor shortcuts can be reassigned in Settings → Hotkeys → Built-in shortcuts.

**Where are my captures saved?**

Ctrl+S opens the save dialog in the folder you last saved to; the first time, or if that folder is gone, in the default save location if you changed it, else in Pictures. Quick captures (Shift+F1) go straight into the default save location, which is the desktop until you change it on the Capture page of Settings. Tick "Also save each capture as a file" there, and every capture you copy or pin goes into that folder too. Under File name format, on the same page, you pick how the files are named, from a few patterns with the date and time. Tick "Start the file name with:" below it, and each name begins with the program whose window you captured, as in `Obsidian_sniplite_2026-12-03_10-15-00.png`, or with that window's title, as you choose in the list under it.

**What if the hotkeys get in the way of a game?**

On the Hotkeys page of Settings, tick "Leave the hotkeys to full-screen apps (like games)": while a program that fills its screen is in front, sniplite lets go of its hotkeys and the keys reach that program; they come back when you switch away. Programs that do not run full screen can be added under "Leave the hotkeys to": click Manage, then New to type a file name such as `game.exe`, or Browse to pick the program. Or choose Disable hotkeys in the tray menu: every hotkey is let go until you choose it again.

**How much memory does it use?**

About 50 MB most of the time, nearly all of it held by the graphics driver, and a little more right after a capture. To use less, choose Low memory on the Capture page of Settings: about 2 MB, with slower captures.

**Can it open straight into a capture, like QQ, and quit afterwards?**

Tick "Capture on opening, quit when done" on the General page of Settings. Then opening sniplite starts a capture at once, and sniplite quits when it is done (after its pins are closed). Started with Windows, it still stays in the tray; hold Shift while opening it for Settings. `sniplite capture --once` does the same from the command line.

**What does it leave on my computer?**

sniplite installs for the current user. The installed edition appears in the Windows Settings app list. Preferences are stored in `sniplite.ini`. Delete this file to restore the defaults.

**How do I change the language?**

sniplite follows the language of Windows. To use another, open Settings from the tray icon and pick it under Language.

**How do I update?**

Once a day sniplite asks GitHub whether there is a newer version. If there is, a notification appears at the bottom right, and opens the update page. Updates use the installer from the official GitHub release. You can also download it from Releases. Only the version number is checked and nothing is uploaded; you can turn this off in Settings. The portable versions do not look for updates: get the new one from [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

**How do I uninstall it?**

Choose Uninstall sniplite from the Start menu, or uninstall sniplite from Windows Settings. This removes the program, its shortcuts and its settings file in the installation folder. Other files you placed there are kept.

**Is there a command line?**

Run `sniplite.exe help` to see the commands. The portable EXE supports them on its own. Installed copies also include `sniplite.com` for interactive terminals.

## Settings

<img src="pics/ui/en.png" alt="Color picker preferences">

## Build it yourself

Install [w64devkit](https://github.com/skeeto/w64devkit) (or another MinGW-w64), add its `bin` folder and the [NSIS 3 Unicode](https://nsis.sourceforge.io/) compiler to PATH and run `build.bat`; the programs appear in the `build` folder. The source is in `src`: the fast parts are assembly files (`.S`), assembled by gcc with the GNU assembler, the rest is C (`.c`). No C runtime is linked, only the system libraries that come with Windows.

## License

[MIT](LICENSE)

## Third-party open source

sniplite itself uses nothing but the system libraries of Windows. The optional text recognition module is the work of others, passed on unchanged with their licenses (they, or links to them, are in the module's `ocr` folder and on the [module's release page](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)):

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0, Copyright (c) Microsoft Corporation, MIT License
- The [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) runtime 14.51.36247 that ONNX Runtime needs (`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`), Copyright (c) Microsoft Corporation, not open source: redistributed under Microsoft's [license terms](https://visualstudio.microsoft.com/license-terms/)
- The PP-OCRv6 models of [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR), Copyright (c) PaddlePaddle Authors, Apache License 2.0
- Their ONNX form comes from [RapidOCR](https://github.com/RapidAI/RapidOCR), Apache License 2.0
