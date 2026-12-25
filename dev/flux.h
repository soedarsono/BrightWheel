// SPDX-License-Identifier: Apache-2.0
#pragma once
// Color session, ownership, local-time transitions and saved preference.
bool flux = false, paused = false, initialized = false, closePending = false;
// Nonzero strengths identify our last verified tint and any successful write
// still awaiting readback. Reconstruct the exact matrix with tint() on demand.
int confirmedTint = 0, pendingTint = 0;
MAGCOLOREFFECT neutral() {
    MAGCOLOREFFECT a = {};
    for (int i = 0; i < 5; i++)
        a.transform[i][i] = 1;
    return a;
}
bool equalColor(const MAGCOLOREFFECT& a, const MAGCOLOREFFECT& b) {
    for (unsigned row = 0; row < 5; ++row)
        for (unsigned col = 0; col < 5; ++col)
            if (a.transform[row][col] != b.transform[row][col])
                return false;
    return true;
}
// 0 is neutral. Positive values warm the evening, negative values cool the morning.
int strength(int m) {
    if (m < 270)
        return 1000;
    if (m < 390)
        return (390 - m) * 1000 / 120;
    if (m < 420)
        return -(m - 390) * 1000 / 30;
    if (m < 480)
        return -1000;
    if (m < 540)
        return -(540 - m) * 1000 / 60;
    if (m < 1050)
        return 0;
    if (m < 1140)
        return (m - 1050) * 1000 / 90;
    return 1000;
}
MAGCOLOREFFECT tint(int k) {
    auto a = neutral();
    if (k > 0) {
        a.transform[1][1] -= .17f * k / 1000;
        a.transform[2][2] -= .42f * k / 1000;
    } else {
        a.transform[0][0] += .055f * k / 1000;
        a.transform[1][1] += .025f * k / 1000;
    }
    return a;
}
struct ColorApi {
    HMODULE module; // Owned Magnification.dll reference, null for borrowed User32.
    decltype(&MagInitialize) start;
    decltype(&MagUninitialize) stop;
    decltype(&MagGetFullscreenColorEffect) read;
    decltype(&MagSetFullscreenColorEffect) write;
};
ColorApi colorApi = {};
#ifndef BW_STANDARD_COLOR
#include "desktop-color.h"
bool user32Disabled = false;
#endif

// Session lifetime and tint ownership are independent. Never open a second
// backend while the previous one still has unfinished cleanup.
bool releaseColorApi() {
    if (initialized && !colorApi.stop()) {
#ifndef BW_STANDARD_COLOR
        if (!colorApi.module)
            user32Disabled = true;
#endif
        closePending = true;
        return false;
    }
    initialized = closePending = false;
    if (colorApi.module)
        FreeLibrary(colorApi.module);
    colorApi = {};
    return true;
}
bool startColor() {
    if (initialized)
        return true;
    if (colorApi.module) {
        initialized = colorApi.start() != FALSE;
        return initialized;
    }
#ifndef BW_STANDARD_COLOR
    if (!user32Disabled) {
        auto state = User32Color::open(colorApi);
        initialized = state != User32Color::Open::Unavailable;
        if (state == User32Color::Open::Ready)
            return true;
        user32Disabled = true;
        if (initialized && !releaseColorApi())
            return false;
    }
#endif
    ColorApi api = {};
    api.module = LoadLibraryExW(L"Magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!api.module)
        return false;
    api.start = systemProc<decltype(api.start)>(api.module, "MagInitialize");
    api.stop = systemProc<decltype(api.stop)>(api.module, "MagUninitialize");
    api.read = systemProc<decltype(api.read)>(api.module, "MagGetFullscreenColorEffect");
    api.write = systemProc<decltype(api.write)>(api.module, "MagSetFullscreenColorEffect");
    if (!api.start || !api.stop || !api.read || !api.write) {
        FreeLibrary(api.module);
        return false;
    }
    colorApi = api;
    initialized = api.start() != FALSE;
    return initialized;
}
enum class ColorResult { Applied, Occupied, Failed };

// Reconcile a read against both possible outcomes of an interrupted write.
// A matching target alone is insufficient. We must have written it first.
bool recognizeTint(const MAGCOLOREFFECT& current) {
    if (equalColor(current, neutral()))
        confirmedTint = 0;
    else if (pendingTint && equalColor(current, tint(pendingTint)))
        confirmedTint = pendingTint;
    else if (!confirmedTint || !equalColor(current, tint(confirmedTint))) {
        confirmedTint = pendingTint = 0;
        return false;
    }
    pendingTint = 0;
    return true;
}
ColorResult applyTint(int k) {
    MAGCOLOREFFECT current = {};
    if (!colorApi.read(&current))
        return ColorResult::Failed;
    if (!recognizeTint(current))
        return ColorResult::Occupied;
    if (confirmedTint == k)
        return ColorResult::Applied;
    auto wanted = tint(k);
    if (!colorApi.write(&wanted))
        return ColorResult::Failed;
    pendingTint = k;
    if (!colorApi.read(&current))
        return ColorResult::Failed;
    if (!recognizeTint(current))
        return ColorResult::Occupied;
    return confirmedTint == k ? ColorResult::Applied : ColorResult::Failed;
}
bool setColor(int k) {
    if (closePending && !releaseColorApi())
        return false;
    if (!k && !confirmedTint && !pendingTint)
        return true;
    if (!startColor())
        return false;
    auto result = applyTint(k);
#ifndef BW_STANDARD_COLOR
    if (result == ColorResult::Failed && !colorApi.module) {
        // One handoff per process. Read again through Magnification before
        // deciding whether any retry is safe, including when disabling Flux.
        user32Disabled = true;
        if (!releaseColorApi() || !startColor())
            return false;
        result = applyTint(k);
    }
#endif
    return result == ColorResult::Applied || (!k && result == ColorResult::Occupied);
}
void endColor() {
    // A failed reset can be transient. Recheck ownership before one final retry.
    if ((confirmedTint || pendingTint) && !setColor(0))
        setColor(0);
    if (!releaseColorApi())
        releaseColorApi();
}
int minuteOfDay(const SYSTEMTIME& t) {
    return 60 * t.wHour + t.wMinute;
}
int minuteNow() {
    SYSTEMTIME now;
    GetLocalTime(&now);
    return minuteOfDay(now);
}
// At 06:30 a single neutral minute separates warm and cool. Keep an
// existing session through that minute. A cold start still loads nothing.
bool keepSession(bool enabled, int minute) {
    return enabled && minute == 390;
}
bool applyScheduledColor(int k, bool retain = false) {
    // Restarting the session on each paused retry faults in extra private pages.
    // Keep it until neutral, including while restoration still needs a retry.
    if (!setColor(k))
        return false;
    if (!k && !retain)
        return releaseColorApi();
    return true;
}
constexpr UINT fluxTimer = 5;
bool fluxTimerFailed;
void schedule() {
    KillTimer(owner, fluxTimer);
    fluxTimerFailed = false;
    // Read the clock once so a minute boundary cannot skip a tint step.
    SYSTEMTIME t;
    GetLocalTime(&t);
    int m = minuteOfDay(t), k = flux ? strength(m) : 0;
    bool success = applyScheduledColor(k, keepSession(flux, m));
    paused = flux && !success;
    if (!success) {
        fluxTimerFailed = !SetTimer(owner, fluxTimer, 60000, nullptr);
        return;
    }
    if (!flux)
        return;
    int delay = 1;
    while (delay < 30 && strength((m + delay) % 1440) == k)
        ++delay;
    UINT remaining = delay * 60000 - t.wSecond * 1000 - t.wMilliseconds;
    fluxTimerFailed = !SetTimer(owner, fluxTimer, remaining, nullptr);
}
void toggleFlux() {
    DWORD value = !flux;
    if (Registry().write(prefs, L"Flux", REG_DWORD, &value, sizeof value)) {
        MessageBoxW(owner, L"Could not save Flux mode.", name, MB_OK);
        return;
    }
    flux = value;
    schedule();
}
