# How BrightWheel keeps memory low

[Build instructions](README.md#build-and-test) · [Tray and input](BrightWheel.cpp) · [Regression tests](tests/) · [Engineering notes and experiments](ENGINEERING.md)

A useful measurement starts with a fresh launch. Hover, scroll, open both menus and leave the app alone. Three different costs show up along that path.

| Windows counter | What it answers | What moves it |
| --- | --- | --- |
| Peak private commit | How much private memory did Windows have to back at the busiest instant? | Overlap between initialization, heaps, stacks, writable DLL pages and driver work |
| Private working set | How much physical RAM currently holds private pages for this process? | Pages touched recently, working-set policy and memory pressure |
| Total working set | How much physical memory is currently mapped into the process, including shared pages? | All of the above plus code, fonts and other shareable mappings |

A page can leave RAM while the process still owns its committed storage. The peak counter also remembers an earlier high point until the process exits. This is why we measure both the cost of first use and the cost of keeping the icon around. [Windows process memory counters](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex2)

## A launch, a gesture and a return to idle

### Keep initialization work from overlapping

[build.ps1](build.ps1) compiles one native x64 program with size optimization, link-time optimization, a custom entry point and no linked C++ runtime. The linker drops unused sections. The code sets nonzero defaults explicitly in `initializeDefaults`, allowing writable globals to start in zero-filled storage. [Text](text.h) builds short labels in caller-owned buffers. The usual launch has no switches, so `entry` can skip command-line tokenization.

The previous executable linked Shell32 at startup. The build now checks for exactly three direct DLL imports, Kernel32, User32 and Gdi32. Windows still loads other modules. [ShellModule](tray-shell.h) shares one Shell32 reference between initial registration and version negotiation. Startup releases it when both calls return. The first rectangle query reopens the leaner path and caches the exports for subsequent hovers and icon changes. [Registry](registry.h) tries the registry API set before loading Advapi32. The power library is requested only for Sleep.

The packaged app uses the classic heap. It asks Windows to reclaim unused heap resources before creating windows and once more after startup, when the shell, fonts and regions are ready. BrightWheel registers its icon and starts Flux before the first working-set trim. This keeps startup code resident while the shell and display APIs finish initializing. Heap reclamation may release committed pages. A working-set trim can only evict resident pages. [Heap optimization](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsetinformation) · [Working-set trimming](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-emptyworkingset)

### Make each scroll cheap

The UI thread keeps one shared-access LCD handle. On a new gesture, [PanelReading](panel.h) queries capabilities if needed and records the 101 possible percentages in four 32-bit words. A failed query gets one later attempt. The timing decision and the write share that probe. A failed level read invalidates the handle. A failed write may already have reached the panel, so the app never replays it automatically.

The app reads the panel on hover and again at the start of a gesture. That first step uses the same reading to select the AC or battery setting. Inside a burst it keeps the in-flight level because a driver can briefly return the previous value. While the label is hidden, the tray checks the LCD every three seconds. Hardware keys may take that long to update the icon. Hover uses its own faster timer. Menus and external displays skip the LCD check. When the icon changes tier, the label paints before BrightWheel calls Explorer.

[PanelBatch](panel-batch.h) combines pending steps on a continuous LCD and commits the latest goal after 25 ms of quiet or at a scheduled limit of 48 ms from the first input. Reversal can eliminate a write entirely. After a fresh read, a changed hardware value takes priority. Departure normally flushes pending work. Suspend and topology changes discard it. Sparse panels and endpoints use the direct path. A separate 12 ms timer groups rapid label repaints. The icon changes at boundaries between 0, 1–33, 34–66 and 67–100%. [Fonts](fonts.h) caches font handles and line metrics by DPI.

### Reuse popup windows and bound temporary storage

[LitePopup](lite-window.h) normally reuses separate windows for the larger Settings and smaller power menus. Compatible geometry permits reuse of a rounded region. If only one window is available, both layouts can share it. The [native fallback](menus.h) draws the same [commands](choices.h) if the custom path is unavailable. The normal path needs no global mouse hook.

The 12 settings rows share a fixed [arena](arena.h). Each row holds a command, flags and a borrowed label. Resetting the arena rewinds one index. Only trivially copyable records belong here. Handles and other resources still need explicit cleanup. A separate [scan arena](scan-space.h) lets the monitor worker enumerate devices while the UI owns its rows.

At a confirmed 0%, a downward touchpad gesture needs 250 ms and 90 wheel units. A conventional wheel needs 500 ms and 180 units. Both conditions must hold. The step that reaches zero is excluded. A reversal or a gap over 430 ms resets the attempt. [Windows input-source reporting](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcurrentinputmessagesource) identifies touchpads where available. Fractional deltas also qualify, so some precision mice can use the shorter gesture.

A single left-click does nothing. Double-click the sun at any brightness to open Sleep and More. Right-click opens settings. A vertical scroll over the sun dismisses any menu and transfers the first delta to brightness control, including fractional touchpad input. Scrolling over the menu dismisses it without changing brightness. Both menu implementations share a five-second pointer-away timer. Returning to the icon, the gap or the menu resets it. Keyboard navigation pauses the countdown until the pointer moves. All pages close on scroll in either direction, horizontal movement or a zoom gesture. A continued downward swipe at zero must pause before it can reopen Sleep.

### Keep hardware work proportional to the hardware present

A laptop with a working built-in panel can launch without loading the external-monitor API. Opening the picker starts discovery when necessary. The common case fits two temporary physical-monitor records and two retained displays in fixed storage. Larger inventories grow on the heap. Before reusing those records, the owner closes the physical handles and releases the library.

A [short-lived worker](monitor-worker.h) serializes slow DDC/CI calls. A single pending request holds the latest absolute target. A worker waiting on the driver holds no queue lock, and no worker waits between bursts. The [display lifecycle](README.md#asynchronous-external-monitor-controls) covers reconnection, failure recovery and safe shutdown. A displayed 0% can be rounded, so an external monitor must confirm its raw minimum before the power menu opens.

### Schedule color changes and give back cold pages

[Flux](flux.h) reads the clock once per schedule update. It skips identical minutes, checking at least every half hour while enabled. It compares the current color matrix with its last successful write before changing or restoring it. If another program owns the tint, Flux pauses and retries once per minute. Reusing the paused session avoids repeated initialization. Returning to neutral releases the session, except for the single neutral minute at 06:30 between warm and cool.

[Adaptive Flux](README.md#adaptive-flux) stores the last confirmed tint and the pending request as two integer strengths. After a failed readback, the fallback reconstructs both matrices and checks the current desktop before writing. This avoids repeating a successful write or replacing an unrelated filter. A Windows update can change which API runs.

At the executable entry point BrightWheel requests a 4,200 KiB maximum total working set. After initialization it asks for 1,000 KiB and leaves that limit in place across gestures. A quiet startup requests a trim after 1.5 seconds. After interaction the delay is 4.5 seconds. The message loop waits until the handler returns and the monitor worker is quiet. Windows can reject a limit. Earlier initialization can also exceed it. A trim can add page faults on reuse. [Working-set limits](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-setprocessworkingsetsizeex)

Two Windows threads exited around 30 seconds into our startup traces. Heap pages became resident again even as private commit fell. A tighter working-set limit caused extra page faults. The main loop now handles the owner's periodic LCD check directly when the timer has no callback. It leaves other messages and nested menu loops on their usual paths.

[StartupCleanup](BrightWheel.cpp) uses the existing three-second LCD cadence. From 27 seconds until 60 seconds, it checks a quiet process for a drop of at least 16 KiB below initial private commit. The first qualifying drop ends observation. A working set above 160 KiB then triggers a single additional trim. A failed sample or expiry also ends observation. [Startup tests](tests/startup-cleanup.cpp) exercise these boundaries.

In an earlier fixed-delay build with warm Flux on, three launches on one Windows 11 laptop each settled at 40 KiB before use and 64 KiB about seven seconds after four rounds of hover, full and fractional scrolling, Settings and Sleep. Peak private commit ranged from 1,408 to 1,420 KiB. The previous build also settled at 64 KiB after use. Active page faults averaged 1.5% higher, with overlapping run ranges. Retest both cold and repeated interactions before adjusting the budget.

The package sets the single-processor image flag. Windows chooses the logical processor. The monitor worker can still run while the UI waits for messages. Omit `-SingleCore` to compare unrestricted scheduling on another PC. Use `-SegmentHeap` to isolate the allocator change.

## Earlier measurements on one Windows 11 x64 laptop

These measurements predate the grouped label redraws. The installed build ran with Flux enabled during the neutral daytime interval. For morning and evening, instrumented builds used a simulated clock, a real Explorer icon, real LCD queries, simulated brightness writes and disabled power actions. The observer verified each color matrix independently.

| Build and local time | Peak private commit | Highest sampled private RAM during interaction | Private RAM after idle | 95th percentile input to paint |
| --- | ---: | ---: | ---: | ---: |
| Adaptive, 07:55 | 1,400 KiB | 268 KiB | 56 KiB | 4.32 ms |
| Adaptive, 20:00 | 1,408 KiB | 240 KiB | 56 KiB | 3.04 ms |
| Magnification only, 07:55 | 1,544 KiB | 260 KiB | 56 KiB | 3.84 ms |
| Magnification only, 20:00 | 1,548 KiB | 252 KiB | 56 KiB | 2.69 ms |
| Installed, daytime idle | 1,392 KiB | — | 92 KiB | — |

Each row represents one fresh launch. Each interaction run checked 120 steps across three bursts, including fractional input, settings and Sleep dismissal. Timing ends when the app finishes painting. The panel's physical response takes additional time. Separate hardware checks changed the built-in display from 72% to 77% and back. No external DDC/CI display was attached.

Total working set reached 6,132 KiB including shared pages and startup. The largest total working-set sample during interaction was 880 KiB. Driver versions, loaded modules, attached displays and usage can all change the results.

## Check your own build

Start one copy, enable Flux and run this in PowerShell. Take another sample after opening the menus, then wait 30 seconds and repeat. Restart the process before comparing a second build. The peak includes everything since launch.

```powershell
Get-CimInstance Win32_PerfRawData_PerfProc_Process -Filter "Name LIKE 'BrightWheel%'" |
    Select-Object IDProcess,
        @{n='PeakCommitKiB'; e={$_.PageFileBytesPeak / 1KB}},
        @{n='CurrentCommitKiB'; e={$_.PrivateBytes / 1KB}},
        @{n='PrivateResidentKiB'; e={$_.WorkingSetPrivate / 1KB}},
        @{n='TotalResidentKiB'; e={$_.WorkingSet / 1KB}}
```

This snapshot can miss short resident spikes. For a detailed trace, sample from a separate observer with `GetProcessMemoryInfo` and record the process ID, elapsed time, active display, tint, page faults and input latency. Compare a fresh launch, first hover, repeated use and return to idle. Keep the same clock phase, hardware and workload for both builds.
