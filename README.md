# TC2 Navigator

[Česky](README.cs.md)

A small Windows tool for **TwinCAT 2 PLC Control** that selects the unit you are working on in the project tree and adds a one-key global search.

**Current version:** 5.5.0 (see [version.h](version.h)); the build number is increased on every build ([build_number.h](build_number.h)) and shown in *About...*

![Open unit selected in the project tree](docs/img/2-after.png)

All screenshots: [demo](docs/DEMO.md)

## Features

- **Select the open unit in the tree** – finds the unit of the active editor window in the project tree, expands only the path to it and selects it (the POU is not opened). In the auto mode (on by default) the navigator does this automatically whenever you switch the editor window.
- **Global search** – opens *Project → Global Search* for the whole project with one shortcut; the object selection step is skipped.
- **Jump from search results** – double-click a line in the *Messages* window and the navigator selects the unit that TwinCAT opened.
- **Find in the project tree** – type a part of a name, Enter selects the unit, action or folder in the tree, Ctrl+Enter also opens it.
- **SFC jump** – one key goes from the selected step or transition into its code and back to the box in the chart, which blinks. Limitation: if a step is also the target of a jump (typically `Init`), the jump label may be marked instead of the step.
- **The found text stays marked** – after the unit is selected in the tree, the focus returns to the editor.
- **Configurable shortcuts** – change them in the *Settings...* window of the tray icon.
- No cache and no setup: the whole project tree is read directly from the memory of the TwinCAT process (in a few milliseconds), regardless of what is expanded or collapsed.

## Keyboard shortcuts

The shortcuts work only while TwinCAT is the foreground window. These are the defaults; change them with right-click on the tray icon → *Settings...* (saved to `TC2_navigator.ini` next to the exe).

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+A` | Select the currently open unit in the project tree and turn the auto mode on (the unit is then selected automatically whenever the active editor changes) |
| `Ctrl+Shift+D` | Turn the auto mode off |
| `Ctrl+Shift+F` | Global search in the whole project (type the text, then choose "Message window") |
| `Ctrl+Shift+W` | SFC: from the selected step/transition into its code, and back to the box in the chart |
| `Ctrl+Shift+S` | Find in the project tree by name (Enter selects, Ctrl+Enter also opens) |
| `Ctrl+Shift+Q` | Quit the navigator (works everywhere) |
| Double-click in *Messages* | Select the unit TwinCAT has just opened in the tree |

## Usage

1. Install it with `TC2_Navigator_Setup_<version>.exe` (see *Installer* below). The navigator runs without a window as an icon in the notification area (tray); right-click the icon for *Auto mode*, *Settings...*, *Open log*, *About...* (version and build) and *Quit*.
2. Open a TwinCAT 2 project in PLC Control.
3. Use the shortcuts above.

Without the installer you can also run `TC2_navigator32.exe` (32-bit, Windows XP and later, also on 64-bit Windows) or `TC2_navigator.exe` (64-bit only) directly; Windows asks for administrator rights (see below).

**TwinCAT running as administrator:** then the navigator must run as administrator too, otherwise Windows blocks its keyboard hooks and clicks into the TwinCAT windows. The installer therefore asks for administrator rights and starts the navigator with the highest privileges at logon.

A log is written to `TC2_navigator.log` next to the executable. The version is shown in the log, in the tray icon tooltip and in the executable properties (*Details* tab).

### Troubleshooting

- *TwinCAT PLC Control (CoDeSys_Frame window) not found* – TwinCAT is not running or has no project open.
- *not found in the project tree* – the editor window is not an object of the project (e.g. a library object).

## Requirements

**To run:**

- Windows XP or later (the 32-bit build runs on 32-bit and 64-bit Windows, the 64-bit build only on 64-bit Windows)
- TwinCAT 2 PLC Control (`TCatPlcCtrl.exe`) running with a project open

**To build:**

- [MSYS2](https://www.msys2.org/) installed in `C:\msys64` (the paths are hard-coded in the build scripts)
- MinGW-w64 GCC toolchains (32-bit and 64-bit), which include `windres`
- [Inno Setup 5.6.1 (unicode)](https://jrsoftware.org/isdl.php) for the installer - the last version that still supports Windows XP

All of them are installed automatically by:

```bat
install_requirements.bat
```

## Building

```bat
build32.bat
build64.bat
```

Each script compiles the icon resource (`windres`) and builds `TC2_navigator.c` into `TC2_navigator32.exe` / `TC2_navigator.exe`. Build outputs are not stored in the repository.

## Installer

`make_release.bat` builds the 32-bit executable and then the installer `release\TC2_Navigator_Setup_<version>.exe` (not stored in the repository). The installer offers English, German and Czech, installs to `Program Files`, creates a Start menu group (program, both user guides, uninstaller), can start the navigator with Windows (a scheduled task with the highest privileges; on Windows XP a `Run` entry) and appears in *Add or remove programs*.

Inno Setup is looked up in `%LOCALAPPDATA%\Programs\Inno Setup 5` (where `install_requirements.bat` puts it) or in `Program Files`.

## How it works

The project tree is a single owner-drawn ListBox (control id 11) of the `CoDeSys_Frame` window. The item data of every ListBox item is a pointer to an internal TwinCAT tree node, and each node holds an array of pointers to all of its children even when the folder is collapsed. The navigator reads these structures with `ReadProcessMemory`, finds the node matching the active editor's title, expands the path to it by clicking the +/- boxes and selects it. Keyboard and mouse input is detected with low-level hooks running in a separate thread.

## Project layout

| File | Purpose |
|---|---|
| `TC2_navigator.c` | The whole application |
| `version.h` | Single place for the version number |
| `app_icon.rc`, `ico/`, `app.manifest` | Icon, version resource, request for administrator rights |
| `install_requirements.bat` | Installs the build requirements (MSYS2, GCC, Inno Setup) |
| `build32.bat`, `build64.bat` | Build scripts |
| `installer/TC2_navigator.iss` | Installer script (Inno Setup; English, German, Czech) |
| `make_release.bat` | Builds the 32-bit exe and the installer into `release/` |
| `build_number.h` | Build number, increased by the build scripts |
| `docs/` | User guides (English, Czech) |
| `README.cs.md` | This README in Czech |
