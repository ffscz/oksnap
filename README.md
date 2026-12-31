# OKSnap

**A tiny, fast screen capture tool for Windows&nbsp;10&nbsp;and&nbsp;11.** One executable under 700&nbsp;KB, no installer, no runtime, no telemetry.
Capture a&nbsp;fixed rectangle, any area, a&nbsp;window, a&nbsp;menu or the whole desktop, then edit, save, copy or print it.
A&nbsp;ruler, a&nbsp;loupe, a&nbsp;color picker and a&nbsp;window inspector are built&nbsp;in.

[Česky](README.cs.md)

![OKSnap: capture modes, zoom, dark theme and tools](docs/screenshots/demo.gif)

## Why OKSnap

OKSnap is inspired by [MWSnap 3](https://github.com/MiDevel/MWSnap) by Mirek Wójtowicz.
For two decades MWSnap was my favorite screen capture tool, but it no longer kept up with today's needs:
a modern look, high-DPI screens and several monitors with different scaling.
OKSnap is written from scratch in C++ and keeps what made MWSnap great: it is small, fast, and every capture is one shortcut away.
If you used MWSnap, you will feel at home, the default shortcuts are the same.

## Download

Get `OKSnap.exe` from [Releases](https://github.com/ffscz/oksnap/releases), put it anywhere and run it. That is all.

Or install it with [Scoop](https://scoop.sh):

```
scoop bucket add oksnap https://github.com/ffscz/oksnap
scoop install oksnap
```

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
| Files | 417 KB exe in a 32-file folder | one exe under 700 KB |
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

OKSnap sends no telemetry and no statistics.
The only network access is the optional check for new versions, which stays off until you turn it on.
OKSnap asks about it once, and you can change it in Settings, General, **Notify about new&nbsp;versions**.

When the check is on, OKSnap downloads the small signed file `OKSnap.update` from GitHub Releases once a&nbsp;week and verifies its&nbsp;signature.
GitHub sees your IP address and the time of the request, and the request counts toward the public download count of that&nbsp;file.
Nothing else is sent: no cookies, no identifier, and the User-Agent is just&nbsp;`OKSnap`.
With automatic proxy detection, Windows may also look for a&nbsp;proxy configuration in your local&nbsp;network.
OKSnap only tells you about a&nbsp;new version, it never downloads or installs a&nbsp;program by&nbsp;itself.
**Check now** in the About window checks once, even when the weekly check is&nbsp;off.

It writes only the files you save, its settings file `%APPDATA%\OKSnap\oksnap.ini` and, when you open the help, a&nbsp;help page in `%TEMP%\OKSnap`.
If you let it start with Windows, it adds one entry to the startup programs of your&nbsp;account.
For portable use, copy the settings file next to the&nbsp;executable.
A&nbsp;portable settings file downloaded from the internet is ignored until you unblock&nbsp;it,
and OKSnap asks before it saves to a&nbsp;network folder you haven't set on that&nbsp;computer.

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

## Security

The executable is built with Control Flow Guard, CET shadow stack compatibility, EH continuation metadata and ASLR.
DLLs are loaded only from System32, never from the program folder or from the network.
It runs as a normal user and needs no administrator rights.
Each release has an `OKSnap.update` file signed with the author's own key, kept outside GitHub.
OKSnap announces a&nbsp;new version only when that signature is valid. See [SECURITY.md](SECURITY.md) for how to verify a&nbsp;download.

## First start

Until the executable is code signed and builds up reputation, Windows SmartScreen may show "Windows protected your PC".
Click **More info** and then **Run anyway**.

## Building

You need Visual Studio 2019 or 2022 (Build Tools are enough) with the C++ workload and a Windows 10 SDK.

```
build.cmd                    builds build\OKSnap.exe
build.cmd <folder>           builds into another folder
build.cmd build\test test    test build with hooks for the scripts in test\
```

Every push is built by GitHub Actions, see [.github/workflows/build.yml](.github/workflows/build.yml).

## Contributing

Questions and ideas are welcome in [Discussions](https://github.com/ffscz/oksnap/discussions), bugs in [Issues](https://github.com/ffscz/oksnap/issues).
Before sending a pull request, please read&nbsp;[CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

Thanks to Mirek Wójtowicz for [MWSnap](https://github.com/MiDevel/MWSnap), the inspiration for OKSnap.
OKSnap is an independent program written from scratch, not affiliated with MWSnap or its author.
No source code, graphics or texts were taken from MWSnap.

## License

[GNU General Public License v3.0 or later](LICENSE).
