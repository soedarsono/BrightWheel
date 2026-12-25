// SPDX-License-Identifier: Apache-2.0
// Standalone. Monitor callbacks are simulated and never touch actual displays.
#define _WIN32_WINNT 0x0a00
#define NOMINMAX
#include <windows.h>
#include <highlevelmonitorconfigurationapi.h>
#include <ntddvdeo.h>
#include <cstdio>
#include <cstdlib>
#include <cassert>
static unsigned allocs, reallocs, frees, nvents, failAt;
static int physicalCount, skip, closed[258];
static bool failEnumeration;
static void* alloc(HANDLE h, DWORD flags, SIZE_T size) {
    ++allocs;
    return ++nvents == failAt ? nullptr : HeapAlloc(h, flags, size);
}
static void* countedGrow(HANDLE h, DWORD flags, LPVOID p, SIZE_T size) {
    ++reallocs;
    return ++nvents == failAt ? nullptr : HeapReAlloc(h, flags, p, size);
}
static BOOL release(HANDLE h, DWORD flags, LPVOID p) {
    ++frees;
    return HeapFree(h, flags, p);
}
static BOOL fakeInfo(HMONITOR, MONITORINFOEXW* info) {
    lstrcpyW(info->szDevice, L"Panel");
    return TRUE;
}
static BOOL fakeId(const wchar_t*, DWORD, DISPLAY_DEVICEW*, DWORD) {
    return FALSE;
}
static BOOL WINAPI num(HMONITOR, LPDWORD count) {
    *count = physicalCount;
    return TRUE;
}
static BOOL WINAPI list(HMONITOR, DWORD count, LPPHYSICAL_MONITOR v) {
    if (failEnumeration)
        return FALSE;
    for (DWORD i = 0; i < count; i++) {
        v[i].hPhysicalMonitor = (HANDLE)UINT_PTR(i + 1);
        lstrcpyW(v[i].szPhysicalMonitorDescription, L"A&B");
    }
    return TRUE;
}
static BOOL WINAPI readUnit(HANDLE h, LPDWORD lo, LPDWORD val, LPDWORD hi) {
    *lo = 20;
    *val = 70;
    *hi = 120;
    return int(UINT_PTR(h)) != skip;
}
static BOOL WINAPI closeUnit(HANDLE h) {
    int i = int(UINT_PTR(h));
    assert(i >= 1 && i <= physicalCount);
    ++closed[i];
    return TRUE;
}
static BOOL fakeInfo(HMONITOR, MONITORINFO*) {
    return FALSE;
}
#undef NOMINMAX
#define GetMonitorInfoW fakeInfo
#define EnumDisplayDevicesW fakeId
#define HeapAlloc alloc
#define HeapReAlloc countedGrow
#define HeapFree release
#include "../BrightWheel.cpp"
#undef HeapAlloc
#undef HeapReAlloc
#undef HeapFree
#undef GetMonitorInfoW
#undef EnumDisplayDevicesW
static void check(int count, int exclude = 0, unsigned fail = 0, bool noEnum = false) {
    physicalCount = count;
    skip = exclude;
    failAt = fail;
    failEnumeration = noEnum;
    for (int& item : closed)
        item = 0;
    allocs = reallocs = frees = nvents = 0;
    scanning.api.count = num;
    scanning.api.enumerate = list;
    scanning.api.read = readUnit;
    scanning.api.close = closeUnit;
    collectDisplays(nullptr, nullptr, nullptr, 0);
    acceptScan();
    auto valid = externalCount;
    if (!fail)
        assert(valid == size_t(noEnum || count > 256 ? 0 : count - (exclude ? 1 : 0)));
    for (size_t i = 0; i < valid; i++) {
        const auto& e = externalDisplays[i];
        assert(e.minimum == 20 && e.maximum == 120 && e.lastValue == 70);
        assert(wcsncmp(e.label, L"A&&B (", 6) == 0);
        assert(!closed[UINT_PTR(e.handle)]);
        for (size_t k = 0; k < i; k++)
            assert(wcscmp(e.key, externalDisplays[k].key));
    }
    currentDisplays.clear();
    assert(!externalCount && !externalDisplays);
    bool enumerated = count <= 256 && !noEnum;
    if (count > 2 && fail == 1)
        enumerated = false;
    if (count == 4 && fail == 2)
        assert(valid == 3);
    assert(!displayArena.used && !scanScratch.used);
    if (count <= 2 && !fail)
        assert(allocs == 0 && reallocs == 0 && frees == 0);
    if (count == 2 && fail == 1)
        assert(valid == 2);
    if (enumerated)
        for (int i = 1; i <= count; i++)
            assert(closed[i] == 1);
    if (!fail && !exclude && !noEnum)
        printf("%d,%zu,%u,%u,%u\n", count, valid, allocs, reallocs, frees);
}
int main() {
    initializeDefaults();
    testing = true;
    puts("Devices,Accepted,Alloc,Realloc,Free");
    int counts[] = {0, 1, 2, 3, 4, 8, 17, 256, 257, 1};
    for (int n : counts)
        check(n);
    check(4, 2);
    check(1, 1);
    check(3, 0, 0, true);
    check(2, 0, 1);
    check(4, 0, 1);
    check(4, 0, 2);
    check(4, 0, 3);
    check(1);
    Arena<unsigned, 2> a = {};
    assert(a.take(2) && !a.take() && !a.take(SIZE_MAX));
    a.reset();
    assert(a.take());
    for (int i = 0; i < 1000; i++) {
        assert(prepareChoices() && rowArena.used == 12);
        assert(rowArena.slots[0].id == 22 && rowArena.slots[2].id == MenuId::displayPicker);
        assert(rowArena.slots[7].id == 5 && (rowArena.slots[7].state & MF_CHECKED));
        assert(rowArena.slots[11].id == 23);
        rowArena.reset();
    }
    return 0;
}
