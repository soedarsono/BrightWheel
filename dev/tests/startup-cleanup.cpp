// SPDX-License-Identifier: Apache-2.0
// Exercise the actual cleanup state machine without trimming the test process.
#define _WIN32_WINNT 0x0a00
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <cassert>
#include <cstdio>
#include <initializer_list>

static ULONGLONG now;
static SIZE_T commit, resident;
static unsigned reads, trims;
static bool fail;
static ULONGLONG WINAPI testClock() { return now; }
static BOOL WINAPI testSample(HANDLE, PROCESS_MEMORY_COUNTERS* value, DWORD size) {
    ++reads;
    assert(size == sizeof(PROCESS_MEMORY_COUNTERS_EX));
    if (fail) return FALSE;
    auto m = reinterpret_cast<PROCESS_MEMORY_COUNTERS_EX*>(value);
    m->PrivateUsage = commit;
    m->WorkingSetSize = resident;
    return TRUE;
}
static BOOL WINAPI testTrim(HANDLE) { ++trims; return TRUE; }
#define GetTickCount64 testClock
#define K32GetProcessMemoryInfo testSample
#define K32EmptyWorkingSet testTrim
#include "../BrightWheel.cpp"
#undef GetTickCount64
#undef K32GetProcessMemoryInfo
#undef K32EmptyWorkingSet

static StartupCleanup fresh(bool error = false) {
    now = 1000;
    commit = 1024 * 1024;
    resident = 256 * 1024;
    trims = reads = 0;
    fail = error;
    active = menuUp = false;
    settled = true;
    StartupCleanup startup;
    startup.begin();
    return startup;
}
int main() {
    for (int delay : {27000, 45000}) {
        auto s = fresh();
        commit -= 12 * 1024;
        for (int t = 3000; t < delay; t += 3000) {
            now += 3000;
            s.check();
        }
        assert(!trims);
        if (delay == 27000) assert(reads == 1);
        commit -= 4 * 1024;
        now += 3000;
        s.check();
        assert(trims == 1);
        const auto sampled = reads;
        s.check();
        assert(trims == 1 && reads == sampled);
    }
    auto s = fresh();
    now += 27000;
    commit -= 64 * 1024;
    for (bool* busy : {&active, &menuUp}) {
        *busy = true;
        s.check();
        *busy = false;
    }
    settled = false;
    s.check();
    assert(!trims && reads == 1);
    settled = true;
    s.check();
    assert(trims == 1);

    s = fresh();
    now += 27000;
    commit -= 64 * 1024;
    resident = 160 * 1024;
    s.check();
    resident *= 2;
    s.check();
    assert(!trims && reads == 2);

    s = fresh();
    now += 60000;
    commit -= 64 * 1024;
    s.check();
    assert(!trims && reads == 1);

    s = fresh(true);
    fail = false;
    s.check();
    assert(!trims && reads == 1);
    s = fresh();
    now += 27000;
    fail = true;
    s.check();
    fail = false;
    commit /= 2;
    s.check();
    assert(!trims && reads == 2);
    puts("PASS: early/late release, busy deferral, low residency, expiry, failures and single trim");
}
