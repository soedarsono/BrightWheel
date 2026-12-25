// SPDX-License-Identifier: Apache-2.0
// Exercise the production event handler against an LCD with no hardware writes.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <ntddvdeo.h>
#include <cstdio>

static int opens = 0, writeCalls = 0, failRead = 0;
static bool failSet = false;
static BYTE physical = 40;
static BOOL WINAPI fakeLcd(HANDLE, DWORD request, LPVOID input, DWORD, LPVOID out, DWORD, DWORD* bytes,
                           LPOVERLAPPED) {
    if (request == IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS) {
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
    if (request == IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS) {
        ++writeCalls;
        if (failSet)
            return FALSE;
        physical = static_cast<DISPLAY_BRIGHTNESS*>(input)->ucACBrightness;
        return TRUE;
    }
    return FALSE;
}
#define DeviceIoControl fakeLcd
#define CreateFileW(...) (++opens, CreateEventW(nullptr, TRUE, FALSE, nullptr))
#include "../BrightWheel.cpp"
#undef CreateFileW
#undef DeviceIoControl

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
int main() {
    initializeDefaults();
    testing = true;
    internalAvailable = active = true;
    owner = CreateWindowW(L"STATIC", L"test", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    pad = CreateWindowW(L"STATIC", L"input", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner || !pad)
        return 1;
    meter = pad;
    update(40);
    auto wheel = []() { proc(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0); };
    auto key = [](BYTE value) {
        physical = value;
        POWERBROADCAST_SETTING note = {};
        note.PowerSetting = currentBrightness;
        note.DataLength = 1;
        note.Data[0] = value;
        proc(owner, WM_POWERBROADCAST, PBT_POWERSETTINGCHANGE, reinterpret_cast<LPARAM>(&note));
    };
    scroll.last = GetTickCount64();
    key(50);
    wheel();
    if (physical != 55 || level != 55 || panelDirty)
        return 2;
    key(65);
    proc(owner, WM_TIMER, 8, 0);
    if (level != 65 || panelDirty)
        return 3;
    // An old notification should not displace the actual level.
    scroll.last = GetTickCount64();
    key(30);
    physical = 65;
    wheel();
    if (level != 70 || physical != 70)
        return 4;
    // A new wheel burst should read the real level when an unannounced
    // hardware change happened during the previous hover.
    scroll = {};
    physical = 25;
    update(65);
    wheel();
    if (physical != 30 || level != 30 || panelDirty)
        return 45;
    // Do not rebase the next tick of a gesture on a lagging device read.
    physical = 25;
    wheel();
    if (physical != 35 || level != 35)
        return 46;
    active = false;
    scroll = {};
    physical = 70;
    proc(owner, WM_TIMER, 12, 0);
    if (level != 70)
        return 47;
    // Failure of a background check leaves the last good reading alone.
    physical = 30;
    failRead = 2;
    proc(owner, WM_TIMER, 12, 0);
    if (level != 70)
        return 48;
    proc(owner, WM_TIMER, 12, 0);
    if (level != 30)
        return 49;
    // An external display selection forbids an internal timer read.
    const auto oldOpens = opens;
    selectedExternal = 0;
    physical = 70;
    proc(owner, WM_TIMER, 12, 0);
    if (level != 30 || opens != oldOpens)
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
    int old = opens;
    topologyChanged();
    if (opens != old + 1 || !lcdCache)
        return 19;
    releaseDisplays();
    if (lcdCache)
        return 20;
    puts("PASS: shared LCD handle, stale queries, failed write, suspend, topology and release");
    DestroyWindow(pad);
    DestroyWindow(owner);
    std::puts(
        "PASS: hardware keys, delayed reconciliation, filter ownership, paused retries and restoration");
}
