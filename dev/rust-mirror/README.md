# BrightWheel in Rust

A source-only companion to the [C++ release](../BrightWheel.cpp) for Windows 11 x64. The mirror shares the tray icons, gesture thresholds, five-second menu timeout and Flux schedule. It uses native menus while the C++ app normally draws its own popup. Rust uses `windows-sys` for Win32 and the typed `windows` bindings for Windows Runtime activation. The [installer](../../README.md#launch-install-or-uninstall) ships C++.

## Follow one scroll

[Compare the same gesture in C++ and Rust](../README.md#follow-one-scroll). This learning implementation uses power notifications and writes built-in brightness directly. The release uses a periodic LCD check, a [coalescing queue](../panel-batch.h) and separate reusable popup windows. The [engineering notes](../ENGINEERING.md) explain the trade-offs. Measurements of the C++ executable apply only to that build.

Start at `hover` in [tray.rs](src/tray.rs). It places a transparent input window over the sun. When Windows sends that window a wheel event, `wheel` in [main.rs](src/main.rs) accumulates small touchpad deltas into brightness steps. `Displays::write` in [display.rs](src/display.rs) applies the new level. Back in `tray::update`, the percentage label and icon reflect the result.

**Painting the label.** Windows owns the rounded region after a successful `SetWindowRgn`. The tray remembers its size and retries a failed resize. `MeterFont` owns a single font. Painting takes it out of the cache, restores the previous GDI object, then returns the font. Changes in text height or system fonts invalidate it.

**Returning from sleep.** `invalidate_panel` cancels the menu, clears pending input and stops timers for the old panel. The next detection starts with a fresh handle. The regression test sends power and display messages to a message-only window without changing screen brightness.

| File | What to look for |
| --- | --- |
| [src/main.rs](src/main.rs) | Startup, the Windows message loop and the hold-at-zero power gesture. The heap cleanup runs before window creation. |
| [src/registry.rs](src/registry.rs) | Saved preferences and startup path checks using the Windows registry API set. |
| [src/tray.rs](src/tray.rs) | Icon tiers, hover label, menu order and the display picker. |
| [src/display.rs](src/display.rs) | An `OwnedHandle` keeps the LCD open between reads and writes. Power and display changes, failed requests and shutdown release it. External monitors have separate handles. |
| [src/display_worker.rs](src/display_worker.rs) | One on-demand thread discovers and reads external monitors, then coalesces brightness writes during scrolling. |
| [src/launcher.rs](src/launcher.rs) | Opens the fixed Display settings URI in a budgeted child process. Only definite failures allow a retry. [Compare C++](../display-launch.h). |
| [src/flux.rs](src/flux.rs) | Local schedule and tint ownership. [Tests](src/flux/tests.rs) simulate failed writes and competing filters. |
| [src/flux/desktop_color.rs](src/flux/desktop_color.rs) | Adaptive Flux tries the undocumented User32 API only on x64 version 10.0.26100.10248. Other versions and failed checks use Windows Magnification. |
| [build.rs](build.rs) | Compiles the shared [Windows resources](../BrightWheel.rc), including the segment-heap manifest and four icons. |
| [Cargo.toml](Cargo.toml) · [Cargo.lock](Cargo.lock) | The first selects Windows bindings and release settings. The second pins dependency versions. |
| [.gitignore](.gitignore) | Keeps Cargo’s local build output out of Git. |

## How the Rust worker runs

For the built-in panel, the tray calls the LCD interface directly. The first write queries the panel's supported steps. If a hardware key races with wheel input, the next step refreshes the actual level. The external display worker starts on demand when the display picker opens, when an external display needs an update, or when no built-in panel is available.

**Ownership.** The tray keeps a snapshot of each monitor's identity, label and brightness range. An `Inventory` owns the physical handles and driver library. The worker takes exclusive ownership of that inventory while a call runs and puts it back when the burst ends. The inventory drops the handles before unloading the library. [Display ownership](src/display.rs)

**One pending request.** The worker takes the next request under a mutex and unlocks it before entering the driver. New scroll events replace a pending write with the latest target. At the end of a burst the worker posts `DISPLAY_DONE`. Only the tray draws the label or opens menus. [Worker source](src/display_worker.rs)

**Reconciliation.** A hover shows the cached brightness immediately. If the user scrolls during the read, the tray previews each step. Once the read returns, `PendingSteps` applies the gesture to the fresh level, preserving direction changes at 0% and 100%. Leaving the icon cancels that adjustment. After a failed write the worker reads the actual level before reporting its result. Each wheel event checks for a finished request before calculating its next target, even if the completion message is still in the queue. [Message dispatch](src/main.rs)

**Disconnects.** A failed read schedules up to five discovery retries with increasing delays. The selected device's identity survives a disconnect, so a scroll cannot silently switch to the laptop panel. Changing the selection cancels queued work while an in-flight driver call retains its own handles. At exit, the tray shuts down before waiting for that call to return.

To check this without a monitor, run `cargo +stable-x86_64-pc-windows-gnu test --locked deferred_steps`. The test compares the compact calculation with applying two steps in order at all 101 starting levels.

The simulated display test covers delayed reads and writes, a failed write followed immediately by another step, coarse hardware levels and selection changes.

## Build and try it

The [combined Windows checks](../README.md#automated-checks) run both implementations. To work only on Rust, follow the steps below.

On Windows 11 x64, use Rust 1.100 or newer for `ChildExt::main_thread_handle`. Install rustup and the [MinGW-w64 tools used by the C++ build](../README.md#build-and-test). Keep this folder inside `dev` so Cargo can find the shared resources. From `dev/rust-mirror`, run in PowerShell:

```powershell
$env:Path = "C:\msys64\mingw64\bin;$env:Path"
rustup toolchain install stable-x86_64-pc-windows-gnu
cargo +stable-x86_64-pc-windows-gnu test --release --locked
cargo +stable-x86_64-pc-windows-gnu build --release --locked
.\target\release\brightwheel.exe --displays | Out-Host
```

Add `--features standard-color` to the Cargo build command to use Magnification everywhere. The tests also cover scroll timing, label formatting, the Flux schedule and brightness ranges. `--displays` lists compatible hardware. To try the tray, exit the installed BrightWheel and run `target\release\brightwheel.exe`. Both builds share preferences and a single-instance lock. For a temporary trial, leave **Start with Windows** as it is. Exit the mirror and open BrightWheel from Start to switch back.

To exercise the panel, menus and tint, exit both tray apps and run `.\target\release\brightwheel.exe --test | Out-Host`. This briefly changes brightness and color and attempts to restore them. [Apache 2.0 license](../../LICENSE.txt)
