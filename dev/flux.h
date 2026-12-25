// SPDX-License-Identifier: Apache-2.0
#pragma once
// Color session, ownership, local-time transitions and saved preference.
bool flux = false, paused = false, initialized = false, ours = false;
MAGCOLOREFFECT applied = {};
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
    HMODULE module;
    decltype(&MagInitialize) start;
    decltype(&MagUninitialize) stop;
    decltype(&MagGetFullscreenColorEffect) read;
    decltype(&MagSetFullscreenColorEffect) write;
};
ColorApi colorApi = {};
#ifdef BW_LOCAL_COLOR
#include "desktop-color.h"
#endif

bool startColor() {
    if (initialized)
        return true;
    if (colorApi.module) {
        initialized = colorApi.start() != FALSE;
        return initialized;
    }
#ifdef BW_LOCAL_COLOR
    if (LocalColor::open(colorApi)) {
        initialized = true;
        return true;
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
bool setColor(int k) {
    if (!initialized && !k)
        return true;
    if (!startColor())
        return false;
    MAGCOLOREFFECT current = {}, id = neutral();
    if (!colorApi.read(&current))
        return false;
    if (!ours || !equalColor(current, applied)) {
        ours = false;
        if (!equalColor(current, id))
            return !k; // another app owns this filter
    }
    auto wanted = tint(k);
    if (!equalColor(current, wanted)) {
        if (!colorApi.write(&wanted))
            return false;
        applied = wanted;
        ours = k != 0;
        if (!colorApi.read(&current) || !equalColor(current, wanted))
            return false;
    }
    if (!k)
        ours = false;
    return true;
}
void releaseColorApi() {
    if (initialized) {
        if (!colorApi.stop())
            return;
        initialized = false;
    }
    if (colorApi.module)
        FreeLibrary(colorApi.module);
    colorApi = {};
    ours = false;
}
void endColor() {
    if (ours)
        setColor(0);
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
    if (!k && !(retain && initialized))
        releaseColorApi();
    return true;
}
constexpr UINT fluxTimer = 5;
void schedule() {
    KillTimer(owner, fluxTimer);
    // Read the clock once so a minute boundary cannot skip a tint step.
    SYSTEMTIME t;
    GetLocalTime(&t);
    int m = minuteOfDay(t), k = flux ? strength(m) : 0;
    bool success = applyScheduledColor(k, keepSession(flux, m));
    paused = flux && !success;
    if (!success) {
        SetTimer(owner, fluxTimer, 60000, nullptr);
        return;
    }
    if (!flux)
        return;
    int delay = 1;
    while (delay < 30 && strength((m + delay) % 1440) == k)
        ++delay;
    SetTimer(owner, fluxTimer, delay * 60000 - t.wSecond * 1000 - t.wMilliseconds, nullptr);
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
