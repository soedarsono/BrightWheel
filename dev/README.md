# BrightWheel development

[App and downloads](../README.md) · [C++ source](BrightWheel.cpp) · [Engineering notes](ENGINEERING.md) · [Memory design](MEMORY.md) · [Contributing](CONTRIBUTING.md)

## Follow one scroll

The installer ships C++. The [Rust mirror](rust-mirror/) implements the same gesture with different Windows plumbing. Start with a panel at 50% and a 5% step.

| What happens | C++ | Rust |
| --- | --- | --- |
| Four +30 touchpad deltas make one +120 notch. | [`Scroll::ticks` and `scrollBrightness`](BrightWheel.cpp) | [`Scroll::ticks` and `wheel`](rust-mirror/src/main.rs) |
| C++ previews 55% while it batches closely spaced inputs on continuous LCDs. Rust writes directly. Both can choose a supported step on a coarse panel. | [`PanelBatch`](panel-batch.h) and [`PanelLevels::target`](panel.h) | [`nearest_level`](rust-mirror/src/display.rs) |
| The label shows the applied level. The sun stays in the same tier at 55%. | [`update` and `redrawLabel`](BrightWheel.cpp) | [`update`](rust-mirror/src/tray.rs) |

**Try a boundary case.** An external monitor is at 100%. Scroll up one step, then down one while a read is pending. The result should be 95%. Adding the steps first would give 100%. Compare `PendingSteps` in [C++](displays.h) and [Rust](rust-mirror/src/display.rs) with the [C++ replay test](tests/monitor-worker.cpp) and Rust’s `deferred_steps_match_replaying_each_step`. Both tests work without an external monitor.

## Build and test

Install [MSYS2](https://www.msys2.org/) and run this in its MINGW64 shell.

```sh
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-binutils
```

Open PowerShell in `dev`. Adjust the MSYS2 path if needed.

```powershell
$env:Path = "C:\msys64\mingw64\bin;$env:Path"
.\build.ps1 -SingleCore
.\BrightWheel.exe
```

### Automated checks

Install [Rust](https://rustup.rs/), then use the same PowerShell window in `dev`.

```powershell
rustup toolchain install stable-x86_64-pc-windows-gnu --profile minimal --component rustfmt,clippy
.\check.ps1
```

[Windows checks](../.github/workflows/windows.yml) runs this command on pushes and pull requests. It builds both languages, checks Rust formatting and Clippy, verifies C++ imports, and tests adaptive and standard Flux. The suites simulate hardware writes. They cover all 1,440 schedule minutes, Explorer restarting during a menu, and 1,500 native menu lifetimes with stable USER and GDI object counts.

### Hardware checks

**Hardware test.** Exit BrightWheel first. On a compatible laptop, the test briefly changes actual brightness and color, then attempts to restore them. Power actions are disabled during testing.

```powershell
(Start-Process .\BrightWheel.exe -ArgumentList '--test' -Wait -PassThru).ExitCode
```

Exit codes — `0` passed, `4` brightness unavailable, `5` check failed.

For a physical DDC/CI check, select the external display and reverse direction at 100%. A +5 step followed by −5 should end at 95% on a continuous panel. Unplug it during a scroll, check that the laptop stays unchanged, then reconnect and verify the selected display. Confirm the original tint returns on exit.

### Adaptive Flux

BrightWheel tries the lightweight [User32 interface](desktop-color.h) only on x64 User32 version 10.0.26100.10248. The interface is undocumented. Other versions use Windows Magnification. To use Magnification everywhere, add `-StandardColor` to the build and test commands.

[Flux](flux.h) verifies each change. On a reported error, it finishes cleanup, checks the tint again and uses Magnification for the rest of the run. A competing filter pauses Flux. [Recovery tests](tests/flux-test.cpp) simulate failures without changing the desktop.

The packaged build uses `-SingleCore` to restrict the process to one logical processor. Omit it for unrestricted scheduling. `-SegmentHeap` selects the previous heap allocator.

## Package

Run `.\package.ps1` with NSIS 3.13 on PATH, or pass `-MakeNSIS 'C:\path\to\makensis.exe'`. Test the generated ZIP, then copy `BrightWheel.exe`, `Install.exe` and `Uninstall.exe` to the repository root. Keep the ZIP local. Setup stages an update before closing the tray. It backs up the installed files and restores them if replacement or registration fails.

## Implementation notes

The read-only [`--displays` option](diagnostics.h) reports the laptop brightness interface and physical monitors exposing DDC/CI brightness. BrightWheel checks hardware after a display change or resume. Display choices apply to the current session.

- **Brightness.** Each gesture starts with a hardware reading. [PanelBatch](panel-batch.h) combines steps on continuous built-in panels, waits 25 ms for quiet and limits the scheduled delay to 48 ms. Endpoints apply immediately. Sparse panels use their supported levels. The pointer check slows from 360 ms to 1.2 seconds during a stationary hover.
- **Menus.** The [custom popup](lite-window.h) and [native fallback](menus.h) share [the same commands](choices.h). At zero, scroll down for 250 ms and 90 wheel units with a touchpad or fractional wheel, or 500 ms and 180 units with a conventional wheel. Scroll in either direction, pinch or right-click to close Settings, Sleep or More. At zero, pause before scrolling down to open Sleep again. All menus wait five seconds after the pointer leaves the menu and icon. Returning resets the timer.
- **Display settings.** A [helper](display-launch.h) opens the Windows page and exits. The [tests](tests/launch-test.cpp) cover cleanup and duplicate prevention. [Measurements](ENGINEERING.md#opening-display-settings) include the tray and helper together.
- **Flux.** A desktop color matrix follows the [local schedule](../README.md#flux-mode). If another program owns the tint, BrightWheel leaves it alone and checks again once a minute. It reuses the session because restarting it increased resident RAM and repeatedly unloading the DLL raised peak commit. Returning to neutral or turning off Flux releases the session after a successful restore, except for the one-minute neutral transition at 06:30.
- **Memory.** The x64 app directly imports Kernel32, User32 and Gdi32. The startup and interactive working-set targets are 2,600 and 1,000 KiB. A quiet app requests trimming after 1.5 seconds on launch or 4.5 seconds after activity. [StartupCleanup](BrightWheel.cpp) watches for a late drop in commit for up to one minute. The [engineering notes](ENGINEERING.md) explain the trade-offs and measurement protocol.
- **Settings.** The app stores step size and Flux under `HKCU\Software\BrightWheel`. The startup check compares the current executable with the Run entry. Installation migrates an existing BrightWheel startup entry to the installed path.

## Asynchronous external monitor controls

The laptop panel uses the LCD interface directly. External DDC/CI requests can take tens of milliseconds. BrightWheel serializes discovery, reads and writes on one on-demand thread. The main menu opens without probing displays. Opening **Brightness display** starts the first scan if needed. A PC without a built-in panel starts discovery at launch.

### From a wheel step to a confirmed level

1. Hover shows the last known percentage while the worker reads the monitor. A scroll during that read previews the change. BrightWheel applies the accumulated adjustment to the fresh hardware reading. Leaving the icon, switching displays or waiting over 1.5 seconds cancels a deferred adjustment.
2. After that read, wheel input sets an absolute target. One pending slot holds the latest request. If 40% is in flight and input advances through 45%, 50% and 55%, the next write can go straight to 55%.
3. The worker copies the request under an SRW lock, releases it before calling the driver, and posts a completion message after the last queued request. The tray checks for completed work before calculating another step.
4. A failed write triggers a hardware read. A failed read schedules up to five rediscovery attempts with increasing delays. A disconnected display retains its identity until it reconnects or the user selects another target. The power gesture requires a fresh read at the actual hardware minimum, since several raw values can round to 0%.

### Display lifetime and idle cost

Switching displays discards superseded requests. An in-flight operation keeps its physical handle and library until it returns. During a rescan the worker takes ownership of the old inventory and closes it before enumerating replacements. The tray can close while a driver call finishes. No worker stays alive between bursts.

The C++ worker uses fixed-size request and result storage. Completion messages carry no monitor pointer. The Rust mirror transfers ownership of the monitor inventory under a mutex. [Worker synchronization](monitor-worker.h) · [Display operations](displays.h) · [Tray integration](BrightWheel.cpp) · [Rust implementation](rust-mirror/#how-the-rust-worker-runs)

### Original write-worker benchmark

Before discovery and reads moved to the worker, a Windows 11 test with warm Flux active sent ten five-point steps 10 ms apart, from 30% to 80%. A simulated external monitor spent 50 ms in each write. The driver checked all ten tray values and the final hardware target.

| Build | Slowest input acknowledgement | Time from first step to confirmed 80% | Hardware writes | Peak private commit |
| --- | ---: | ---: | ---: | ---: |
| C++ synchronous control | 542 ms | 634 ms | 10 | 4.12 MiB |
| C++ on-demand thread | 3.5 ms | 192 ms | 3 | 4.06 MiB |
| Rust on-demand thread | 2.5 ms | 193 ms | 3 | 4.07 MiB |

Input acknowledgement measures when the tray processed the step. The test did not measure pixel response or real monitor timing. The earlier worker comparison measured 504 KiB of idle private resident memory on the built-in panel before the compact menu changes. Physical DDC/CI validation is still pending.

## Sign a release

Use a publicly trusted code-signing certificate with its private key accessible to SignTool in the current user's Personal store. Put Windows SDK SignTool on PATH. Supply the certificate thumbprint and your issuer's RFC 3161 timestamp URL.

```powershell
.\package.ps1 -CertificateThumbprint $thumbprint -TimestampUrl $timestampUrl
```

Packaging signs and timestamps the app, uninstaller and installer with SHA-256, verifies each signature and embeds the signed uninstaller in setup. Windows uses the signature to verify the publisher and file integrity. SmartScreen also considers reputation. [Microsoft SignTool reference](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool)
