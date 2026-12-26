// SPDX-License-Identifier: Apache-2.0
#pragma once

// Coalesce the built-in LCD only when it offers every percentage. A single
// window of 25 ms can end halfway through a fast gesture. Windows may then
// restore that intermediate level. During continuous input preview the number
// at 25 ms and allow a short tail, bounded from the first input.
struct PanelBatch {
    HANDLE wake;
    static constexpr LONGLONG quiet = 250000, limit = 480000; // 100 ns units
    int base, goal;
    bool pending;
    LONGLONG start, frequency, deadline;

    LONGLONG elapsed() const {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const LONGLONG ticks = now.QuadPart - start;
        return ticks >= frequency ? limit : ticks * 10000000 / frequency;
    }
    int preview() const { return pending ? goal : level; }

    bool initialize() {
        if (wake) return true;
        LARGE_INTEGER hz;
        if (!QueryPerformanceFrequency(&hz) || hz.QuadPart <= 0) return false;
        frequency = hz.QuadPart;
        constexpr DWORD highResolution = 2; // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
        wake = CreateWaitableTimerExW(nullptr, nullptr, highResolution, TIMER_MODIFY_STATE | SYNCHRONIZE);
        return wake != nullptr;
    }
    bool arm(LONGLONG delay) {
        LARGE_INTEGER due;
        due.QuadPart = -delay;
        return SetWaitableTimer(wake, &due, 0, nullptr, nullptr, FALSE) != FALSE;
    }
    void cancel() {
        if (pending) CancelWaitableTimer(wake);
        pending = false;
    }
    void close() {
        cancel();
        if (wake) CloseHandle(wake);
        wake = nullptr;
    }
    void flush() {
        if (!pending) return;
        const int from = base, to = goal;
        cancel();
        if (!usingInternalPanel() || level != from) return;
        PanelReading fresh;
        int result = -1;
        if (fresh.read()) {
            // A new hardware-key value wins. Do not replay a failed write.
            result = fresh.value != from || from == to ? fresh.value : fresh.write(to);
        }
        lastLabel = 0;
        update(result);
        if (result < 0) requestRecovery();
    }
    void tick() {
        if (!pending) return;
        const LONGLONG left = deadline - elapsed();
        if (left <= 0 || !arm(left))
            flush();
        else if (active)
            InvalidateRect(meter, nullptr, FALSE);
    }
    bool defer(int target, int observed) {
        // Endpoints must finish before the next gesture at zero. If a batch
        // exists, flush it through the same hardware-key check as a timer tick.
        const bool endpoint = target == 0 || target == 100;
        if (pending) {
            goal = target;
            const auto time = elapsed();
            deadline = time + quiet < limit ? time + quiet : limit;
            if (endpoint || time >= limit) flush();
            return true;
        }
        if (endpoint || (observed >= 0 && observed != level)) return false;
        if (!panelLevels.continuous() || !initialize()) return false;
        LARGE_INTEGER q;
        if (!QueryPerformanceCounter(&q) || !arm(quiet)) return false;
        start = q.QuadPart;
        deadline = quiet;
        base = level;
        goal = target;
        pending = true;
        // A synchronous wheel message can arrive while GetMessage is blocked.
        if (InSendMessage() && !PostMessageW(owner, WM_NULL, 0, 0)) {
            cancel();
            return false;
        }
        return true;
    }

    // The normal path blocks in GetMessage. Only a pending LCD write needs
    // to wait on the timer and the message queue at the same time.
    bool nextMessage(MSG& msg) {
        while (pending) {
            DWORD ready = MsgWaitForMultipleObjectsEx(1, &wake, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (ready == WAIT_OBJECT_0)
                tick();
            else if (ready != WAIT_OBJECT_0 + 1)
                flush();
            else if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                return msg.message != WM_QUIT;
        }
        return GetMessageW(&msg, nullptr, 0, 0) > 0;
    }
} panelBatch;
