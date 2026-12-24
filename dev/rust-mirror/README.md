# BrightWheel in Rust

A source-only companion to the [C++ release](../BrightWheel.cpp) for Windows 11 x64. Both use the same Windows APIs, tray icons and Flux schedule. The Rust version uses the standard library and the `windows-sys` bindings. The [installer](../../README.md#install-or-uninstall) ships C++.

## Follow one scroll

Start at `hover` in [tray.rs](src/tray.rs). It places a transparent input window over the sun. When Windows sends that window a wheel event, `wheel` in [main.rs](src/main.rs) accumulates small touchpad deltas into brightness steps. `Displays::write` in [display.rs](src/display.rs) applies the new level. Back in `tray::update`, the percentage label and icon reflect the result.

| File | What to look for |
| --- | --- |
| [src/main.rs](src/main.rs) | Startup, saved settings, the Windows message loop and the hold-at-zero power gesture. The heap cleanup runs before window creation. |
| [src/tray.rs](src/tray.rs) | Icon tiers, hover label, menu order and the display picker. |
| [src/display.rs](src/display.rs) | Laptop panel requests and external monitor controls. A `Drop` implementation releases each physical monitor handle. |
| [src/display_worker.rs](src/display_worker.rs) | An on-demand thread writes the latest requested external brightness. The tray receives a completion message when the burst ends. |
| [src/flux.rs](src/flux.rs) | Local time → tint strength → color matrix. Tracks the last applied tint so another app’s filter is preserved. |
| [build.rs](build.rs) | Compiles the shared [Windows resources](../BrightWheel.rc), including the segment-heap manifest and four icons. |
| [Cargo.toml](Cargo.toml) · [Cargo.lock](Cargo.lock) | The first selects Windows bindings and release settings. The second pins dependency versions. |
| [.gitignore](.gitignore) | Keeps Cargo’s local build output out of Git. |

## How the Rust worker runs

The tray uses a Windows message loop, and the monitor API exposes a blocking write. Here, asynchronous means the tray can accept the next scroll while that write is in progress. The mirror uses a standard-library thread for the duration of a burst. A Tokio runtime or a task per scroll would add scheduling machinery to a device that accepts one write at a time.

**Who owns what.** The tray owns `Displays`, the selected monitor, and the loaded driver API. While a burst is active, it also owns a `Worker` with a `JoinHandle`. An `Arc<Mutex<Burst>>` shares four pieces of state with the worker: the newest pending target, the last confirmed hardware value, the last write’s failure flag, and whether the thread has finished its loop. The background thread never draws the label or changes the selected monitor. [Worker source](src/display_worker.rs) · [Display ownership](src/display.rs)

**The lock ends before the driver call.** The worker takes the pending target, drops the mutex guard, and calls the Windows function. The tray can acquire the mutex during that call and replace the waiting target. On return, the worker records success or failure and checks the slot again. If a user reverses direction and the pending target already matches the last confirmed value, a redundant write can be skipped. After a failed call the worker still attempts a newer pending request.

**Finishing a burst.** The worker marks the burst done and posts `DISPLAY_WRITE_DONE`. The tray harvests the current worker’s result and updates the level or reads the hardware again after a failure. Input can arrive between the worker marking itself done and the tray receiving the notification. In that case the submission path collects the completed worker and can start a new burst. A late notification simply checks the worker the tray owns at that moment. [Submission and result handling](src/display.rs) · [Message dispatch](src/main.rs)

**Keeping Win32 handles valid.** Moving a raw handle into a thread does not extend its Windows lifetime. Before closing a monitor or unloading its driver functions, the owner clears pending work and joins its worker. Only the call already inside the driver may need to finish. On the built-in panel the mirror takes the direct LCD path and never creates this worker.

The external-display unit test exercises the real dispatch code with a delayed fake driver, including failure recovery, coarse hardware levels, and selection changes. The C++ guide records the [shared benchmark and its limits](../README.md#measured-behavior).

## Build and try it

On Windows 11 x64, install rustup and the [MinGW-w64 tools used by the C++ build](../README.md#build-and-test). Keep this folder inside `dev` so Cargo can find the shared resources. From `dev/rust-mirror`, run in PowerShell:

```powershell
$env:Path = "C:\msys64\mingw64\bin;$env:Path"
rustup toolchain install stable-x86_64-pc-windows-gnu
cargo +stable-x86_64-pc-windows-gnu test --release --locked
cargo +stable-x86_64-pc-windows-gnu build --release --locked
.\target\release\brightwheel.exe --displays | Out-Host
```

The tests cover scroll timing, the Flux schedule and display ranges. `--displays` lists compatible hardware. To try the tray, exit the installed BrightWheel and run `target\release\brightwheel.exe`. Both builds share preferences and a single-instance lock. For a temporary trial, leave **Start with Windows** as it is. Exit the mirror and open BrightWheel from Start to switch back.

To exercise the panel, menus and tint, exit both tray apps and run `.\target\release\brightwheel.exe --test | Out-Host`. This briefly changes brightness and color and attempts to restore them. [Apache 2.0 license](../../LICENSE.txt)
