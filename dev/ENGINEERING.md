# BrightWheel engineering notes

[Build and test](README.md#build-and-test) · [Memory counters](MEMORY.md) · [Paired measurements](benchmarks/interaction.csv)

A tray control spends most of its life waiting. It also needs to respond on the first wheel tick after a long pause. We learned to ask three questions about each resource. **When is it needed? How often will it be touched? When can its owner give it back?** The answers differ for a brightness reading, a display handle and a menu surface.

## Follow a four-message gesture

Suppose a laptop starts at 50%, the configured step is 5% and a touchpad sends four deltas of +30. Trace the gesture from [the window procedure](BrightWheel.cpp) through [the panel reader](panel.h) and [the write queue](panel-batch.h).

1. **Locate the sun.** On fresh hover, query Explorer for the current icon rectangle and check the pointer against it. Cache the address of the query function only while its DLL reference is held. Saving the rectangle across independent hovers risks placing a transparent input window over a different icon after the taskbar moves.
2. **Read the panel.** Hover supplies the initial label. A gesture can start seconds later, after a hardware key has changed the level. Read again at the start of that gesture. Keep the power policy with the reading so an AC write preserves the battery value and vice versa.
3. **Accumulate input.** The first three deltas produce no whole notch. Learn the supported levels on that first reading, even if the first event is fractional. Otherwise the fourth message can bypass the queue on a newly discovered LCD. A 101-level display needs only four 32-bit words to represent its capabilities.
4. **Choose a path.** On a panel with every level available, the fourth delta sets the goal to 55%. The next step starts from the pending goal. On a panel with gaps, pick a supported level in the requested direction and apply it directly. A target of 0% or 100% commits immediately. Reaching zero and continuing the gesture below zero are separate actions.
5. **Reconcile with hardware.** Before writing a queued goal, read the panel again. If a hardware key moved the panel to 40%, use 40%. If the gesture reversed to the original level, skip the write. An error can arrive after a driver has applied a command. Recover by reading the device before accepting further work.

A read of supported levels can fail transiently. The old path could consume both attempts on a single wheel tick, first to choose a timing policy and again to write. `PanelReading::probeLevels` records whether this reading has already tried. A later input can use the remaining attempt. [The regression test](tests/pending-test.cpp) counts the calls and verifies both the first failure and the later retry.

### The timer has two deadlines

The queue starts a one-shot timer only for eligible LCD work. It uses a **25 ms quiet period** and a **48 ms limit from the first event**. For inputs at 0, 8, 16 and 24 ms, the last quiet deadline would be 49 ms. The limit brings the scheduled write forward to 48 ms. The first wake can repaint the preview while the input continues. A reversal, an endpoint or departure can finish the batch earlier. OS scheduling and driver time still affect completion.

The queue owns its handle, frequency, timing and shutdown. In a separate test, 64 queued gestures made one clock-frequency query instead of 64. Both versions used one timer and completed all 64 requested writes. Eliminating API calls made ownership clearer. The end-to-end measurements below show how little that tells us about total CPU cost.

When no write is pending, the UI blocks in `GetMessageW`. A pending write waits on the timer and the message queue together. If synchronous input arrives inside a blocked message retrieval, a posted wake lets the loop reconsider what to wait for. If the timer cannot be created or armed, a direct write remains available. Ordinary departure and close flush pending work. Suspend, topology change and session end discard work tied to the old display state.

### Why a simple 25 ms interval was insufficient

In an earlier hardware trial a fixed grouping interval ended one downward sweep at 67% instead of the intended 63%. The quiet-period prototype later matched all 24 live endpoints in three completed launches. Only 15 of those 24 saved battery-plan values matched by the last check at 1,050 ms. The longest measured delay to a write was 49.8 ms, with up to 28.0 ms to paint. Those observations belong to the earlier prototype.

Keep the three outcomes separate when diagnosing a report of reversion. Record the preview, the panel readback and the saved plan value. An on-screen number alone cannot show what will happen after sleep, a reboot or a power-source change. The release leaves power-plan policy to Windows. Hardware persistence remains an open validation item.

## Why the menus mattered more than the arithmetic

An earlier instrumented replay attributed roughly 25.6 million cycles to positioning, activating and hiding six menus and 3.3 million to drawing their rows. The instrumentation adds overhead. It still pointed to window lifetime as a better first experiment than faster integer formatting.

- **Reuse the common shapes.** [The popup code](lite-window.h) keeps a larger Settings window and a smaller power window. Each retains its rounded region until its geometry changes. If the second window is unavailable, the first can host either layout. [The native fallback](menus.h) consumes the same command definitions. An opaque layered surface is optional.
- **Avoid hiding and rebuilding a label that is already covered.** The handoff checks the rounded corners as well as the bounding box. On a vertical wheel dismissal over the icon the existing input pad can resume receiving the gesture. A wheel event over the menu itself dismisses it without forwarding a brightness step.
- **Return ownership on every exit.** Position the popup, acquire focus and capture explicitly, release capture, then hide the popup normally. A faster experimental hide left focus on the invisible menu in ten of ten checks. Reject any improvement that leaves another window unable to receive input.
- **Cache only with invalidation.** The startup check mark reads the Run value once when notification is available. Arm the event before reading to avoid missing a racing edit. A signaled event invalidates the cached answer. If notification is unavailable, query directly. The toggle always rereads the value before changing it. See [the registry tests](tests/startup-key.cpp).

The [popup tests](tests/popup.cpp) cover placement, focus, fallback and resource lifetime. The [power menu tests](tests/power-menu.cpp) exercise both input paths, the gap between icon and menu, and the five-second grace period. Keyboard navigation pauses dismissal until the pointer moves. The same ownership rules apply to Settings, Sleep and More.

## Opening Display settings

The menu can cover the brightness label. On a wheel dismissal, [the meter](BrightWheel.cpp) reuses that surface only when its position, size and last successful draw still match. A different preview or failed paint forces a refresh. [The regression test](tests/hover-reuse.cpp) checks both paths.

Activating **Display settings** used to keep shell resources in the tray for the rest of the session. A short-lived [helper](display-launch.h) now opens the fixed Windows page. The parent requests a 2 MiB working-set limit before resuming the child. If Windows refuses the limit, launch proceeds. A definite failure allows a shell retry. An uncertain result ends the attempt to avoid opening the page twice.

An immediate trim can happen before Windows finishes restoring focus. Reusing the idle timer gives queued messages a chance to finish. A new hover cancels the timer. Two one-shot checks at 31 and 61 seconds can recover pages after worker retirement. They require an idle tray, no monitor work and more than 96 KiB of private residency.

One Windows 11 replay of this build sampled **540 KiB** of private RAM during startup, **240 KiB** during warm-mode interactions and **700 KiB** at the largest simultaneous tray and helper sample. The tray settled at **36 KiB** after launch. Combined private commit briefly reached **4,568 KiB**. The replay used real menu drawing and Windows activation with simulated pointer, LCD and color writes. It excluded the Windows Settings app. Samples can miss brief spikes.

## Why memory comes back after a trim

A working-set trim asks Windows to evict resident pages. It cannot lower a peak private-commit counter already recorded by the OS. The [memory guide](MEMORY.md) explains which counter answers each question.

**Keep the idle path small.** The MinGW build groups the message loop, LCD timer work and several small helpers in a shared code section using [`BW_IDLE`](displays.h). This encourages adjacent placement. Inspect the linked image when compiler flags or toolchains change. The optimization depends on which pages the recurring path actually touches. The loop handles only the owner's callback-free LCD timer directly. Other windows, callbacks and nested menu loops keep normal dispatch.

**Separate launch from interaction.** The C++ entry point requests up to 4,200 KiB of total working set during startup. After tray registration, Flux initialization and UI setup, the request becomes 1,000 KiB. Windows can decline a limit, and process creation begins before the entry point. A busy interaction, a process-lifetime peak and a settled sample describe different intervals.

**Why 4,200 KiB?** Four 15-second launches per allowance on one Windows 11 laptop used the real tray with Flux warm. Raising the startup limit from 2,600 to 4,200 KiB reduced median page faults from 5,642 to 3,878. Sampled peak private RAM rose from 506 to 702 KiB. A 5,000 KiB limit saved only another 42 faults and raised the sampled peak to 738 KiB. The [launch counters](benchmarks/startup-budget.csv) isolate the limit change on the earlier C++ build.

**Keep the first hover cheap.** Registering the icon and negotiating its version use one Shell32 reference. Releasing it before the first rectangle query lets Windows unload registration dependencies. The query then caches the smaller set of exports needed during interaction. Waiting until after the query to unload made first hover pay for loading Shell32 again.

**Wait for a useful cleanup opportunity.** A quiet startup requests a trim at 1.5 seconds. Leaving the UI starts a 4.5-second delay. The handler records intent and the outer loop checks again before trimming. If the display worker is busy, cleanup waits. Repeated trimming during a gesture would turn the next message into a string of faults.

An earlier fixed cleanup around second 33 depended on when Windows retired startup threads. Their exit could reduce commit and simultaneously bring heap pages back into RAM. [`StartupCleanup`](BrightWheel.cpp) now records an initial commit value. It reuses the three-second LCD tick between seconds 27 and 60, while settled and clear of menu, hover and worker activity. The first drop of at least 16 KiB ends observation. Only a working set above 160 KiB then warrants an extra trim. A failed sample or expiry ends the experiment for that process. The thresholds came from one laptop. [Boundary tests](tests/startup-cleanup.cpp) protect the one-shot behavior.

**Measure the observer too.** In a controlled trace, adding the executable path to a process query raised private residency from 40 to 80 KiB. The ten 4 KiB pages comprised eight heap pages, one process environment block page and one page in ntdll. The process gained ten faults while its cycle count and private commit stayed flat. An external reader can make pages resident. Resolve identity once before a timed run and use a process handle for subsequent counter samples. The trace cannot explain every future rise in idle RAM.

## Reading the experiments

### One installed release launch

With Flux enabled during the neutral daytime interval, private commit peaked at **1,408 KiB**. At about 29 seconds private and total residency measured 92 and 168 KiB. The next sample measured 36 and 80 KiB, followed by three samples at 40 and 84 KiB. Current private commit fell from 1,144 to 1,088 KiB. The observation is consistent with the late cleanup policy. The observer did not instrument the call itself. No brightness changes or menu replay were performed in this launch.

### Paired UI replay

These runs used a separate Windows desktop with real popup rendering and **simulated LCD, tray and color application**. The control was the preceding local queue prototype. Each build had five launches in alternating order. Each burst contained three rounds of hover, wheel input, four fractional messages, Settings, wheel dismissal, Sleep, wheel dismissal and pointer departure. A 5.05-second quiet period separated bursts. The table gives medians over five launches for series `c` in the [raw counters](benchmarks/interaction.csv).

| Per three-round burst | Prior first | Release first | Prior after idle | Release after idle |
| --- | ---: | ---: | ---: | ---: |
| Process cycles, millions | 77.71 | 79.59 | 73.52 | 74.93 |
| Page faults | 334 | 333 | 168 | 167 |
| Faults across three Settings openings | 76 | 76 | 41 | 44 |
| Highest sampled private RAM, KiB | 224 | 216 | 196 | 200 |
| Highest sampled total RAM, KiB | 1,000 | 1,000 | 808 | 808 |
| Peak private commit, KiB | 972 | 972 | 972 | 972 |

The control and release both settled at 28 KiB private and 56 KiB total in this synthetic environment. The release median cycle counts were 2.4% higher on first use and 1.9% higher after idle. Run ranges overlapped. The reason to keep the queue cleanup is predictable behavior under failed probes, fractional input and shutdown. The 40-million-cycle goal remains open.

Series `f` compares a separate control with an intermediate 1,200 KiB version. First-burst faults fell from 330 to 251 and Settings faults from 79 to 40. Total active residency rose from 1,000 to 1,140 KiB and median cycles rose from 74.82 to 80.84 million. After idle the difference was just two faults. This version preceded the fractional-input fix. The experiment compares whole builds, so it cannot assign the entire difference to the cap.

A separate 120-opening stress run per build alternated Settings and Sleep. Each iteration sent Home, Down, End and Up, dismissed by wheel or Escape and checked focus and capture. The release kept 18 GDI objects and 13 USER objects from opening 10 through 120. The slowest ready time was 14.44 ms. A previous live outlier of 3,237 faults in one Settings opening did not recur in this replay. Its cause remains unresolved.

### Recalculate the table

Run this from `dev` with Python 3. The `compact` rows represent the final C++ queue and `roomier` the larger-limit experiment. Burst 1 is first use and burst 2 follows idle. Each launch has two rows. Keep the series separate.

```python
import csv
from statistics import median

with open("benchmarks/interaction.csv", newline="", encoding="utf-8") as stream:
    rows = list(csv.DictReader(stream))

for series, candidate in [("c", "compact"), ("f", "roomier")]:
    for version in ("prior", candidate):
        for burst in ("1", "2"):
            runs = [r for r in rows if (r["series"], r["version"], r["burst"])
                    == (series, version, burst)]
            assert len(runs) == 5
            fields = ("cycles", "faults", "settingsFaults", "sampledPrivateKiB",
                      "sampledTotalKiB", "peakCommitKiB")
            print(series, version, burst,
                  {k: median(int(r[k]) for r in runs) for k in fields})
```

## A checklist for the next change

1. Run [the checks](README.md#automated-checks) in both color modes. Keep device mocks in tests. Use the same compiler, single-core setting, display, DPI, power state and Flux phase in each comparison.
2. Start a fresh process for every peak comparison. Record activation, first hover, repeated use and return to idle separately. Alternate order and retain every failed run with its reason. Check the starting residency of each pair.
3. Sample process memory and cycle counters from outside the app. Monitor GDI and USER counts separately. Count all faults as faults unless a trace distinguishes soft faults from storage reads. A process cycle count excludes work in Explorer, the compositor and the GPU.
4. Confirm the menu can give up focus and capture, including when an input reverses direction. Validate the last physical panel value separately from the displayed preview. Record time to paint, time to driver completion and any later reversion. Optical latency requires a separate measurement.
5. Test external monitors with a physical DDC/CI display before generalizing the [worker simulation](README.md#original-write-worker-benchmark). Keep startup and idle tests on the built-in panel separate from hardware discovery.
6. Compare the extracted installer payload with the standalone file and rebuild the source independently. Verify the running path, sign-in preference and saved settings after an upgrade. Preserve one known-good release before retiring experimental builds.
