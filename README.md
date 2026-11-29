# OKSnap

**A tiny, fast screen capture tool for Windows 10 and 11.** One 600 KB executable, no installer, no runtime, no network access.
Capture a fixed rectangle, any area, a window, a menu or the whole desktop, then edit, save, copy or print it.
A ruler, a loupe, a color picker and a window inspector are built in.

[Česky](README.cs.md)

![OKSnap main window](docs/screenshots/main-light.png)

## Why OKSnap

OKSnap is inspired by [MWSnap 3](https://github.com/MiDevel/MWSnap) by Mirek Wójtowicz.
For two decades MWSnap was my favorite screen capture tool, but it no longer kept up with today's needs:
a modern look, high-DPI screens and several monitors with different scaling.
OKSnap is written from scratch in C++ and keeps what made MWSnap great: it is small, fast, and every capture is one shortcut away.
If you used MWSnap, you will feel at home, the default shortcuts are the same.

## Download

Get `OKSnap.exe` from [Releases](https://github.com/ffscz/oksnap/releases), put it anywhere and run it. That is all.

Requirements: Windows 11, or Windows 10 version 1703 or later, 64-bit.

## Features

**Capture**
- Five modes, each with a global shortcut: fixed rectangle (with saved sizes), any area, window or menu (hold Ctrl to pick a single control), full desktop, repeat last.
- The screen is frozen when the capture starts, so open menus and drop-down lists stay put while you select.
- All monitors, each with its own scaling. Pixel-exact selection with a magnifier at the cursor, arrow keys move by 1 px, Shift by 10 px.
- Optional delay of 3, 5 or 10 seconds.

**Edit**
- Flip, rotate, add a frame (simple, shaded or button style) or a mouse pointer (21 types).
- Undo and redo, zoom from 10 to 2000 %.

**Save, copy, print**
- PNG, JPEG, BMP, GIF and TIFF with color depth from 1 to 32 bits, JPEG quality and a transparent color.
- Auto save with file name patterns, numbering and date and time.
- Copy as bitmap and PNG. Screenshots are kept out of the clipboard history (Win+V) and the cloud clipboard.
- Open PNG, JPEG, BMP, GIF, TIFF, WebP, JPEG XR and ICO files.
- Print with preview, header and footer.

**Tools**
- Ruler, horizontal or vertical, up to 16,000 px long.
- Loupe from 200 to 1600 %, following the cursor, with a pixel grid.
- Color picker with RGB, HSL, HTML and Delphi notation, system color names and recent colors.
- Window info: title, class, handle, process, styles, DPI and more for any window or control.

![Loupe, color picker and window info](docs/screenshots/tools.png)

**Everywhere**
- Light and dark theme that follows Windows, or set by hand.
- English and Czech, with full help on F1.
- Lives in the notification area, runs once, starts with Windows if you want.

![Dark theme](docs/screenshots/main-dark.png)

## Small and light

Measured on the same PC, idle after start:

| | MWSnap 3 | OKSnap |
|---|---|---|
| Files | 417 KB exe in a 32-file folder | one 585 KB exe |
| Private memory | 4.3 MB | 3.0 MB |
| GDI / USER objects | 146 / 148 | 42 / 21 |
| Start | about 750 ms | about 100 ms |
| CPU when idle | 0 | 0 |
| Architecture | 32-bit, no DPI awareness | 64-bit, per-monitor DPI v2 |

Pure Win32, GDI, GDI+ and WIC. No frameworks, no third-party libraries, nothing to install.

## Keyboard shortcuts

The defaults can be changed in Settings.

| Shortcut | Action |
|---|---|
| Ctrl+Shift+F | Fixed rectangle |
| Ctrl+Shift+A | Any area |
| Ctrl+Shift+W | Window or menu |
| Ctrl+Shift+D | Full desktop |
| Ctrl+Shift+L | Repeat last |
| Ctrl+Alt+R | Ruler |
| Ctrl+Alt+Z | Loupe |
| Ctrl+Alt+C | Color picker |
| Ctrl+Alt+I | Window info |

![Keyboard shortcuts in Settings](docs/screenshots/settings-shortcuts.png)

## Privacy

OKSnap never talks to the network: no telemetry, no statistics, no update checks.
It writes only the files you save and its settings file, `%APPDATA%\OKSnap\oksnap.ini`.
For portable use, copy that file next to the&nbsp;executable.

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

## Security

The executable is built with Control Flow Guard, CET shadow stack compatibility, EH continuation metadata and ASLR.
DLLs are loaded only from System32, never from the program folder or from the network.
It runs as a normal user and needs no administrator rights.

## First start

Until the executable is code signed and builds up reputation, Windows SmartScreen may show "Windows protected your PC".
Click **More info** and then **Run anyway**.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath&nbsp;Foundation](https://signpath.org/).

Release binaries are built from this repository by [GitHub Actions](.github/workflows/build.yml) on GitHub-hosted runners and signed only after manual approval of each release.

Team roles:
- Committers and reviewers: [ffscz](https://github.com/ffscz)
- Approvers: [ffscz](https://github.com/ffscz)

Changes from other contributors are merged only after review by a committer.
All team members use multi-factor authentication for GitHub and SignPath.
See [Privacy](#privacy) for what the program does with your data.

## Building

You need Visual Studio 2019 or 2022 (Build Tools are enough) with the C++ workload and a Windows 10 SDK.

```
build.cmd                    builds build\OKSnap.exe
build.cmd <folder>           builds into another folder
build.cmd build\test test    test build with hooks for the scripts in test\
```

Every push is built by GitHub Actions, see [.github/workflows/build.yml](.github/workflows/build.yml).

## Credits

Thanks to Mirek Wójtowicz for [MWSnap](https://github.com/MiDevel/MWSnap), the inspiration for OKSnap.
OKSnap is an independent program written from scratch, not affiliated with MWSnap or its author.
No source code, graphics or texts were taken from MWSnap.

## License

[GNU General Public License v3.0 or later](LICENSE).
