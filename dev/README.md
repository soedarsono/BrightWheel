# BrightWheel development

[App and downloads](../README.md) · [C++ source](BrightWheel.cpp) · [Contributing](CONTRIBUTING.md)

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

- **Brightness** — Win32 messages and direct LCD requests. A full wheel step is 120 units. Scrolling down at 0% for one second and at least three steps opens the power menu.
- **Flux** — A desktop color matrix follows the [local schedule](../README.md#flux-mode). The app checks for competing filters and restores its own tint on exit.
- **Memory** — A one-shot timer trims the working set after 8 seconds at launch or 30 seconds idle after interaction. Measure private resident bytes separately from committed bytes.
- **Settings** — `HKCU\Software\BrightWheel` stores step size and Flux. The current user's Run key handles startup.
