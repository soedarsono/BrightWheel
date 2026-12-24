<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="dev/assets/BrightWheel-dark.svg">
    <img src="dev/assets/BrightWheel.svg" width="600" alt="BrightWheel%">
  </picture>
</p>

<p align="center">
  <strong>Lightweight hover-and-scroll brightness control for Windows 11</strong><br>
  <em>Not All AI-Inventions have to change the world~</em>
</p>

<p align="center">
  <a href="LICENSE.txt"><img src="dev/assets/license.svg" alt="License: Apache 2.0"></a>
  <a href="https://x.com/soedarsono_aj"><img src="dev/assets/x.svg" alt="X: @soedarsono_aj"></a>
</p>

Hover over the sun by the clock and scroll with your mouse or two fingers to change brightness. Right-click to choose the step size, enable Flux mode or start BrightWheel at sign-in.

## Install or uninstall

| Windows 11 x64 | Download, then double-click |
| --- | --- |
| [**Install.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Install.exe) | Install or update BrightWheel. Look for the sun in the system tray. |
| [**Uninstall.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Uninstall.exe) | Confirm removal of the app and saved settings. |

No extraction or admin rights needed. The files are unsigned, so Windows may show a warning. Brightness control requires a compatible built-in display.

## Low RAM by design

BrightWheel uses native C++ and responds to Windows events instead of polling the display. When idle, it asks Windows to release resident pages.

On one laptop, private resident memory dropped from **1.29 MiB at launch to 0.12 MiB idle**. Private committed memory stayed at 1.84 MiB. Results vary.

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

[A small lab study](https://pubmed.ncbi.nlm.nih.gov/8979406/) found that warmer room light suppressed melatonin less than cooler light. [A randomized trial of screen filters](https://pubmed.ncbi.nlm.nih.gov/34176370/) found no significant sleep benefit. Choose the tint for comfort.

## Developers

[Source and build guide](dev/) · [Contributing](dev/CONTRIBUTING.md) · [Apache 2.0](LICENSE.txt)
