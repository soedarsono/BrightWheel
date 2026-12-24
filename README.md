# BrightWheel

Adjust a laptop's brightness by scrolling over a Windows tray icon. BrightWheel is a native C++17 utility with an optional scheduled color filter. It runs as one user process without a service, network access, location lookup or separate f.lux installation.

## Install on Windows 11 x64

1. Download **BrightWheel-Windows-x64.zip** from a trusted release. Right-click the ZIP and choose **Extract All**.
2. Double-click **Install BrightWheel** in the extracted folder and confirm. Setup installs for your Windows account, creates a Start menu shortcut and launches the app. No administrator access, compiler or separate runtime is required.
3. Look for a white sun or moon near the clock. Check the hidden icons menu if needed. Hover and scroll to adjust brightness. Right-click for **Flux mode** and **Start with Windows**.

The executables are unsigned. Windows may show a security warning. Verify the source before running downloaded software.

Brightness control requires a compatible built-in LCD interface. The app was tested on one AMD-driven laptop panel. External monitor brightness via DDC/CI is unsupported.

Developers can [build from source](#build-and-test) and launch the standalone executable directly.

## Project files

| File | Purpose |
| --- | --- |
| [BrightWheel.cpp](BrightWheel.cpp) | Application, tray icons, schedule and hardware self-test |
| [build.ps1](build.ps1) | PowerShell build using MinGW-w64 |
| [package.ps1](package.ps1) and [setup.nsi](setup.nsi) | Windows installer, uninstaller and release ZIP |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Code map, validation checklist and performance guidelines |

## Controls

- Hover over the white icon to see a live percentage. Scroll with the mouse wheel or two fingers on a touchpad. Fine movements accumulate into full steps, including Ctrl+wheel events from compatible gestures.
- The icon is a crescent at 0%, an outlined sun at 1–33%, a half-filled sun at 34–66% and a full sun at 67–100%.
- Left-click for Windows Display settings. Right-click for the menu below.
- At 0%, keep scrolling down for at least one second and three wheel steps. Reversing direction or pausing for more than 430 ms resets the gesture. The app verifies zero brightness before opening the power menu.
- **Sleep** is closest to the icon and acts on click. **More** reveals Restart and Shut down, each with confirmation. Scrolling alone never executes a power action. Press Esc to dismiss the menu.

| Right-click item | Action |
| --- | --- |
| Display settings | Opens the Windows display page |
| Screen brightness | Choose 1%, 2%, 5% (default) or 10% per step |
| Start with Windows | Launch at sign-in for this user |
| Flux mode | Toggle desktop color adjustment. The checked row shows warm, cool, daylight or paused |
| Exit | Remove the app's own tint and quit. Saved settings survive exit |

Windows lets you drag the icon among app icons. The network, speaker and battery controls form a separate Quick Settings group.

## Flux schedule

Fixed times approximate daylight in western Indonesia. The schedule follows the Windows local clock in any time zone. It does not track sunrise or sunset automatically.

| Local time | Color |
| --- | --- |
| 04:30–06:30 | Fade from full warmth to neutral. Half the tint remains at 05:30 |
| 06:30–07:00 | Fade from neutral to slightly cool |
| 07:00–08:00 | Hold the morning tint |
| 08:00–09:00 | Fade back to neutral |
| 09:00–17:30 | Neutral |
| 17:30–19:00 | Gradually warm the screen |
| 19:00–04:30 | Hold full warmth |

Evening scales red, green and blue to 100%, 83% and 58%. Morning uses 94.5%, 97.5% and 100%, making blue relatively stronger. These software coefficients do not measure emitted light or guarantee sleep or alertness benefits.

The Windows full-screen color effect applies across connected displays. Brightness control targets the laptop panel. Flux checks the applied matrix and pauses when another non-neutral matrix is present. Night light may compound the effect. Turn Flux off for color-critical work and use Exit for a clean shutdown.

## Performance design

- Direct Windows LCD driver requests replace the WMI/COM connection. The app reads and adjusts brightness for the active power source. Other computers may lack this interface.
- Win32 events handle input, brightness notifications, display changes, resume, clock changes and Explorer restarts. A session mutex prevents duplicate instances.
- An invisible input surface covers only the hovered icon. Mouse-leave events and a 360 ms hover-only safety check dismiss it. A compact, DPI-aware, double-buffered text label replaces the meter and duplicate tooltip. Four icons are generated once and reused.
- Flux updates by the minute during fades and waits up to 30 minutes between checks during steady periods. It skips identical writes and releases the color API during neutral daylight. There is no continuous panel polling.
- The build uses size optimization, link-time optimization and removal of unused sections. With no text entry, the utility disables input method initialization for its own process.
- A one-shot timer asks Windows to trim the working set after eight seconds at startup and about 30 seconds after interaction when idle. This releases resident pages. Bringing them back can cause page faults on the next interaction. Committed memory stays allocated.

### Example measurements on one Windows 11 laptop

With Flux warm, private resident memory measured 1.29 MiB shortly after launch and 0.12 MiB after the idle trim. Private committed memory measured 1.84 MiB, sampled idle CPU was 0% and the executable was 70,144 bytes. These are snapshots. Memory can rise during scrolling, menus and scheduled changes. There is no hard cap.

Compare launch, active use and idle in PowerShell. Memory values are in bytes.

```powershell
Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter "Name='BrightWheel'" |
    Select-Object WorkingSetPrivate, WorkingSet, PrivateBytes, PercentProcessorTime
```

## Build and test

Install [MSYS2](https://www.msys2.org/). In its MINGW64 shell, install the compiler and binary tools.

```sh
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-binutils
```

From PowerShell in the project folder, adjust the MSYS2 path if needed. The tested toolchain was GCC 16.2.0 targeting `x86_64-w64-mingw32`.

```powershell
$env:Path = "C:\msys64\mingw64\bin;$env:Path"
.\build.ps1
.\BrightWheel.exe
```

The script creates a temporary Magnification import library and builds the standalone executable next to the source. Use `.\build.ps1 -OutputFile .\TestBuild.exe` for a separate build. Exit a running copy before overwriting it.

Exit the running tray app before testing. The test briefly changes real brightness and desktop colors, then attempts to restore them. It checks wheel input, gesture timing, icons, menu order, daily transitions and color readback. Power actions are disabled in test mode. Exit code 0 means success.

```powershell
$test = Start-Process .\BrightWheel.exe -ArgumentList '--test' -Wait -PassThru
$test.ExitCode
```

Code 4 means the initial brightness read failed. Code 5 means a check failed. Run only one test at a time on a physical laptop. A hosted CI runner can compile the app without running the display test.

## Build a Windows release

With the build tools above and NSIS 3.13 available, run `.\package.ps1` with `makensis.exe` on PATH or supply `-MakeNSIS 'C:\path\to\makensis.exe'`. The script builds the app in a temporary folder and packages both setup icons and the license in **BrightWheel-Windows-x64.zip**. Attach this ZIP to a GitHub Release. GitHub's automatic source archives contain the build scripts and source only.

## Updates and removal

**Installed copy.** Run **Install BrightWheel** again to update. Setup closes the tray app normally and keeps your preferences. To remove it, double-click **Uninstall BrightWheel** and confirm, or use **Settings → Apps → Installed apps → BrightWheel → Uninstall**. Windows keeps an uninstaller even if you delete the extracted ZIP folder. Removal deletes the installed app, shortcut, matching sign-in entry, step size and Flux preference.

**Portable copy.** If you ran the executable directly without setup, uncheck startup, choose Exit and delete that executable. The installer targets `%LOCALAPPDATA%\Programs\BrightWheel`. Disable startup before switching from a portable copy in another folder, then re-enable it in the installed app.

Step and Flux preferences live under `HKCU\Software\BrightWheel`. Start with Windows manages the **BrightWheel** value under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

## License

BrightWheel is licensed under the [Apache License, Version 2.0](LICENSE). The SPDX identifier is Apache-2.0. Include the full license with source and binary distributions.
