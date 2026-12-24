<p align="center">
  <img src="developer/BrightWheel.png" width="154" alt="BrightWheel % — half-bright sun">
</p>

# BrightWheel

**Lightweight hover-and-scroll brightness control for Windows 11.** Hover over the sun by the clock and scroll with your mouse or two fingers. Right-click to change the step size or turn on warmer evening colors.

## Install or uninstall

Use a download link below. From the file list above, open the filename and click **Download raw file** (↓).

| Choose one | What to do |
| --- | --- |
| **[Download Install.exe](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Install.exe)** | Double-click to install or update. BrightWheel opens in the tray. |
| **[Download Uninstall.exe](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Uninstall.exe)** | Double-click and confirm to remove the app and saved settings. |
| **[Download both as a ZIP](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/BrightWheel.zip)** | Right-click the ZIP → **Extract All** → open **Install** or **Uninstall**. |

Windows 11 x64 · Compatible built-in laptop displays only · No admin rights required<br>
The files are unsigned. Windows may show a warning. Only run downloads you trust.

## Low RAM by design

BrightWheel uses native C++ and reads the display directly. It waits for Windows events instead of constantly checking brightness. When idle, it asks Windows to release resident memory.

On one laptop, private RAM fell from **1.29 MiB at launch to 0.12 MiB idle**. Private committed memory stayed at 1.84 MiB. Usage varies.

## Developers

[Source and build instructions](developer/) · [Contributing](developer/CONTRIBUTING.md) · [Apache 2.0](LICENSE.txt)
