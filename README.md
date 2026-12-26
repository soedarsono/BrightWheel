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

## Low-RAM & Efficient CPU Design

BrightWheel reuses its menus and brightness label, then releases memory after a pause. In [earlier tests](dev/benchmarks/) with Flux on, the **C++ release** used **40 KiB of private RAM at idle** after launch. When we replayed the same gestures in both builds, C++ used **60% fewer CPU cycles** and recorded **82% fewer page faults** than the Rust mirror. Rust used fewer cycles and had fewer faults at startup.

| Test | Build | Peak RAM | Idle RAM | Peak private commit | CPU cycles | Page faults |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Launch | C++ | 516 KiB | 40 KiB | 1,412 KiB | 47.6M | 5,525 |
| Launch | Rust | 1,168 KiB | 88 KiB | 1,696 KiB | 40.3M | 2,499 |
| Interaction | C++ | 224 KiB | 28 KiB | 972 KiB | 106.9M | 525 |
| Interaction | Rust | 722 KiB | 152 KiB | 1,720 KiB | 269.8M | 2,970 |

Medians from one Windows 11 laptop with Flux on. RAM is the sampled private working set. Peak commit covers each process from startup. We measured three real tray launches and six separate interaction runs per build. The replay rendered real menus with simulated input, panel and tint changes. [Test details and data](dev/benchmarks/)

<details>
<summary>Compare launch RAM and CPU cycles with Windows utilities</summary>

| Windows 11 app | Idle RAM | Peak RAM | Peak vs. C++ | CPU cycles in 15 s |
| --- | ---: | ---: | ---: | ---: |
| BrightWheel (C++) | 40 KiB | 516 KiB | 1.0× | 47.6M |
| BrightWheel (Rust) | 88 KiB | 1,168 KiB | 2.3× | 40.3M |
| About Windows | 1,896 KiB | 1,948 KiB | 3.8× | 198.8M |
| Volume Mixer (classic) | 3,332 KiB | 3,524 KiB | 6.8× | 560.0M |
| Windows Mobility Center | 4,248 KiB | 4,604 KiB | 8.9× | 404.3M |
| Color Management | 1,756 KiB | 2,028 KiB | 3.9× | 305.0M |
| ClearType Text Tuner | 2,508 KiB | 2,816 KiB | 5.5× | 195.3M |
| Character Map | 2,580 KiB | 3,132 KiB | 6.1× | 581.0M |

We launched each Windows utility once and each BrightWheel build three times. The utilities opened windows while BrightWheel stayed in the tray. These numbers compare launch costs for different tasks on the same PC.

</details>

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
