// SPDX-License-Identifier: Apache-2.0
// Exercise the release display code using deterministic fake DDC/CI handles.
// The native enumerator is replaced, so no monitor receives a command.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <ntddvdeo.h>
#include <highlevelmonitorconfigurationapi.h>
#include <cstdio>
#include <cstdlib>
#include "../text.h"

HWND owner;
bool testing = false;
int level = -1, powerMenus = 0, scans = 0;
void update(int next) {
    level = next;
}
void verifiedPowerMenu() {
    ++powerMenus;
}
void displayListChanged() {
    ++scans;
}
static BOOL WINAPI fakeEnumerate(HDC, LPCRECT, MONITORENUMPROC, LPARAM);
#define EnumDisplayMonitors fakeEnumerate
template <class Function> Function systemProc(HMODULE module, const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}
#define CreateFileW(...) INVALID_HANDLE_VALUE
#include "../displays.h"
#undef CreateFileW
#undef EnumDisplayMonitors

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}
struct FakeDisplay {
    HANDLE entered = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE resume = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    DWORD raw = 30, maximum = 100, failing = 999;
    bool closed = false, readable = true;
    unsigned calls = 0;
    void block() {
        ResetEvent(entered);
        ResetEvent(resume);
    }
    void waitUntilStarted() {
        check(WaitForSingleObject(entered, 1000) == WAIT_OBJECT_0, "worker started");
    }
    void unblock() { SetEvent(resume); }
    void delay() {
        SetEvent(entered);
        check(WaitForSingleObject(resume, 2000) == WAIT_OBJECT_0, "UI blocked on running driver call");
        Sleep(50);
        check(!closed, "physical handle closed during driver call");
    }
    ~FakeDisplay() {
        CloseHandle(entered);
        CloseHandle(resume);
    }
};
static BOOL WINAPI fakeRead(HANDLE monitor, DWORD* low, DWORD* raw, DWORD* high) {
    auto& f = *static_cast<FakeDisplay*>(monitor);
    f.delay();
    *low = 0;
    *raw = f.raw;
    *high = f.maximum;
    return f.readable;
}
static BOOL WINAPI fakeWrite(HANDLE monitor, DWORD raw) {
    auto& f = *static_cast<FakeDisplay*>(monitor);
    ++f.calls;
    f.delay();
    if (raw == f.failing)
        return FALSE;
    f.raw = raw;
    return TRUE;
}
static BOOL WINAPI fakeClose(HANDLE monitor) {
    static_cast<FakeDisplay*>(monitor)->closed = true;
    return TRUE;
}
static void attach(DisplayList& list, FakeDisplay& f) {
    list.count = 1;
    list.entries = static_cast<ExternalDisplay*>(
        HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(ExternalDisplay)));
    Text(list.entries->key).append(L"mock-display");
    list.entries->handle = &f;
    list.entries->maximum = f.maximum;
    list.entries->lastValue = f.raw;
    list.api.read = fakeRead;
    list.api.write = fakeWrite;
    list.api.close = fakeClose;
}
static FakeDisplay* replacement;
static BOOL WINAPI fakeEnumerate(HDC, LPCRECT, MONITORENUMPROC, LPARAM) {
    replacement->delay();
    attach(scanning, *replacement);
    return TRUE;
}
static void submit(int percent) {
    int optimistic = writePanelValue(percent);
    check(optimistic == percent, "optimistic level");
    update(optimistic);
}
static void done() {
    DWORD start = GetTickCount();
    while ((displayWritePending || displayReadPending || discoveryPending || monitorWorker.busy()) &&
           GetTickCount() - start < 3000) {
        finishDisplayWrite();
        Sleep(1);
    }
    check(!displayWritePending && !displayReadPending && !discoveryPending && !monitorWorker.busy(),
          "completion arrived");
}
int main() {
    owner = CreateWindowExW(0, L"STATIC", L"Worker test", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    check(owner != nullptr, "message-only test window");
    static_assert(sizeof(PanelLevels) <= 20, "Use one bit per supported level.");
    for (int n = 0; n <= 100; ++n) {
        PanelLevels only = {};
        only.include(n);
        only.include(n);
        for (int i = 0; i <= 100; ++i)
            check(only.supports(i) == (i == n), "independent brightness bits");
    }
    panelLevels.include(101);
    panelLevels.include(255);
    check(panelLevels.target(25, 27) == 27, "empty or invalid capability set");
    panelLevels.include(0);
    panelLevels.include(40);
    panelLevels.include(50);
    panelLevels.include(100);
    for (int origin = 0; origin <= 100; ++origin)
        for (int requested = 0; requested <= 100; ++requested) {
            int expected = origin;
            int gap = 101;
            int direction = requested > origin ? 1 : -1;
            for (int n = origin + direction; n >= 0 && n <= 100; n += direction) {
                if (n != 0 && n != 40 && n != 50 && n != 100)
                    continue;
                int distance = n > requested ? n - requested : requested - n;
                if (distance <= gap) {
                    gap = distance;
                    expected = n;
                }
            }
            if (origin == requested || requested == 0 || requested == 40 || requested == 50 ||
                requested == 100)
                expected = requested;
            check(panelLevels.target(origin, requested) == expected, "all brightness direction pairs");
        }
    puts(
        "PASS: bit boundaries, invalid levels and all 10,201 pairs of original and requested brightness");
    check(panelLevels.target(40, 45) == 50 && panelLevels.target(50, 48) == 40, "supported laptop steps");
    check(panelLevels.target(40, 75) == 100 && panelLevels.target(100, 75) == 50,
          "supported-level tie breaks");
    // Compare the compact gesture state with replaying every step, even
    // after full sweeps that saturate both ends of the range.
    for (int start = 0; start <= 100; ++start) {
        PendingSteps gesture;
        int expected = start;
        for (int change : {5, -10, 7, 120, -20, 5, -130, 30, -15, 100, -1}) {
            gesture.add(change);
            expected = clamp(expected + change, 0, 100);
            check(gesture.apply(start) == expected, "clamped gesture replay");
        }
    }
    FakeDisplay first;
    attach(currentDisplays, first);
    selectedExternal = 0;
    update(cachedLevel());
    first.block();
    submit(35);
    first.waitUntilStarted();
    submit(45);
    submit(65);
    check(readPanel() == 65, "read during work preserves optimistic target");
    first.unblock();
    done();
    check(first.calls == 2 && first.raw == 65 && level == 65, "coalesced success");
    first.failing = 0;
    submit(0);
    check(!powerMenuReady(), "pending zero is ineligible for power menu");
    done();
    check(level == 65 && first.raw == 65 && !powerMenuReady(), "failed write restored confirmed level");
    first.failing = 999;
    submit(0);
    done();
    check(!powerMenuReady() && displayReadPending, "zero requests confirmation asynchronously");
    done();
    check(powerMenus == 1, "power gesture waits for actual minimum");
    check(!powerMenuReady(), "start next confirmation");
    cancelPowerCheck();
    done();
    check(powerMenus == 1, "pointer left before read finished");
    first.raw = 1;
    first.maximum = 1000;
    first.block();
    check(readPanel() == 0, "return cached value while reading");
    first.waitUntilStarted();
    first.unblock();
    done();
    check(level == 0 && needsLastStep() && !powerMenuReady(), "rounded zero is not the actual minimum");
    testing = true;
    check(representableTarget(5, 0) == 5, "diagnostic target");
    submit(5);
    check(restoreDiagnosticLevel(1, 0) && first.raw == 1, "restore exact raw level");
    testing = false;
    submit(0);
    done();
    check(!needsLastStep() && first.raw == 0, "final raw step");
    // The physical value can change while the cached one is still on screen.
    auto reverseAtLimit = [&](int cached, int actual, int firstStep, int preview, int expected) {
        update(cached);
        first.raw = DWORD(actual * 10);
        first.block();
        readPanel();
        first.waitUntilStarted();
        deferDisplayStep(firstStep, GetTickCount64());
        deferDisplayStep(-firstStep, GetTickCount64());
        check(level == preview, "reversal preview");
        first.unblock();
        done();
        check(level == expected && first.raw == DWORD(expected * 10), "rebased reversal at a limit");
    };
    reverseAtLimit(100, 100, 5, 95, 95);
    reverseAtLimit(0, 0, -5, 5, 5);
    reverseAtLimit(100, 60, 5, 95, 60);
    reverseAtLimit(40, 0, -5, 40, 5);
    first.raw = 400;
    readPanel();
    done();
    check(level == 40, "cached external brightness");
    first.raw = 500;
    first.block();
    readPanel();
    first.waitUntilStarted();
    deferDisplayStep(5, GetTickCount64());
    check(level == 45, "optimistic preview during read");
    first.unblock();
    done();
    check(level == 55 && first.raw == 550, "rebase partial wheel steps onto actual brightness");
    first.block();
    readPanel();
    first.waitUntilStarted();
    deferDisplayStep(5, GetTickCount64());
    cancelDisplaySteps();
    first.unblock();
    done();
    check(first.raw == 550 && level == 55, "cancel on leave");
    first.block();
    readPanel();
    first.waitUntilStarted();
    deferDisplayStep(5, GetTickCount64());
    pendingSteps.last -= 1600;
    first.unblock();
    done();
    check(first.raw == 550 && level == 55, "expired wheel is discarded");
    first.readable = false;
    readPanel();
    done();
    check(level == -1 && retryScheduled && retries == 1, "failed read schedules one recovery");
    check(readPanel() == -1 && retries == 1, "coalesce retries");
    first.readable = true;
    FakeDisplay next;
    next.raw = 80;
    replacement = &next;
    first.block();
    submit(10);
    first.waitUntilStarted();
    submit(20);
    next.block();
    retryDisplays();
    first.unblock();
    next.waitUntilStarted();
    check(discoveryPending && first.closed && first.raw == 100, "rescan retires only after active write");
    next.unblock();
    done();
    check(externalCount == 1 && scans == 1, "asynchronous discovery published one inventory");
    selectDisplay(0);
    update(cachedLevel());
    MSG msg = {};
    unsigned stale = 0;
    while (PeekMessageW(&msg, owner, MonitorWorker::completion, MonitorWorker::completion, PM_REMOVE)) {
        finishDisplayWrite();
        ++stale;
    }
    check(stale && level == 80 && next.calls == 0, "late notifications cannot change new monitor");
    // A missing selected device cannot redirect a scroll to another screen.
    Text(previousKey).append(L"offline");
    selectedExternal = -1;
    internalAvailable = true;
    check(!usingInternalPanel() && writePanelValue(60) < 0 && readPanel() < 0,
          "no silent fallback to laptop");
    selectDisplay(-1);
    check(usingInternalPanel() && !retryScheduled, "explicit selection cancels recovery");
    selectDisplay(0);
    next.block();
    submit(85);
    next.waitUntilStarted();
    selectDisplay(-1);
    update(30);
    next.unblock();
    done();
    check(!displayWritePending && level == 30 && next.raw == 85,
          "switch while busy does not wait or close a live handle");
    selectDisplay(0);
    next.block();
    submit(90);
    next.waitUntilStarted();
    releaseDisplays();
    next.unblock();
    for (unsigned i = 0; i < 3000 && monitorWorker.busy(); ++i)
        Sleep(1);
    check(!monitorWorker.busy() && next.closed && next.raw == 90, "worker completed shutdown");
    DestroyWindow(owner);
    std::puts("PASS: panel steps, coalescing, rebased reads, exact zero, raw restoration, recovery, "
              "switching, shutdown");
}
