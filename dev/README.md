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

## Package

Run `.\package.ps1` with NSIS 3.13 on PATH, or pass `-MakeNSIS 'C:\path\to\makensis.exe'`. Test the generated ZIP, then copy only `Install.exe` and `Uninstall.exe` to the repository root. Keep the ZIP local.

## Implementation notes

The read-only `--displays` option reports the laptop brightness interface and physical monitors exposing DDC/CI brightness. BrightWheel checks hardware after a display change or resume. Display choices apply to the current session.

- **Brightness** — Direct LCD requests for laptop panels and the Windows Monitor Configuration API for compatible external monitors. BrightWheel maps each monitor's hardware range to 0–100%. Scrolling down at 0% for one second and at least three wheel steps opens the power menu.
- **Flux** — A desktop color matrix follows the [local schedule](../README.md#flux-mode). The app checks for competing filters and restores its own tint on exit.
- **Memory** — The native executable directly imports four Windows DLLs and embeds the tray icons. It asks Windows to release unused heap pages before creating the tray. An idle timer repeats the cleanup and trims the working set after 8 seconds at launch or 30 seconds after interaction. Monitor discovery releases its DLL when it finds no compatible devices. Flux loads its DLL when applying a tint and releases it when the filter returns to neutral.
- **Settings** — `HKCU\Software\BrightWheel` stores step size and Flux. The current user's Run key handles startup.

## Sign a release

Use a publicly trusted code-signing certificate with its private key accessible to SignTool in the current user's Personal store. Put Windows SDK SignTool on PATH. Supply the certificate thumbprint and your issuer's RFC 3161 timestamp URL.

```powershell
.\package.ps1 -CertificateThumbprint $thumbprint -TimestampUrl $timestampUrl
```

Packaging signs and timestamps the app, uninstaller and installer with SHA-256, verifies each signature and embeds the signed uninstaller in setup. Windows uses the signature to verify the publisher and file integrity. SmartScreen also considers reputation. [Microsoft SignTool reference](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool)
