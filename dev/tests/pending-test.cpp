// SPDX-License-Identifier: Apache-2.0
// Test the real wheel path with a simulated LCD. No system brightness changes.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <ntddvdeo.h>
#include <cassert>
#include <cstdio>

static int writes, value = 75;
static bool failed, failFirstQuery;
static int capabilityQueries;
static BOOL WINAPI mockIo(HANDLE, DWORD code, LPVOID in, DWORD, LPVOID out, DWORD size, DWORD* n,
                          LPOVERLAPPED) {
    switch (code) {
    case IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS: {
        auto b = static_cast<DISPLAY_BRIGHTNESS*>(out);
        b->ucDisplayPolicy = DISPLAYPOLICY_DC;
        b->ucACBrightness = 31;
        b->ucDCBrightness = BYTE(value);
        *n = sizeof(*b);
        return TRUE;
    }
    case IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS:
        ++capabilityQueries;
        if (failFirstQuery && capabilityQueries == 1) return FALSE;
        assert(size >= 101);
        for (unsigned i=0; i<=100; ++i) static_cast<BYTE*>(out)[i] = BYTE(i);
        *n = 101;
        return TRUE;
    case IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS: {
        auto b = static_cast<DISPLAY_BRIGHTNESS*>(in);
        assert(b->ucDisplayPolicy == DISPLAYPOLICY_DC && b->ucACBrightness == 31);
        ++writes;
        if (failed) return FALSE;
        value = b->ucDCBrightness;
        return TRUE;
    }
    default: return FALSE;
    }
}

#define CreateFileW(...) CreateEventW(nullptr, TRUE, FALSE, nullptr)
#define DeviceIoControl mockIo
#include "../BrightWheel.cpp"
#undef CreateFileW
#undef DeviceIoControl

static void reset(int n) {
    panelBatch.cancel();
    scroll = {};
    writes = 0;
    failed = false;
    active = true;
    value = n;
    update(n);
}
int main() {
    initializeDefaults();
    testing = internalAvailable = true;
    owner = CreateWindowW(L"STATIC", L"test", 0, 0,0,0,0, HWND_MESSAGE, nullptr,nullptr,nullptr);
    meter = pad = CreateWindowW(L"STATIC", L"pad", 0, 0,0,0,0, HWND_MESSAGE, nullptr,nullptr,nullptr);
    assert(owner && pad);
    step = 1;
    // A transient probe error must not spend both attempts on one tick.
    failFirstQuery = true;
    reset(75);
    scrollBrightness(-120);
    if (capabilityQueries != 1 || writes != 1 || value != 74) {
        printf("FAIL: first tick issued %d capability queries and %d writes\n", capabilityQueries, writes);
        return 5;
    }
    scrollBrightness(-120);
    panelBatch.flush();
    assert(capabilityQueries == 2 && value == 73 && writes == 2);
    failFirstQuery = false;

    // The first touchpad step may span several wheel messages, even on a
    // brand new panel. It should batch exactly like one full wheel tick.
    releaseLcd();
    capabilityQueries = 0;
    reset(75);
    for (int i = 0; i < 4; ++i) scrollBrightness(-30);
    if (!panelBatch.pending || writes || capabilityQueries != 1) {
        puts("FAIL: first fractional step bypassed the LCD queue");
        return 6;
    }
    panelBatch.flush();
    assert(value == 74 && writes == 1);
    puts("PASS: first fractional step uses one probe and one queued write");

    reset(75);
    scrollBrightness(-120);
    assert(panelBatch.pending && !writes);
    value = 60; // Simulate an intervening hardware key action.
    panelBatch.flush();
    if (value != 60 || writes || level != 60) {
        puts("FAIL: queued work overwrote a newer hardware adjustment");
        return 4;
    }
    reset(75);
    for (int i=0; i<12; ++i) scrollBrightness(-120);
    assert(panelBatch.pending && panelBatch.goal == 63 && writes == 0);
    leave();
    assert(!panelBatch.pending && value == 63 && writes == 1);
    reset(75);
    scrollBrightness(-120);
    scrollBrightness(120);
    panelBatch.flush();
    assert(value == 75 && writes == 0);
    // An endpoint reached by a queued swipe must respect a newer hardware key.
    for (int direction = -1; direction <= 1; direction += 2) {
        reset(direction < 0 ? 2 : 98);
        scrollBrightness(direction * 120);
        assert(panelBatch.pending);
        value = 50;
        scrollBrightness(direction * 120);
        if (value != 50 || writes || level != 50 || panelBatch.pending) {
            puts("FAIL: a queued endpoint overwrote a hardware key");
            return 7;
        }
        reset(direction < 0 ? 2 : 98);
        scrollBrightness(direction * 120);
        scrollBrightness(direction * 120);
        assert(value == (direction < 0 ? 0 : 100) && writes == 1 && !panelBatch.pending);
    }
    reset(1);
    scrollBrightness(-120);
    assert(value == 0 && !panelBatch.pending && writes == 1);
    reset(99);
    scrollBrightness(120);
    assert(value == 100 && !panelBatch.pending && writes == 1);
    reset(75);
    scrollBrightness(-120);
    proc(owner, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    panelBatch.flush();
    assert(!panelBatch.pending && !writes && value == 75);
    // A wheel delivered after suspend must not use the old input target.
    proc(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0);
    if (active || writes || panelBatch.pending || lcdCache) {
        puts("FAIL: suspended hover still accepts wheel input");
        return 8;
    }
    // A machine can resume after the menu missed suspend. The menu loop
    // must not replay a wheel event against the previous monitor layout.
    LitePopup view = {};
    liteActive = &view;
    session.wheel = 120;
    proc(owner, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    liteActive = nullptr;
    KillTimer(owner, topologyTimer);
    if (!view.done || session.wheel) {
        puts("FAIL: a resumed menu kept input for an obsolete monitor");
        return 9;
    }
    reset(75);
    scrollBrightness(-120);
    failed = true;
    panelBatch.flush();
    panelBatch.flush();
    assert(value == 75 && !panelBatch.pending && writes == 1);
    releaseLcd();
    panelBatch.close();
    panelBatch.close();
    assert(!panelBatch.wake && !panelBatch.pending);
    DestroyWindow(pad);
    DestroyWindow(owner);
    puts("PASS: one capability probe per tick, later retry, idempotent timer cleanup");
    puts("PASS: queued hardware keys, combined wheel steps, reversal, departure, endpoints, sleep and failed write");
}
