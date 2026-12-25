// SPDX-License-Identifier: Apache-2.0
// Test backend handoff without touching the desktop or loading Magnification.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <magnification.h>
#include <cassert>
#include <cstdio>
#include <cstring>

static MAGCOLOREFFECT screen;
static int localReads, localWrites, standardReads, standardWrites, standardStarts, localStops;
static int badRead, failStandardWrites;
static bool reject, ignoreWrite, holdSession, blockStart, foreignOnClose;
static BOOL WINAPI readLocal(MAGCOLOREFFECT* out) {
    if (++localReads == badRead)
        return FALSE;
    *out = screen;
    return TRUE;
}
static BOOL WINAPI writeLocal(MAGCOLOREFFECT* in) {
    ++localWrites;
    if (reject)
        return FALSE;
    if (!ignoreWrite)
        screen = *in;
    return TRUE;
}
static BOOL WINAPI closeLocal() {
    ++localStops;
    if (foreignOnClose)
        screen.transform[0][0] = 0.3f;
    return !holdSession;
}
static BOOL WINAPI startStandard() {
    ++standardStarts;
    return !blockStart;
}
static BOOL WINAPI stopStandard() {
    return TRUE;
}
static BOOL WINAPI readStandard(MAGCOLOREFFECT* out) {
    ++standardReads;
    *out = screen;
    return TRUE;
}
static BOOL WINAPI writeStandard(MAGCOLOREFFECT* in) {
    ++standardWrites;
    if (standardWrites <= failStandardWrites)
        return FALSE;
    screen = *in;
    return TRUE;
}
static FARPROC testProc(HMODULE, const char* key) {
    if (!strcmp(key, "MagInitialize"))
        return reinterpret_cast<FARPROC>(startStandard);
    if (!strcmp(key, "MagUninitialize"))
        return reinterpret_cast<FARPROC>(stopStandard);
    if (!strcmp(key, "MagGetFullscreenColorEffect"))
        return reinterpret_cast<FARPROC>(readStandard);
    if (!strcmp(key, "MagSetFullscreenColorEffect"))
        return reinterpret_cast<FARPROC>(writeStandard);
    return nullptr;
}
#define GetProcAddress testProc
#define LoadLibraryExW(...) LoadLibraryW(L"kernel32.dll")
#include "../BrightWheel.cpp"
#undef LoadLibraryExW
#undef GetProcAddress

static void reset() {
    holdSession = false;
    assert(releaseColorApi());
    confirmedTint = pendingTint = 0;
    user32Disabled = reject = ignoreWrite = blockStart = foreignOnClose = false;
    badRead = localReads = localWrites = standardReads = standardWrites = standardStarts = localStops = 0;
    screen = neutral();
    colorApi = {nullptr, nullptr, closeLocal, readLocal, writeLocal};
    initialized = true;
}
int main() {
    reset();
    assert(setColor(450) && setColor(450));
    assert(localWrites == 1 && !standardStarts);
    screen = tint(-200);
    for (int i = 0; i < 100; ++i)
        assert(!setColor(-200));
    assert(!user32Disabled && !confirmedTint && !standardStarts && localWrites == 1);
    assert(applyScheduledColor(0) && equalColor(screen, tint(-200)));

    reset();
    assert(setColor(350));
    holdSession = true;
    assert(!applyScheduledColor(0) && closePending && user32Disabled && !confirmedTint);
    holdSession = false;
    assert(applyScheduledColor(0) && !closePending && !initialized && !standardStarts);
    assert(setColor(-350) && standardStarts == 1);

    reset();
    badRead = 1;
    assert(setColor(800) && confirmedTint == 800 && user32Disabled && standardWrites == 1);
    assert(applyScheduledColor(0) && equalColor(screen, neutral()));
    assert(setColor(-500) && standardStarts == 2 && localStops == 1 && localReads == 1);

    reset();
    badRead = 2; // Applied, but the first API cannot confirm it.
    assert(setColor(700) && confirmedTint == 700 && !pendingTint);
    assert(localStops == 1 && standardStarts == 1 && standardReads == 1 && !standardWrites);

    reset();
    assert(setColor(250));
    ignoreWrite = true; // Reported success, still showing the previous tint.
    assert(setColor(-900) && equalColor(screen, tint(-900)));
    assert(user32Disabled && standardWrites == 1);

    reset();
    assert(setColor(1000));
    reject = true;
    assert(applyScheduledColor(0) && equalColor(screen, neutral()));
    assert(user32Disabled && !confirmedTint && !initialized && standardWrites == 1);

    reset();
    assert(setColor(500));
    reject = holdSession = true;
    assert(!setColor(-90) && closePending && !standardStarts);
    assert(!setColor(-90) && !standardStarts && localWrites == 2);
    holdSession = false;
    assert(setColor(-90) && standardStarts == 1 && confirmedTint == -90);

    reset();
    badRead = 2;
    blockStart = true;
    assert(!setColor(480) && pendingTint && !confirmedTint && !initialized);
    blockStart = false;
    assert(applyScheduledColor(0) && equalColor(screen, neutral()) && standardWrites == 1);

    reset();
    badRead = 2;
    foreignOnClose = true;
    assert(!setColor(480) && !confirmedTint && !pendingTint && user32Disabled);
    endColor();
    assert(screen.transform[0][0] == 0.3f && !standardWrites);
    reset();
    assert(setColor(500));
    reject = true;
    failStandardWrites = 1;
    endColor();
    assert(standardWrites == 2 && !initialized && equalColor(screen, neutral()));

    puts("PASS: Flux handoff, stale and failed reads, rejected writes, cleanup retries and competing "
         "filters");
}
