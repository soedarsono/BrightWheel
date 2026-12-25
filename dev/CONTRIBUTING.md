# Working on BrightWheel

Start with the [build instructions](README.md#build-and-test). Keep changes focused and preserve the single-process, event-driven design.

## Code map

| Area | Entry points |
| --- | --- |
| [Laptop panel](panel.h) | `PanelReading`, `PanelLevels::target` |
| [External displays](displays.h) and [worker](monitor-worker.h) | `PendingSteps`, `finishDisplayWrite`, `MonitorWorker` |
| [Local-time schedule and desktop color](flux.h) | `strength`, `tint`, `setColor`, `schedule` |
| [Icons, input and readout](BrightWheel.cpp) | `sun`, `Scroll::apply`, `hover`, `paint` |
| [Menu rows](choices.h), [popup](lite-window.h) and [command handling](menus.h) | `prepareChoices`, `popup`, `executeMenuCommand` |
| [Windows messages and lifecycle](BrightWheel.cpp) | `proc`, `runApp`, `entry` |

For the Rust equivalents, see the [mirror guide](rust-mirror/).

## Before submitting a change

- Build from a clean copy. Keep machine-specific paths, local build outputs, generated libraries, logs and screenshots containing personal information out of commits.
- Run [the automated checks](README.md#automated-checks), then run the documented hardware self-test where supported. Record the Windows version, display type and any tests skipped. Never automate actual sleep, restart or shutdown for a smoke test.
- Check mouse wheel and high-resolution touchpad input, all four icon tiers, popup dismissal, and the 0% gesture. Cancel the power menu without executing an action.
- Check Flux on and off, color restoration on **Turn OFF BrightWheel**, and that changes do not override a pre-existing accessibility filter. For schedule edits, update the boundary assertions in [tray-state.cpp](tests/tray-state.cpp) and the [Flux table](../README.md#flux-mode) together.
- Compare startup time, response to the first scroll after idle, and memory during use and after 30 seconds idle. Report private committed bytes separately from resident bytes. Preserve responsiveness and avoid recurring idle work.

## License

Unless explicitly stated otherwise, contributions intentionally submitted for inclusion in BrightWheel are licensed under the [Apache License, Version 2.0](../LICENSE.txt).
