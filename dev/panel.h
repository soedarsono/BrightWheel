// SPDX-License-Identifier: Apache-2.0
#pragma once

// Some laptop panels reject intermediate percentages. Cache the short list
// on the first write and reset it on resume or a display topology change.
struct PanelLevels {
    // Each percentage from 0 through 100 needs a single bit.
    DWORD supported[4] = {};
    BYTE queryAttempts = 0;
    bool any = false;
    void include(unsigned percent) {
        if (percent > 100) return;
        supported[percent / 32] |= DWORD(1) << (percent % 32);
        any = true;
    }
    bool supports(unsigned percent) const {
        return percent <= 100 && (supported[percent / 32] & (DWORD(1) << (percent % 32))) != 0;
    }

    void query(HANDLE lcd) {
        // A transient failure gets one more try on a later write. Stop probing
        // unsupported drivers until the panel cache is invalidated.
        constexpr BYTE maxAttempts = 2;
        if (queryAttempts == maxAttempts) return;
        BYTE levels[256] = {};
        DWORD length = 0;
        ++queryAttempts;
        if (!DeviceIoControl(lcd, IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS, nullptr, 0, levels,
                             sizeof levels, &length, nullptr))
            return;
        queryAttempts = maxAttempts;
        for (DWORD i = 0; i < length && i < sizeof levels; i++)
            include(levels[i]);
    }

    // Only combine steps when every intermediate percentage is a real level.
    bool continuous() const {
        return supported[0] == MAXDWORD && supported[1] == MAXDWORD && supported[2] == MAXDWORD &&
               (supported[3] & 31u) == 31u;
    }
    int target(int current, int requested) const {
        if (current < 0 || current > 100 || requested < 0 || requested > 100) return -1;
        if (!any || supports(requested) || current == requested) return requested;
        const int direction = requested > current ? 1 : -1;
        int best = current, nearest = 101;
        for (int i = current + direction; i >= 0 && i <= 100; i += direction) {
            if (!supports(i)) continue;
            const int distance = i > requested ? i - requested : requested - i;
            if (distance <= nearest) {
                best = i;
                nearest = distance;
            }
        }
        return best;
    }
};
PanelLevels panelLevels;
HANDLE openLcd() {
    return CreateFileW(L"\\\\.\\LCD", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                       nullptr);
}
// The UI owns a single shared-access, zero-rights LCD handle.
// Invalidate it on a topology or power change, and retry failed queries once.
// Never replay a write whose outcome is unknown.
HANDLE lcdCache;
void releaseLcd() {
    if (lcdCache)
        CloseHandle(lcdCache);
    lcdCache = nullptr;
    panelLevels = {};
}
// One reading supplies both the starting level and the AC/DC policy for
// this event. Never retain a policy across wheel messages or replay a write.
struct PanelReading {
    DISPLAY_BRIGHTNESS state = {};
    bool probed = false;
    int value = -1;

    bool read();

    // Choosing a timing policy and writing a step can use the same reading.
    // A failed probe can retry on a later step, never twice on this one.
    void probeLevels() {
        if (probed) return;
        probed = true;
        panelLevels.query(lcdCache);
    }

    int write(int requested) {
        probeLevels();
        int target = panelLevels.target(value, requested);
        if (target < 0) return -1;
        if (state.ucDisplayPolicy == DISPLAYPOLICY_AC)
            state.ucACBrightness = BYTE(target);
        else
            state.ucDCBrightness = BYTE(target);
        DWORD bytes = 0;
        if (DeviceIoControl(lcdCache, IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS, &state, sizeof state,
                            nullptr, 0, &bytes, nullptr))
            return target;
        releaseLcd();
        return -1;
    }
};

BW_IDLE bool PanelReading::read() {
    probed = false;
    value = -1;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!lcdCache) {
            HANDLE handle = openLcd();
            if (handle == INVALID_HANDLE_VALUE) return false;
            lcdCache = handle;
        }
        DWORD bytes = 0;
        if (!DeviceIoControl(lcdCache, IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS, nullptr, 0,
                             &state, sizeof state, &bytes, nullptr) || bytes < sizeof state) {
            releaseLcd();
            continue;
        }
        if (state.ucDisplayPolicy != DISPLAYPOLICY_AC && state.ucDisplayPolicy != DISPLAYPOLICY_DC) {
            SYSTEM_POWER_STATUS power = {};
            bool ac = GetSystemPowerStatus(&power) && power.ACLineStatus == 1;
            state.ucDisplayPolicy = ac ? DISPLAYPOLICY_AC : DISPLAYPOLICY_DC;
        }
        value = state.ucDisplayPolicy == DISPLAYPOLICY_AC ? state.ucACBrightness : state.ucDCBrightness;
        if (value <= 100) return true;
        releaseLcd();
        return false;
    }
    return false;
}

BW_IDLE int panel(int target = -1) {
    PanelReading current;
    if (!current.read()) return -1;
    return target >= 0 && target <= 100 ? current.write(target) : current.value;
}
