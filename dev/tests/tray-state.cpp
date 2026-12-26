// SPDX-License-Identifier: Apache-2.0
// Exercise the production event handler against an LCD with no hardware writes.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <ntddvdeo.h>
#include <shellapi.h>
#include <cstdio>

static int opens = 0, reads = 0, writeCalls = 0, failRead = 0;
static bool failSet = false;
static BYTE physical = 40;
static int capabilityQueries, capabilityFailures, iconUpdates;
static BOOL WINAPI fakeIcon(DWORD command, NOTIFYICONDATAW*) {
    return command == NIM_MODIFY && ++iconUpdates > 1;
}
static RECT explorerRect;
static HRESULT WINAPI fakeRect(const NOTIFYICONIDENTIFIER*, RECT* out) {
    *out = explorerRect;
    return S_OK;
}
static FARPROC WINAPI fakeProc(HMODULE module, LPCSTR name) {
    if (!lstrcmpA(name, "Shell_NotifyIconGetRect"))
        return reinterpret_cast<FARPROC>(fakeRect);
    if (!lstrcmpA(name, "Shell_NotifyIconW"))
        return reinterpret_cast<FARPROC>(fakeIcon);
    return GetProcAddress(module, name);
}
static BOOL WINAPI fakeLcd(HANDLE, DWORD request, LPVOID input, DWORD, LPVOID out, DWORD, DWORD* bytes,
                           LPOVERLAPPED) {
    if (request == IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS) {
        ++reads;
        if (failRead) {
            --failRead;
            return FALSE;
        }
        auto& value = *static_cast<DISPLAY_BRIGHTNESS*>(out);
        value.ucDisplayPolicy = DISPLAYPOLICY_AC;
        value.ucACBrightness = physical;
        *bytes = sizeof(value);
        return TRUE;
    }
    if (request == IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS) {
        if (++capabilityQueries <= capabilityFailures)
            return FALSE;
        auto levels = static_cast<BYTE*>(out);
        levels[0] = 40;
        levels[1] = 60;
        *bytes = 2;
        return TRUE;
    }
    if (request == IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS) {
        ++writeCalls;
        if (failSet)
            return FALSE;
        physical = static_cast<DISPLAY_BRIGHTNESS*>(input)->ucACBrightness;
        return TRUE;
    }
    return FALSE;
}
#define GetProcAddress fakeProc
#define DeviceIoControl fakeLcd
#define CreateFileW(...) (++opens, CreateEventW(nullptr, TRUE, FALSE, nullptr))
static BOOL WINAPI testCursor(POINT* p) {
    *p = {20, 20};
    return TRUE;
}
#define GetCursorPos testCursor
#include "../BrightWheel.cpp"
#undef GetCursorPos
#undef CreateFileW
#undef DeviceIoControl
#undef GetProcAddress

static MAGCOLOREFFECT screen;
static bool rejectWrite = false;
static int writes = 0, startsCount = 0, stopsCount = 0;
static BOOL WINAPI start() {
    ++startsCount;
    return TRUE;
}
static BOOL WINAPI stop() {
    ++stopsCount;
    return TRUE;
}
static BOOL WINAPI readFilter(MAGCOLOREFFECT* out) {
    *out = screen;
    return TRUE;
}
static BOOL WINAPI writeFilter(MAGCOLOREFFECT* in) {
    ++writes;
    if (rejectWrite)
        return FALSE;
    screen = *in;
    return TRUE;
}
static bool checkBoundaries() {
    Scroll s;
    bool ok = s.apply(-120, 100, 5) == 0;
    ok &= s.apply(-120, 200, 0) == 0 && s.apply(-120, 500, 0) == 0;
    ok &= s.apply(-120, 699, 0) == 0 && s.apply(-120, 700, 0) == showPower;
    ok &= s.apply(-45, 900, 0) == 0 && s.apply(-45, 1150, 0) == showPower;
    ok &= s.apply(-120, 2400, 0) == 0 && s.apply(-120, 3600, 0) == 0;
    ok &= tier(0) == 0 && tier(1) == 1 && tier(33) == 1 && tier(34) == 2 && tier(66) == 2 &&
          tier(67) == 3 && tier(100) == 3;
    ok &= brightnessPercent(20, 70, 120) == 50 && brightnessUnits(20, 120, 50) == 70;
    ok &= brightnessPercent(0, 0, 0) == -1 && brightnessPercent(10, 9, 20) == -1;
    ok &= brightnessPercent(1, 0xffffffff, 0xffffffff) == 100;
    ok &= brightnessUnits(1, 0xffffffff, 100) == 0xffffffff;
    ok &= brightnessUnits(5, 25, 0) == 5 && brightnessUnits(5, 25, 100) == 25;
    ok &= strength(269) == 1000 && strength(270) == 1000 && strength(330) == 500 &&
          strength(360) == 250 && strength(389) == 8 && strength(390) == 0 &&
          strength(420) == -1000 && strength(540) == 0 && strength(1050) == 0 &&
          strength(1095) == 500 && strength(1140) == 1000;
    for (int i = 0; i < 1440; i++)
        ok &= (strength(i) - strength((i + 1) % 1440) >= -34 &&
               strength(i) - strength((i + 1) % 1440) <= 34);
    return ok;
}
int main() {
    initializeDefaults();
    if (!checkBoundaries()) return 61;
    PanelLevels levels = {};
    capabilityFailures = 1;
    levels.query(nullptr);
    levels.query(nullptr);
    levels.query(nullptr);
    if (capabilityQueries != 2 || levels.target(40, 45) != 60)
        return 51;
    levels = {};
    capabilityQueries = 0;
    capabilityFailures = 100;
    for (int i = 0; i < 10; ++i)
        levels.query(nullptr);
    if (capabilityQueries != 2 || levels.target(40, 45) != 45)
        return 52;
    capabilityFailures = 10000; // The remaining tests use a continuously adjustable LCD.
    testing = true;
    internalAvailable = active = true;
    owner = CreateWindowW(L"STATIC", L"test", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    pad = CreateWindowW(L"STATIC", L"input", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner || !pad)
        return 1;
    meter = pad;
    // A new value during a burst should be painted on the existing deadline.
    // Leaving the icon must cancel it, including a queued stale WM_TIMER.
    lastLabel = 100;
    redrawLabel(false, 105);
    if (!meterPending)
        return 59;
    handleTimer(meterTimer);
    if (meterPending)
        return 60;
    lastLabel = 100;
    redrawLabel(false, 105);
    leave();
    handleTimer(meterTimer);
    if (meterPending || active || lastLabel)
        return 61;
    active = true;
    update(40);
    auto wheel = []() { proc(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0); };
    // The visible hover already owns a faster check. An idle tick must
    // neither query the panel again nor disturb a gesture.
    physical = 50;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (reads || level != 40)
        return 2;
    checkLcd();
    if (reads != 1 || level != 50)
        return 3;
    // Menu pages do not own the panel either.
    active = false;
    menuUp = true;
    physical = 60;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (reads != 1 || level != 50)
        return 4;
    menuUp = false;
    // A menu may have opened at zero before a hardware key changed the
    // panel. Check that the menu handoff samples it before suppressing a swipe.
    RECT areaAtCursor = {10, 10, 30, 30};
    update(0);
    hover(&areaAtCursor);
    if (!active || level != 60) return 64;
    leave();
    active = true;
    // A new wheel burst should read the real level when an unannounced
    // hardware change happened during the previous hover.
    scroll = {};
    physical = 25;
    update(65);
    const int beforeBurst = reads;
    wheel();
    if (reads != beforeBurst + 1 || physical != 30 || level != 30)
        return 45;
    // Do not rebase the next tick of a gesture on a lagging device read.
    physical = 25;
    wheel();
    if (physical != 35 || level != 35)
        return 46;
    active = false;
    scroll = {};
    physical = 70;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (level != 70)
        return 47;
    // Failure of a background check leaves the last good reading alone.
    physical = 30;
    failRead = 2;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (level != 70)
        return 48;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (level != 30)
        return 49;
    int previousReads = reads;
    initializeBrightness();
    if (!usingInternalPanel() || level != physical || reads != previousReads + 1)
        return 57;
    // Explorer rejects the first icon change. Retry on the next normal LCD tick.
    added = true;
    lastTier = tier(physical);
    physical = 80;
    checkLcd();
    if (iconUpdates != 1 || lastTier == tier(80) || level != 80)
        return 53;
    checkLcd();
    checkLcd();
    if (iconUpdates != 2 || lastTier != tier(80))
        return 54;
    added = false;
    RECT anchor = {10, 10, 30, 30};
    POINT cursor = {20, 20};
    explorerRect = anchor;
    session.nextAnchorCheck = 1000;
    if (menuExpired(cursor, anchor, false, 1000))
        return 55;
    OffsetRect(&explorerRect, 30, 0);
    if (menuExpired(cursor, anchor, false, 1999) || !menuExpired(cursor, anchor, false, 2000))
        return 56;
    session.nextAnchorCheck = 0;
    // Explorer restarts during a menu. Its old icon rectangle and scroll are invalid.
    LitePopup view = {};
    liteActive = &view;
    taskbar = WM_APP + 70;
    session.wheel = 120;
    proc(owner, taskbar, 0, 0);
    liteActive = nullptr;
    KillTimer(owner, trayRetryTimer);
    if (!view.done || session.wheel || active) return 62;
    physical = 30;
    update(30);
    // Timer setup can fail transiently. The next ordinary LCD tick must retry.
    flux = false;
    fluxTimerFailed = true;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (fluxTimerFailed)
        return 58;
    // An external display selection forbids an internal timer read.
    const auto oldReads = reads;
    selectedExternal = 0;
    physical = 70;
    proc(owner, WM_TIMER, lcdSyncTimer, 0);
    if (level != 30 || reads != oldReads)
        return 50;
    selectedExternal = -1;
    physical = 70;
    update(70);
    opens = lcdCache ? 1 : 0; // Restart counts before the LCD lifecycle checks.
    puts("PASS: unannounced key, burst stability, periodic sync, transient failure and external "
         "isolation");
    // Hold a real, balanced module reference with fake color functions.
    colorApi = {LoadLibraryW(L"kernel32.dll"), start, stop, readFilter, writeFilter};
    if (!colorApi.module)
        return 5;
    screen = tint(500);
    for (int i = 0; i < 100; ++i) {
        if (applyScheduledColor(1000) || writes || confirmedTint)
            return 6;
        if (!colorApi.module || !initialized)
            return 7;
    }
    if (startsCount != 1 || stopsCount != 0)
        return 8;
    screen = neutral();
    if (!setColor(1000) || !confirmedTint || writes != 1)
        return 9;
    rejectWrite = true;
    flux = false;
    schedule();
    if (!initialized || !confirmedTint || !equalColor(screen, tint(1000)))
        return 10;
    rejectWrite = false;
    schedule();
    if (initialized || confirmedTint || colorApi.module || !equalColor(screen, neutral()) ||
        stopsCount != 1)
        return 11;
    // At dawn, go neutral for a minute without a redundant API restart.
    // Both sides of that minute must still respect another app's filter.
    colorApi = {LoadLibraryW(L"kernel32.dll"), start, stop, readFilter, writeFilter};
    if (!colorApi.module || !applyScheduledColor(strength(389)))
        return 21;
    if (!applyScheduledColor(0, keepSession(true, 390)) || !equalColor(screen, neutral()) ||
        confirmedTint)
        return 22;
    if (!initialized || !colorApi.module || startsCount != 2 || stopsCount != 1)
        return 23;
    if (!applyScheduledColor(strength(391)) || !confirmedTint || !equalColor(screen, tint(-33)) ||
        startsCount != 2)
        return 24;
    if (!applyScheduledColor(0, keepSession(true, 540)) || initialized || colorApi.module ||
        stopsCount != 2)
        return 25;
    if (!applyScheduledColor(0, keepSession(true, 390)) || initialized || colorApi.module ||
        startsCount != 2)
        return 26;
    if (keepSession(false, 390))
        return 27;
    for (int m = 0; m < 1440; m++) {
        SYSTEMTIME at = {};
        at.wHour = WORD(m / 60);
        at.wMinute = WORD(m % 60);
        at.wSecond = 59;
        at.wMilliseconds = 999;
        if (minuteOfDay(at) != m)
            return 33;
        if (keepSession(true, m) != (m == 390))
            return 28;
        int k = strength(m);
        if (k < -1000 || k > 1000 || (k == 0) != (m == 390 || (m >= 540 && m <= 1050)))
            return 29;
    }
    colorApi = {LoadLibraryW(L"kernel32.dll"), start, stop, readFilter, writeFilter};
    if (!colorApi.module || !applyScheduledColor(8) || !applyScheduledColor(0, true))
        return 30;
    screen = tint(650);
    auto count = writes;
    if (applyScheduledColor(-33) || writes != count || confirmedTint)
        return 31;
    if (!applyScheduledColor(0, false) || initialized || colorApi.module || writes != count)
        return 32;
    puts("PASS: 1,440 schedule minutes, short neutral session reuse, release, paused filter and cold "
         "start");
    if (!lcdCache || opens != 1)
        return 12;
    failRead = 1;
    if (panel() != 70 || opens != 2)
        return 13;
    failRead = 2;
    if (panel() != -1 || lcdCache || opens != 3)
        return 14;
    int before = writeCalls;
    failSet = true;
    if (panel(80) != -1 || writeCalls != before + 1 || lcdCache || physical != 70)
        return 15;
    failSet = false;
    if (panel() != 70 || !lcdCache)
        return 16;
    proc(owner, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    if (lcdCache)
        return 17;
    if (panel() != 70 || !lcdCache)
        return 18;
    // Resume can race a previous recovery timer. One good LCD read must
    // refresh the displayed value and cancel the obsolete scan.
    const int old = opens, priorReads = reads;
    retryScheduled = true;
    physical = 65;
    handleTimer(topologyTimer);
    if (opens != old + 1 || !lcdCache || level != 65)
        return 19;
    if (reads != priorReads + 1 || retryScheduled) {
        printf("FAIL: topology took %d reads, recovery pending %d\n", reads - priorReads, retryScheduled);
        return 65;
    }
    releaseDisplays();
    if (lcdCache)
        return 20;
    puts("PASS: shared LCD handle, stale queries, failed write, suspend, topology and release");
    DestroyWindow(pad);
    DestroyWindow(owner);
    std::puts(
        "PASS: hardware keys, filter ownership, paused retries and restoration");
}
