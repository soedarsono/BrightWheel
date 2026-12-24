# BrightWheel development

[App and downloads](../README.md) · [C++ source](BrightWheel.cpp) · [Contributing](CONTRIBUTING.md)

[Rust learning mirror](rust-mirror/) — follow the same tray gesture, brightness change and Flux schedule in Rust.

## Build and test

Install [MSYS2](https://www.msys2.org/) and run this in its MINGW64 shell.

```sh
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-binutils
```

Open PowerShell in `dev`. Adjust the MSYS2 path if needed.

```powershell
$env:Path = "C:\msys64\mingw64\bin;$env:Path"
.\build.ps1
.\BrightWheel.exe
```

**Hardware test.** Exit BrightWheel first. On a compatible laptop, the test briefly changes actual brightness and color, then attempts to restore them. Power actions are disabled during testing.

```powershell
(Start-Process .\BrightWheel.exe -ArgumentList '--test' -Wait -PassThru).ExitCode
```

Exit codes — `0` passed, `4` brightness unavailable, `5` check failed.

The [tray test](tests/tray-state.cpp) simulates hardware-key notifications and conflicting color filters. The [monitor test](tests/monitor-worker.cpp) runs against simulated DDC/CI devices with 50 ms calls. The [menu test](tests/power-menu.cpp) briefly opens native menus and moves the pointer. It disables power actions. Run these from `dev`.

```powershell
foreach ($name in 'tray-state', 'monitor-worker', 'power-menu') {
    g++ -DUNICODE -std=c++17 -O2 -static "tests/$name.cpp" -lgdi32 -lshell32 -luser32 -lkernel32 -o "tests/$name.exe"
    if ($LASTEXITCODE) { throw "Build failed for $name" }
    & "./tests/$name.exe"
    if ($LASTEXITCODE) { throw "Failed $name" }
}
```

## Package

Run `.\package.ps1` with NSIS 3.13 on PATH, or pass `-MakeNSIS 'C:\path\to\makensis.exe'`. Test the generated ZIP, then copy `BrightWheel.exe`, `Install.exe` and `Uninstall.exe` to the repository root. Keep the ZIP local. Setup stages an update before closing the tray. It backs up the installed files and restores them if replacement or registration fails.

## Implementation notes

The read-only `--displays` option reports the laptop brightness interface and physical monitors exposing DDC/CI brightness. BrightWheel checks hardware after a display change or resume. Display choices apply to the current session.

- **Brightness.** The first write checks which levels the built-in panel accepts. If a hardware key changes brightness during a scroll, BrightWheel checks the panel again before the next step or after 500 ms. The hover label uses a single GDI text call with an opaque background. A leave notification hides it. The fallback pointer check slows from 360 ms to 1.2 seconds during a stationary hover.
- **Menus.** At the confirmed minimum, scroll down for at least half a second and 180 wheel-delta units to open Sleep. Further downward input keeps it open. Scrolling up over the sun dismisses it and raises brightness. A right-click, pointer departure or five-second timeout also closes it. Scrolling closes settings. The 2.5-second pointer-away timeout pauses during keyboard navigation.
- **Flux.** A desktop color matrix follows the [local schedule](../README.md#flux-mode). If another program owns the tint, BrightWheel leaves it alone and checks again once a minute. It reuses the session because restarting it increased resident RAM and repeatedly unloading the DLL raised peak commit. Returning to neutral or turning off Flux releases the DLL after a successful restore.
- **Memory.** The app directly imports four Windows DLLs. It uses the segment heap and asks Windows to release unused heap pages before creating the tray. A one-shot timer repeats that cleanup and trims the working set 8 seconds after launch or 30 seconds after interaction. The working set can grow again as Windows touches those pages.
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

Input acknowledgement measures when the tray processed the step. The test did not measure pixel response or real monitor timing. With only the built-in display, the old and new C++ builds both measured 504 KiB of idle private resident memory on this laptop. Physical DDC/CI validation is still pending.

## Sign a release

Use a publicly trusted code-signing certificate with its private key accessible to SignTool in the current user's Personal store. Put Windows SDK SignTool on PATH. Supply the certificate thumbprint and your issuer's RFC 3161 timestamp URL.

```powershell
.\package.ps1 -CertificateThumbprint $thumbprint -TimestampUrl $timestampUrl
```

Packaging signs and timestamps the app, uninstaller and installer with SHA-256, verifies each signature and embeds the signed uninstaller in setup. Windows uses the signature to verify the publisher and file integrity. SmartScreen also considers reputation. [Microsoft SignTool reference](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool)
