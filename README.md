# NativeDock

A macOS-style application dock for Windows 10/11 — written in C++17 with Win32, Direct2D 1.1
(flip-model swap chain), DirectWrite, WIC and Direct3D 11. No runtime dependencies beyond Windows.

![status](https://img.shields.io/badge/platform-Windows%2010%2F11-blue) ![language](https://img.shields.io/badge/C%2B%2B-17-blue)

## Features

- **macOS-like dock behaviour**: magnification that follows the pointer, bounce on launch,
  a running indicator that follows the app being open (lit while the app owns a window, gone once
  the last one is closed), tooltips that name the icon (anchored to it on every edge — above it on
  a bottom dock, beside it on a left/right dock; a name is shortened only when the screen cannot
  hold it), drag icons to reorder, drag an icon off the dock to remove it,
  drag a running (unpinned) app onto the pinned area to keep it, drop files onto an app to open them.
- **Separators** (`|`) between groups — add, drag, remove like any other icon.
- **Frosted-glass pill** — DWM blurs whatever is behind the dock (accent blur-behind masked to the
  live pill shape, no screen capture involved) under a translucent fill with a soft drop shadow;
  falls back to a plain translucent fill when DWM composition or the accent API is unavailable.
  Follows the Windows light/dark theme (or force one).
- **Crisp icons**: 256px icons extracted via the shell (jumbo image list, `.lnk`, Store apps,
  `shell:` folders) and down-sampled with WIC's high-quality filter at the current DPI; vector
  glyphs for Start / Show Desktop / Settings and letter tiles as a fallback.
- **Built-in Windows items**: Start Menu, Show Desktop, Settings, This PC, Recycle Bin, Network,
  Control Panel, Store apps (Notepad, Calculator, Terminal, …), Edge, Task Manager and more
  (tray menu → *Add Windows App*).
- **Clock & Date entry**: a live box on the dock showing the time and the date in the user's
  locale (abbreviated month and day on the tile, refreshed on the minute; hovering it shows the full date,
  clicking it opens the Windows Clock app). Add it like any other Windows item.
- **Bottom / Left / Right** placement on any monitor, left/center/right alignment, auto-hide with a
  configurable delay, optional taskbar hiding, always-on-top, per-monitor DPI aware (V2).
- **Dock length** (Appearance): automatic fits the items; manual sets the pill length from 100
  to 4000 device-independent pixels. The visible length is capped to the selected monitor's work
  area and, if necessary, the items scale down to fit. The setting applies live and is saved.
- Settings dialog (General / Appearance / Effects / Dock Items) with **live preview**: every toggle,
  slider, selection and item edit reaches the dock at once (the JSON file is written a moment later,
  so dragging a slider does not rewrite it on every pixel); *Done* keeps the result, *Cancel* restores
  the configuration as it was when the window was opened. Tray icon, single instance,
  `TaskbarCreated` handling, UTF-8 configuration at `%LOCALAPPDATA%\NativeDock\config.json`
  (backup copy + automatic recovery), logging to `nativedock.log`.

## Building

### CMake (Visual Studio or MinGW-w64)

```bat
cmake -S . -B build
cmake --build build --config Release
:: → build\bin\Release\NativeDock.exe
```

### build.bat (no toolchain required)

`build.bat` downloads a portable MinGW-w64 (w64devkit) into `%LOCALAPPDATA%\NativeDock\toolchain`
the first time, then builds `build\bin\NativeDock.exe`.

### Command line

| Option          | Description                                             |
|-----------------|---------------------------------------------------------|
| `--config <dir>`| Use `<dir>` instead of `%LOCALAPPDATA%\NativeDock`      |
| `--safe`        | Diagnostic mode: opaque window, no blur / click-through / auto-hide |
| `--render <m>`  | Force the presentation path: `auto` (default), `hwnd`, `discard`, `dcomp`, `layered`, `opaque` |
| `--exit`        | Ask the running instance to quit                        |
| `--help`        | Show the usage message                                  |

### Troubleshooting: the dock does not show up

Every launch writes `nativedock.log` **next to `NativeDock.exe`** (fallback: `%LOCALAPPDATA%\NativeDock\`
when that folder is read-only). The file is appended, so several runs appear one after another, each
starting with `---- NativeDock started`. Startup is recorded as numbered steps
(`[step N +Tms] ...`): the last step is where the program got stuck, and the line
`after 3 s: frames=…` tells whether frames were presented and whether the window is visible,
on a monitor and where. If no step is logged for 4 s a `watchdog:` line reports the last step reached.
Send that file when reporting a problem.

* `NativeDock.exe --safe` draws an opaque window without blur, click-through or auto-hide. If the dock
  appears in this mode but not normally, the per-pixel-alpha compositing path is at fault.
* The swap chain is created with per-pixel alpha by trying, in order: a flip-sequential HWND swap
  chain, a flip-discard HWND swap chain, a DirectComposition visual (`CreateSwapChainForComposition`,
  the path XAML/Chromium use), and finally an opaque window. Each attempt is logged
  (`swap chain created (<mode>)` / `swap chain <mode> failed (0x…)`); some old Intel drivers reject
  the first two with `DXGI_ERROR_INVALID_CALL`. `--render=<mode>` forces one path for testing.
* Before the window is created the driver is asked (on a throw-away window) whether it accepts a
  premultiplied-alpha flip swap chain at all. The answer is logged on the `presentation:` line.
  When it does not - typically an old Intel driver under a new Windows build, where the swap chain
  or the DirectComposition visual comes up as a **solid black rectangle** - the dock switches to a
  layered window: Direct2D still renders on the GPU, the frame is read back into a DIB and handed to
  `UpdateLayeredWindow`, whose per-pixel alpha is composited by DWM and therefore does not depend on
  the 3D driver. `--render=layered` selects that path by hand. Blur-behind is unavailable there.

### Unit tests (any host)

```sh
cmake -S . -B build-tests -DNATIVEDOCK_BUILD_TESTS=ON && cmake --build build-tests && ctest --test-dir build-tests
```

## Configuration

`config.json` is UTF-8 JSON with sections `general`, `behavior`, `appearance`, `effects` and an
`items` array. Item targets may be:

| Target                                   | Meaning                                   |
|------------------------------------------|-------------------------------------------|
| `C:\Path\App.exe` or a `.lnk`            | File / program                            |
| `shell:RecycleBinFolder`                 | Shell folder (also `shell:MyComputerFolder`, `shell:::{CLSID}`, …) |
| `ms-settings:`, `microsoft-edge:`        | URI schemes                               |
| `app:Microsoft.WindowsCalculator_8wekyb3d8bbwe!App` | Store (UWP) app                   |
| `special:start`, `special:showdesktop`, `special:taskmgr` | Windows built-ins         |
| `"separator": true`                      | A divider                                 |

## Project layout

```
src/
  main.cpp                  WinMain
  app/ApplicationCore.*     COM/OLE, single instance, message loop
  window/DockWindow.*       dock window: input, drag & drop, menus, auto-hide
  window/DockDropTarget.*   OLE drop target (files from Explorer)
  renderer/DockRenderer.*   Direct2D renderer (pill, icons, magnification, tooltip)
  renderer/DockModel.*      items → entries (pinned, separators, running apps, gear)
  settings/SettingsWindow.* tabbed settings dialog · SystemApps.* built-in Windows targets
  tray/TrayManager.*        notification-area icon and menu
  config/ConfigManager.*    config.json (de)serialisation
  icons/IconManager.*       WIC/shell icon extraction and caching
  animation/AnimationEngine magnification, bounce, slide, hide
  process/ProcessMonitor.*  running apps and their windows
  shortcut/ShortcutManager.*target classification and launching
  display/DisplayManager.*  monitors, work area, DPI, placement
  util/                     JSON, logging, strings, Win32 helpers
  common/WinCompat.h        include before <windows.h>
resources/                  icon, manifest (PerMonitorV2, Common Controls v6)
tools/xcompile.sh           cross-compile check with Zig's MinGW-w64 (Linux/macOS)
```

## Known limitations

- The frosted glass uses DWM's undocumented `SetWindowCompositionAttribute` accent policy
  (stable since Windows 10 1803); without it the pill is drawn with a plain translucent fill.
- The running dot follows the app's *windows*, which is what the user sees as "open" and what a
  click activates. An app that keeps nothing but a hidden background process (a helper of a closed
  app, or an app that lives in the notification area) shows no dot and is started again by a click;
  on Windows far more apps leave such processes behind than on macOS, where "any process exists"
  would leave the dot lit for an app the user has closed.
- With *auto-hide* enabled the dock is shown for 3 s after start / a settings change and then slides
  away; move the mouse to the bottom (or left/right) edge of the screen to reveal it, as on macOS.
- `resources/sample.png` referenced by the design brief is not part of the repository.
- On drivers without per-pixel-alpha swap chains the dock uses the layered path described above:
  same look, no blur-behind, and one read-back per presented frame.
- The settings window is dark on every Windows version: the tab strip, the page card, the
  buttons, the checkboxes, the sliders and the combo boxes are painted by the program
  (`WM_DRAWITEM` / `NM_CUSTOMDRAW` / a combo subclass), so they do not depend on the undocumented
  `DarkMode_*` visual-style parts; only the title bar uses `DWMWA_USE_IMMERSIVE_DARK_MODE` and the
  item list uses `DarkMode_ItemsView` when the OS provides it.
- On the layered presentation path the tooltip label is painted with GDI into the DIB instead of
  DirectWrite, because glyph rendering does not reach the screen on those drivers.
