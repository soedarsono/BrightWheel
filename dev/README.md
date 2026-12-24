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

The [external monitor regression test](tests/monitor-worker.cpp) uses a 50 ms simulated write and needs no hardware. From `dev`, run

```powershell
g++ -DUNICODE -std=c++17 -O2 -static tests/monitor-worker.cpp -lgdi32 -lshell32 -luser32 -lkernel32 -o tests/monitor-worker.exe
.\tests\monitor-worker.exe
```

## Package

Run `.\package.ps1` with NSIS 3.13 on PATH, or pass `-MakeNSIS 'C:\path\to\makensis.exe'`. Test the generated ZIP, then copy `BrightWheel.exe`, `Install.exe` and `Uninstall.exe` to the repository root. Keep the ZIP local.

## Implementation notes

The read-only `--displays` option reports the laptop brightness interface and physical monitors exposing DDC/CI brightness. BrightWheel checks hardware after a display change or resume. Display choices apply to the current session.

- **Brightness** — Laptop panels use direct LCD requests. For an external monitor, the tray shows the requested brightness while an on-demand thread writes to the display. During a burst of input, only the newest waiting target is kept. The driver determines write duration. BrightWheel maps the monitor’s hardware range to 0–100%. At a confirmed 0%, scrolling down for half a second and 180 wheel-delta units (1½ wheel notches) opens the power menu. Each power menu closes after five seconds or when the pointer leaves the tray icon and menu. Returning to the tray icon dismisses the open menu. Over the icon or menu, scroll up to dismiss the power menu, or scroll in any direction to dismiss settings. Over the icon, an upward scroll also raises brightness. Right-click dismisses the power menu. Scrolling also closes the standard tray menu, which times out after the pointer spends 2.5 seconds outside it and its submenus.
- **Flux** — A desktop color matrix follows the [local schedule](../README.md#flux-mode). The app checks for competing filters and restores its own tint on exit.
- **Memory** — The native executable directly imports four Windows DLLs and embeds the tray icons. It asks Windows to release unused heap pages before creating the tray. An idle timer repeats the cleanup and trims the working set after 8 seconds at launch or 30 seconds after interaction. Monitor discovery releases its DLL when it finds no compatible devices. Flux loads its DLL when applying a tint and releases it when the filter returns to neutral.
- **Settings** — `HKCU\Software\BrightWheel` stores step size and Flux. The current user's Run key handles startup.

## Asynchronous writes to external monitors

A touchpad can deliver several wheel steps while an external display is still processing its first DDC/CI command. If the tray thread calls `SetMonitorBrightness` directly, the remaining steps wait in the Windows message queue. BrightWheel moves that blocking call onto one native thread for the selected external monitor. Laptop brightness still goes directly through the LCD interface. Display discovery and hardware reads can still take time on the tray thread.

### From a wheel step to a confirmed level

1. The tray calculates an **absolute target** in the monitor's hardware range. The label immediately reflects that request. A subsequent scroll starts from the displayed value, including when the user reverses direction.
2. `MonitorWorker::submit` replaces a single pending target. The first submission starts a thread. Further submissions reuse it while it is running. If 40% is in flight and the user scrolls through 45% and 50% to 55%, the next write can go straight to 55%. Skipping intermediate hardware levels preserves the final position because each request is absolute.
3. The worker copies the job while holding an SRW lock, releases the lock, and calls the driver. This lets input continue while the display is busy. The worker takes the latest pending job when the call returns. Once the slot is empty, it publishes the result, posts a completion message to the tray, and exits.
4. The tray consumes the result and reconciles the displayed level. A failed final write triggers a hardware read. If that also fails, BrightWheel schedules display rediscovery. A displayed request for 0% alone cannot open the power menu. The gesture requires the pending write to finish and a fresh hardware read to confirm zero.

### Display lifetime and idle cost

The tray owns the physical monitor handle and the DLL supplying the write function. Before switching displays, rebuilding the monitor list, or releasing those resources at exit, it discards waiting work and waits for the in-flight driver call. A slow driver can delay those operations. Completion messages carry no monitor pointer or brightness value. They prompt the tray to inspect the current result, so an old notification cannot apply an old level to a newly selected display.

The C++ worker keeps its lock, condition variable, pending slot and result in fixed-size storage. It allocates no queue per wheel event and keeps no worker thread between completed bursts. The production path has no artificial delay, periodic worker timer, or async runtime. See [worker synchronization](monitor-worker.h), [tray and display integration](BrightWheel.cpp), and the [Rust implementation](rust-mirror/#how-the-rust-worker-runs).

### Measured behavior

On one Windows 11 laptop with warm Flux active, a test sent ten five-point steps 10 ms apart, from 30% to 80%. A simulated external monitor spent 50 ms in each write. The driver checked all ten tray values and the final hardware target.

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
