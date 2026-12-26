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

## Launch, install or uninstall

| Windows 11 x64 | Download, then double-click |
| --- | --- |
| [**BrightWheel.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/BrightWheel.exe) | Open BrightWheel. Look for the sun by the clock. |
| [**Install.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Install.exe) | Install or update BrightWheel. Look for the sun in the system tray. |
| [**Uninstall.exe**](https://github.com/soedarsono/BrightWheel/raw/refs/heads/main/Uninstall.exe) | Confirm removal of the app and saved settings. |

BrightWheel uses your laptop's own screen by default. On a desktop, it selects the first monitor that reports adjustable brightness. 

For external monitors, enable **DDC/CI** in the monitor's own menu.

## Low-RAM design

With Flux on, the installed app used **40 KiB of private RAM** 5.6 seconds after launch on our test laptop. A [separate replay](dev/ENGINEERING.md#opening-display-settings) peaked at **700 KiB** for BrightWheel and its Display settings helper together.

| Windows 11 app | Idle (KiB) | Idle vs. BrightWheel | Peak (KiB) | Peak vs. BrightWheel |
| --- | ---: | ---: | ---: | ---: |
| **BrightWheel (Flux on)** | 48 | 1.0× | 996 | 1.0× |
| Volume Mixer (classic) | 3,792 | 79.0× | 3,792 | 3.8× |
| Windows Mobility Center | 4,280 | 89.2× | 4,592 | 4.6× |
| Color Management | 2,104 | 43.8× | 2,104 | 2.1× |
| ClearType Text Tuner | 2,840 | 59.2× | 3,104 | 3.1× |
| Character Map | 2,936 | 61.2× | 2,936 | 2.9× |
| About Windows | 2,052 | 42.8× | 2,052 | 2.1× |
| Calculator | 44,616 | 929.5× | 45,956 | 46.1× |

The table compares an earlier BrightWheel build with other apps on the same Windows 11 laptop, one launch per app. We sampled each main process’s private working set for 15 seconds. The table uses the median of the last five seconds for idle (48 KiB for BrightWheel). Peak is the highest sample over all 15 seconds. BrightWheel runs in the tray while the other apps open windows. Results vary by PC.

## Flux mode

Right-click for **Flux mode**. It adjusts color across all screens on a fixed local schedule.

| Local time | Screen color |
| --- | --- |
| 04:30–06:30 | Warm → neutral |
| 06:30–07:00 | Neutral → slightly cool |
| 07:00–08:00 | Slightly cool |
| 08:00–09:00 | Cool → neutral |
| 09:00–17:30 | Neutral |
| 17:30–19:00 | Neutral → warm |
| 19:00–04:30 | Warm |

[A small lab study](https://pubmed.ncbi.nlm.nih.gov/8979406/) found that warmer room light suppressed melatonin less than cooler light. Choose tint for comfort.

## Developers

[Source and build guide](dev/) · [Contributing](dev/CONTRIBUTING.md) · [Apache 2.0](LICENSE.txt)
