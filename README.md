<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="dev/assets/BrightWheel-dark.svg">
    <img src="dev/assets/BrightWheel.svg" width="600" alt="BrightWheel%">
  </picture>
</p>

<p align="center">
  <strong>Lightweight hover-and-scroll brightness control for Windows 11 x64</strong><br>
  <em>The code should be easy to adapt to other simple use cases.</em>
</p>

<p align="center">
  <a href="LICENSE.txt"><img src="dev/assets/license.svg" alt="License: Apache 2.0"></a>
  <a href="https://x.com/soedarsono_aj"><img src="dev/assets/x.svg" alt="X: @soedarsono_aj"></a>
</p>

1. Hover over the Sun! 
2. Scroll (or two-fingers) to change brightness!

Right-click for More

## Install or uninstall

| Windows 11 x64 | Download, then double-click |
| --- | --- |
| [**Install.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Install.exe) | Install or update BrightWheel. Look for the sun in the system tray. |
| [**Uninstall.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Uninstall.exe) | Confirm removal of the app and saved settings. |

The installer runs under your Windows account. These downloads are unsigned, so Windows may show **Unknown publisher**.

BrightWheel uses your laptop's own screen by default. On a desktop, it selects the first monitor that reports adjustable brightness. Right-click → **Brightness display** to switch monitors or detect displays again. For external monitors, enable **DDC/CI** in the monitor's own menu if available. The monitor, driver and connection must support brightness control.

## Low-RAM design

With Flux on, BrightWheel peaked at **about 4 MiB of private commit** during startup and scrolling on one Windows 11 laptop. Idle private RAM was **0.5 MiB**, less than one-twelfth of an early build’s 12.7 MiB. An experimental HDR tint renderer peaked near 80 MiB of private commit on the same PC.

## Flux mode

Right-click the tray icon and select **Flux mode**. It adjusts color across all screens on a fixed local schedule.

| Local time | Screen color |
| --- | --- |
| 04:30–06:30 | Warm → neutral |
| 06:30–07:00 | Neutral → slightly cool |
| 07:00–08:00 | Slightly cool |
| 08:00–09:00 | Cool → neutral |
| 09:00–17:30 | Neutral |
| 17:30–19:00 | Neutral → warm |
| 19:00–04:30 | Warm |

[A small lab study](https://pubmed.ncbi.nlm.nih.gov/8979406/) found that warmer room light suppressed melatonin less than cooler light. Choose the tint for comfort.

## Developers

[Source and build guide](dev/) · [Contributing](dev/CONTRIBUTING.md) · [Apache 2.0](LICENSE.txt)
