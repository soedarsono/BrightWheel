# BrightWheel benchmarks

These measurements cover the [C++ release and Rust mirror at fccaadf](https://github.com/soedarsono/BrightWheel/tree/fccaadf673036c936ace40fbc920decfef20471f) on one Windows 11 x64 laptop. The built-in display was selected, Flux was on during its neutral daylight period, and the scroll step was 5%. The installer ships C++.

## How to read the numbers

- **RAM** is the private working set in KiB. Peak RAM is the largest sample in the named phase. Brief spikes can fall between samples. Total working set includes shared pages.
- **Peak private commit** is the process high-water mark from creation through the observation, including pages that may have left RAM. Each replay started a fresh instrumented process, so its peak can be below the normal launch figure.
- **CPU cycles** come from Windows’ \`QueryProcessCycleTime\`. They measure work charged to that process. Clock speed, scheduling and background activity vary. They cannot tell us battery life or CPU utilization.
- **Page faults** include soft and hard faults. A fault does not imply a disk read.

## Launch and idle

[Launch counters](flux-launch.csv) cover the first 15 seconds of each unmodified process. We ran one tray app at a time in the order Rust, C++, C++, Rust, Rust, C++. We sampled continuously for the first 300 ms, then at approximately 2 ms until one second and 10 ms thereafter. Each idle value is the median private working set over the last five seconds. The README reports medians across launches. C++ idle ranged from 40 to 84 KiB, with peak private RAM of 516–532 KiB. Rust idle was 88 KiB and peaks ranged from 1,160 to 1,196 KiB.

Each Windows utility ran once on a separate desktop. We checked for a visible window in the measured process. Tray apps and windowed utilities perform different tasks. The comparison excludes Explorer, the compositor and other processes. The \`idlecycles\` column counts only the final five seconds. A zero means no cycles were recorded in that short interval.

## Interaction

[Replay counters](flux-replay.csv) cover six paired launches per implementation. C++ ran first in pairs a, d and e. Rust ran first in b, c and f. Each run had two bursts separated by 5.3 seconds of quiet. Each burst repeated the following sequence three times.

1. Hover over the tray icon at 75% brightness.
2. Scroll down to 70%, then send four fractional deltas of +30 to reach 75%.
3. Open Settings and scroll down to dismiss it at 70%.
4. Double-click to open Sleep and scroll up to dismiss it at 75%.
5. Leave the icon.

The harness checked the brightness targets and menu visibility. It used real Windows rendering on isolated desktops, a fixed tray rectangle, simulated cursor and panel I/O, and no physical tint writes. Rust used native menus and C++ used its custom popup windows. The Rust probe allowed 3 ms for the native menu window to settle. These figures compare the two implementations. The runs exclude the Display settings helper, external monitors and the cost of real hardware writes.

For each launch, add both bursts’ cycles and faults, take the larger active RAM sample, and use the second burst’s final commit high-water mark and idle reading after 5.3 seconds. Then take the median of each metric across the six launches. The \`peakSinceStart\` column includes replay startup and both bursts. Counters do not include the separate sampler’s CPU work. Some other tests ran concurrently.

The first Settings opening accounted for a median **54 faults in C++ and 948 in Rust**. Rust needed fewer faults during normal startup. The two builds differ in their menu, heap, startup and display strategies, so these measurements cannot isolate the cost of a single choice.

## C++ startup allowance

[Startup data](startup-budget.csv) comes from a separate session with a verified warm tint. Each row covers 15 seconds in the real Windows tray with no interaction. Private RAM is sampled, including a median idle reading over the last five seconds. The peak total working set includes initialization before the program can request a limit. Tray readiness is the first observed nonempty icon rectangle.

The `limit` series varies only the startup allowance in [the previous source](https://github.com/soedarsono/BrightWheel/tree/e1d87bb). In the `retest` series, the previous executable and the candidate shipped in this tree each ran four times. Median cycles fell from 47.91M to 42.30M and page faults from 5,585 to 3,903. Peak private RAM rose from 522 to 704 KiB. Both reached 40 KiB at early idle. Longer runs can rise above this as Windows starts background work. These small samples describe one laptop.

[Earlier interaction experiments](interaction.csv) used different builds and timing. See the [engineering notes](../ENGINEERING.md) for context.
