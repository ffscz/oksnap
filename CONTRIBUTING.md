# Contributing to OKSnap

Thank you for helping. Bug reports, ideas, translations and code are all welcome.

## Questions and ideas

Ask questions and share ideas in [Discussions](https://github.com/ffscz/oksnap/discussions).
Use [Issues](https://github.com/ffscz/oksnap/issues) for bugs and concrete feature requests, so they can be tracked.

## Reporting a bug

Open an issue with the **Bug report** form. Please include:

- the OKSnap version and system details: open **About** in the app menu and click **Copy info** (the settings file path in it may contain your user name, you can shorten it);
- the display scaling of each monitor;
- the steps to reproduce, what you expected and what happened.

Screenshots help, but please crop them so they show nothing private.
Security problems go through [SECURITY.md](SECURITY.md), not public issues.

## Building

You need Visual Studio 2019 or 2022 (Build Tools are enough) with the C++ workload and a Windows 10 SDK.

```
build.cmd                    builds build\OKSnap.exe
build.cmd build\test test    test build with hooks for the scripts in test\
check.cmd src\tools.cpp      compiles one file to check syntax and warnings
```

The PowerShell scripts in `test\` drive the test build. Run the ones that cover the part you changed.

## Code guidelines

OKSnap is meant to stay small, fast and private. A change is more likely to be accepted when it:

- keeps to C++20 and the Win32, GDI and WIC APIs already in use, with no new libraries or runtimes;
- compiles without warnings at `/W4`;
- adds no network access (beyond the opt-in, signature-checked update notice), telemetry or background services;
- keeps the executable small (it is about 600 KB);
- works on Windows 10 1703 and later, with high DPI and several monitors;
- follows the style of the file you edit.

For a bigger change, open an issue or discussion first, so we can agree on the approach before you spend time on it.

## Translations

The user interface text is written in Czech in the source and translated with `T()`.
English translations live in [src/i18n_en.inc](src/i18n_en.inc) as pairs `{ L"Czech text", L"English text" }`.
Improvements to the English wording are welcome as pull requests.

Adding a new language needs a small code change in `src/i18n.h` and `src/i18n.cpp` and a new `.inc` file.
Please open an issue first, so we can prepare it together.

The help files are in `res/help/`.

## Pull requests

- One topic per pull request, with a short description of what and why.
- Mention the issue it fixes, for example `Fixes #12`.
- Say how you tested it and on which Windows version.

By contributing, you agree that your contribution is licensed under the [GPL-3.0-or-later](LICENSE) license of the project.
