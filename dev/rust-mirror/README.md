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
