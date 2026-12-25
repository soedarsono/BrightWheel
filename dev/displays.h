// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "monitor-worker.h"
#include "arena.h"

// Some laptop panels reject intermediate percentages. Cache the short list
// on the first write and reset it on resume or a display topology change.
struct PanelLevels {
    // Each percentage from 0 through 100 needs a single bit.
    DWORD supported[4] = {};
    bool queried = false, any = false;
    void include(unsigned percent) {
        if (percent > 100)
            return;
        supported[percent / 32] |= DWORD(1) << (percent % 32);
        any = true;
    }
    bool supports(unsigned percent) const {
        return percent <= 100 && (supported[percent / 32] & (DWORD(1) << (percent % 32))) != 0;
    }

    void query(HANDLE lcd) {
        if (queried)
            return;
        BYTE levels[256] = {};
        DWORD length = 0;
        queried = true;
        if (!DeviceIoControl(lcd, IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS, nullptr, 0, levels,
                             sizeof levels, &length, nullptr))
            return;
        for (DWORD i = 0; i < length && i < sizeof levels; i++)
            include(levels[i]);
    }

    int target(int current, int requested) const {
        if (current < 0 || current > 100 || requested < 0 || requested > 100)
            return -1;
        if (!any || supports(requested) || current == requested)
            return requested;
        const int direction = requested > current ? 1 : -1;
        int best = current, nearest = 101;
        for (int i = current + direction; i >= 0 && i <= 100; i += direction) {
            if (!supports(i))
                continue;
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
}
int panel(int target = -1) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!lcdCache) {
            auto handle = openLcd();
            if (handle == INVALID_HANDLE_VALUE)
                return -1;
            lcdCache = handle;
        }
        const auto f = lcdCache;
        DISPLAY_BRIGHTNESS d = {};
        DWORD n = 0;
        int b = -1;
        if (DeviceIoControl(f, IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS, nullptr, 0, &d, sizeof d, &n,
                            nullptr) &&
            n >= sizeof d) {
            bool ac = d.ucDisplayPolicy == DISPLAYPOLICY_AC;
            if (d.ucDisplayPolicy != DISPLAYPOLICY_DC && !ac) {
                SYSTEM_POWER_STATUS s = {};
                ac = GetSystemPowerStatus(&s) && s.ACLineStatus == 1;
            }
            b = ac ? d.ucACBrightness : d.ucDCBrightness;
            if (target >= 0 && target <= 100 && b <= 100) {
                panelLevels.query(f);
                target = panelLevels.target(b, target);
                d.ucDisplayPolicy = ac ? DISPLAYPOLICY_AC : DISPLAYPOLICY_DC;
                if (ac)
                    d.ucACBrightness = target;
                else
                    d.ucDCBrightness = target;
                b = DeviceIoControl(f, IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS, &d, sizeof d, nullptr, 0, &n,
                                    nullptr)
                        ? target
                        : -1;
            }
            if (b < 0 || b > 100) {
                releaseLcd();
                panelLevels = {};
                return -1;
            }
            return b;
        }
        releaseLcd();
        panelLevels = {};
    }
    return -1;
}

struct MonitorApi {
    HMODULE module;
    decltype(&GetNumberOfPhysicalMonitorsFromHMONITOR) count;
    decltype(&GetPhysicalMonitorsFromHMONITOR) enumerate;
    decltype(&GetMonitorBrightness) read;
    decltype(&SetMonitorBrightness) write;
    decltype(&DestroyPhysicalMonitor) close;
};
struct ExternalDisplay {
    HANDLE handle;
    DWORD minimum, maximum, lastValue;
    wchar_t key[128], label[2 * PHYSICAL_MONITOR_DESCRIPTION_SIZE + 24];
};
#include "scan-space.h"
struct DisplayList {
    MonitorApi api;
    ExternalDisplay* entries;
    size_t count, capacity;
    bool grow() {
        if (count < capacity)
            return true;
        if (!count) {
            entries = displayArena.take(inlineDisplays);
            if (entries) {
                capacity = inlineDisplays;
                return true;
            }
        }
        if (capacity > SIZE_MAX / (2 * sizeof(ExternalDisplay)))
            return false;
        size_t next = capacity ? capacity * 2 : 2;
        auto heap = GetProcessHeap();
        bool fromArena = entries == displayArena.slots;
        auto* a = static_cast<ExternalDisplay*>(
            entries && !fromArena ? HeapReAlloc(heap, 0, entries, next * sizeof(ExternalDisplay))
                                  : HeapAlloc(heap, 0, next * sizeof(ExternalDisplay)));
        if (!a)
            return false;
        if (fromArena) {
            for (size_t i = 0; i < count; ++i)
                a[i] = entries[i];
            displayArena.reset();
        }
        entries = a;
        capacity = next;
        return true;
    }
    void clear() {
        for (size_t i = 0; i < count; i++)
            api.close(entries[i].handle);
        if (entries == displayArena.slots)
            displayArena.reset();
        else if (entries)
            HeapFree(GetProcessHeap(), 0, entries);
        if (api.module)
            FreeLibrary(api.module);
        *this = {};
    }
};

// The UI owns currentDisplays. A scan takes the entire old inventory, then
// closes and replaces it on the same thread that performs reads and writes.
DisplayList currentDisplays = {}, scanning = {};
static auto& monitorApi = currentDisplays.api;
static auto& externalDisplays = currentDisplays.entries;
static auto& externalCount = currentDisplays.count;
int selectedExternal;
bool internalAvailable = false, displaysKnown = false, discoveryPending = false;
constexpr UINT firstExternal = 1000;
wchar_t previousKey[128] = {};
bool rescanRequested = false;
MonitorWorker monitorWorker;
bool displayWritePending = false, displayReadPending = false, checkingPower = false;
bool retryScheduled = false;
unsigned retries = 0;
void update(int);
void displayListChanged();
void verifiedPowerMenu();

int brightnessPercent(DWORD minimum, DWORD current, DWORD maximum) {
    if (maximum <= minimum || current < minimum || current > maximum)
        return -1;
    const auto range = static_cast<unsigned long long>(maximum) - minimum;
    return int(((current - minimum) * 100ULL + range / 2) / range);
}
DWORD brightnessUnits(DWORD minimum, DWORD maximum, int percent) {
    return minimum +
           DWORD(((maximum - minimum) * static_cast<unsigned long long>(clamp(percent, 0, 100)) + 50) /
                 100);
}

bool loadMonitorApi(MonitorApi& api) {
    api.module = LoadLibraryExW(L"Dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!api.module)
        return false;
    api.count = systemProc<decltype(api.count)>(api.module, "GetNumberOfPhysicalMonitorsFromHMONITOR");
    api.enumerate = systemProc<decltype(api.enumerate)>(api.module, "GetPhysicalMonitorsFromHMONITOR");
    api.read = systemProc<decltype(api.read)>(api.module, "GetMonitorBrightness");
    api.write = systemProc<decltype(api.write)>(api.module, "SetMonitorBrightness");
    api.close = systemProc<decltype(api.close)>(api.module, "DestroyPhysicalMonitor");
    return api.count && api.enumerate && api.read && api.write && api.close;
}
BOOL CALLBACK collectDisplays(HMONITOR monitor, HDC, LPRECT, LPARAM) {
    auto& api = scanning.api;
    MONITORINFOEXW info = {};
    info.cbSize = sizeof(info);
    DWORD count = 0;
    if (!GetMonitorInfoW(monitor, &info) || !api.count(monitor, &count) || !count || count > 256)
        return TRUE;
    ScanBatch storage(count);
    auto* monitors = storage.items;
    if (!monitors || !api.enumerate(monitor, count, monitors))
        return TRUE;
    for (DWORD i = 0; i < count; i++) {
        const auto& physical = monitors[i];
        DWORD low = 0, high = 0, value = 0;
        if (!api.read(physical.hPhysicalMonitor, &low, &value, &high) ||
            brightnessPercent(low, value, high) < 0) {
            api.close(physical.hPhysicalMonitor);
            continue;
        }
        if (!scanning.grow()) {
            api.close(physical.hPhysicalMonitor);
            continue;
        }
        auto& entry = scanning.entries[scanning.count++];
        entry = {};
        entry.handle = physical.hPhysicalMonitor;
        entry.minimum = low;
        entry.maximum = high;
        entry.lastValue = value;
        const wchar_t* description =
            physical.szPhysicalMonitorDescription[0] ? physical.szPhysicalMonitorDescription : L"Monitor";
        size_t used = 0;
        for (size_t j = 0; j < PHYSICAL_MONITOR_DESCRIPTION_SIZE && description[j]; j++) {
            if (description[j] == L'&')
                entry.label[used++] = L'&';
            entry.label[used++] = description[j];
        }
        Text(entry.label + used, _countof(entry.label) - used)
            .append(L" (")
            .number(scanning.count)
            .character(L')');
        DISPLAY_DEVICEW device = {};
        device.cb = sizeof(device);
        EnumDisplayDevicesW(info.szDevice, i, &device, EDD_GET_DEVICE_INTERFACE_NAME);
        if (device.DeviceID[0])
            lstrcpynW(entry.key, device.DeviceID, _countof(entry.key));
        else
            Text(entry.key).append(info.szDevice).character(L'/').number(i);
    }
    return TRUE;
}
void scanMonitors() {
    scanning.clear();
    if (loadMonitorApi(scanning.api))
        EnumDisplayMonitors(nullptr, nullptr, collectDisplays, 0);
    if (!scanning.count)
        scanning.clear();
}
void MonitorWorker::perform(Job& job) {
    if (job.task == Scan) {
        scanMonitors();
        return;
    }
    if (job.task == Write && job.write(job.handle, job.value)) {
        job.valid = true;
        return;
    }
    // Reconcile a failed write with hardware before publishing the result.
    job.valid = job.read(job.handle, &job.minimum, &job.value, &job.maximum) &&
                brightnessPercent(job.minimum, job.value, job.maximum) >= 0;
}
void releaseDisplays() {
    releaseLcd();
    monitorWorker.shutdown([] {
        currentDisplays.clear();
        scanning.clear();
    });
}

// A disconnected selected external display must never redirect a wheel
// gesture to the laptop or a different screen. Preserve its key until the
// display returns or the user explicitly selects another target.
bool usingInternalPanel() {
    return selectedExternal < 0 && internalAvailable && !previousKey[0];
}
void cancelPowerCheck() {
    checkingPower = false;
}

// The monitor may have changed independently since the previous hover.
// Preserve relative input until the fresh read returns, including steps
// that would hit a limit if computed from the stale percentage.
struct PendingSteps {
    int percent = 0;
    ULONGLONG last = 0;
};
PendingSteps pendingSteps;
void cancelDisplaySteps() {
    pendingSteps = {};
}
void deferDisplayStep(int change, ULONGLONG now) {
    auto& pending = pendingSteps;
    if (now - pending.last > 1500)
        pending = {};
    pending.last = now;
    pending.percent = clamp(pending.percent + change, -100, 100);
    update(clamp(level + change, 0, 100));
}
void clearRecovery() {
    if (retryScheduled) {
        KillTimer(owner, 9);
        retryScheduled = false;
    }
    retries = 0;
}
void selectDisplay(int index) {
    if (!discoveryPending)
        monitorWorker.cancel();
    displayWritePending = displayReadPending = checkingPower = false;
    cancelDisplaySteps();
    selectedExternal = index;
    previousKey[0] = 0;
    clearRecovery();
}
void requestRecovery() {
    if (!testing && !retryScheduled && !discoveryPending && retries < 5) {
        retryScheduled = SetTimer(owner, 9, 500u << retries, nullptr) != 0;
        ++retries;
    }
}
void acceptScan() {
    currentDisplays = scanning;
    scanning = {};
    discoveryPending = false;
    displaysKnown = true;
    for (size_t i = 0; i < externalCount; i++) {
        if (previousKey[0] && sameText(externalDisplays[i].key, previousKey)) {
            selectedExternal = int(i);
            previousKey[0] = 0;
            break;
        }
    }
    if (selectedExternal < 0 && !previousKey[0] && !internalAvailable && externalCount)
        selectedExternal = 0;
}
void discoverDisplays(bool synchronous = false) {
    if (discoveryPending) {
        rescanRequested = true;
        return;
    }
    if (retryScheduled) {
        KillTimer(owner, 9);
        retryScheduled = false;
    }
    internalAvailable = panel() >= 0;
    if (selectedExternal >= 0)
        Text(previousKey).append(externalDisplays[selectedExternal].key);
    monitorWorker.cancel();
    displayWritePending = displayReadPending = checkingPower = false;
    cancelDisplaySteps();
    scanning = currentDisplays;
    currentDisplays = {};
    selectedExternal = -1;
    discoveryPending = true;
    if (synchronous || testing) {
        scanMonitors();
        acceptScan();
    } else if (!monitorWorker.submit(owner, {MonitorWorker::Scan})) {
        acceptScan(); // Thread creation failed. Preserve the previous inventory.
        requestRecovery();
    } else if (!usingInternalPanel())
        update(-1);
}
void retryDisplays() {
    if (!retryScheduled)
        return;
    KillTimer(owner, 9);
    retryScheduled = false;
    discoverDisplays();
}
void topologyChanged() {
    releaseLcd();
    panelLevels = {};
    retries = 0;
    if (!discoveryPending && !previousKey[0] && !externalCount && panel() >= 0) {
        internalAvailable = true;
        displaysKnown = false; // Probe new external hardware only if the picker opens.
    } else
        discoverDisplays();
}

int cachedLevel() {
    if (selectedExternal < 0)
        return usingInternalPanel() ? panel() : -1;
    const auto& d = externalDisplays[selectedExternal];
    return brightnessPercent(d.minimum, d.lastValue, d.maximum);
}
bool submitRequest(MonitorWorker::Task task, DWORD value) {
    auto& d = externalDisplays[selectedExternal];
    if (!monitorWorker.submit(
            owner, {task, d.handle, monitorApi.read, monitorApi.write, d.minimum, value, d.maximum})) {
        requestRecovery();
        return false;
    }
    displayReadPending = task == MonitorWorker::Read;
    displayWritePending = task == MonitorWorker::Write;
    return true;
}
int readPanel() {
    if (selectedExternal < 0) {
        int result = cachedLevel();
        if (result < 0)
            requestRecovery();
        return result;
    }
    auto& d = externalDisplays[selectedExternal];
    if (testing) {
        if (!monitorApi.read(d.handle, &d.minimum, &d.lastValue, &d.maximum))
            return -1;
    } else if (!displayWritePending && !displayReadPending && !retryScheduled) {
        if (!submitRequest(MonitorWorker::Read, 0))
            return -1;
    }
    return retryScheduled ? -1 : cachedLevel();
}
DWORD targetUnits(const ExternalDisplay& d, int percent) {
    DWORD raw = brightnessUnits(d.minimum, d.maximum, percent);
    // A one-percent step must still move panels with coarse hardware levels.
    if (raw == d.lastValue) {
        int current = brightnessPercent(d.minimum, raw, d.maximum);
        if (percent > current && raw < d.maximum)
            ++raw;
        if (percent < current && raw > d.minimum)
            --raw;
    }
    return raw;
}
int writePanelValue(int percent) {
    if (selectedExternal < 0)
        return usingInternalPanel() ? panel(percent) : -1;
    auto& d = externalDisplays[selectedExternal];
    DWORD raw = targetUnits(d, percent);
    cancelPowerCheck();
    cancelDisplaySteps();
    if (testing) {
        if (!monitorApi.write(d.handle, raw))
            return -1;
    } else if (!submitRequest(MonitorWorker::Write, raw))
        return -1;
    d.lastValue = raw;
    return cachedLevel();
}
bool needsLastStep() {
    if (selectedExternal < 0)
        return false;
    const auto& d = externalDisplays[selectedExternal];
    return d.lastValue != d.minimum;
}
bool powerMenuReady() {
    if (selectedExternal < 0)
        return readPanel() == 0;
    if (displayWritePending || checkingPower || needsLastStep())
        return false;
    checkingPower = displayReadPending || submitRequest(MonitorWorker::Read, 0);
    return false;
}
void finishDisplayWrite() {
    MonitorWorker::Job result;
    if (!monitorWorker.take(result))
        return;
    if (result.task == MonitorWorker::Scan) {
        acceptScan();
        if (rescanRequested) {
            rescanRequested = false;
            discoverDisplays();
            return;
        }
        int actual = cachedLevel();
        if (actual < 0)
            requestRecovery();
        else
            retries = 0;
        update(actual);
        displayListChanged();
        return;
    }
    if (selectedExternal < 0)
        return;
    bool verify = checkingPower && result.task == MonitorWorker::Read;
    int adjustment = GetTickCount64() - pendingSteps.last <= 1500 ? pendingSteps.percent : 0;
    cancelDisplaySteps();
    displayWritePending = displayReadPending = checkingPower = false;
    if (!result.valid) {
        update(-1);
        requestRecovery();
        return;
    }
    retries = 0;
    auto& d = externalDisplays[selectedExternal];
    d.minimum = result.minimum;
    d.maximum = result.maximum;
    d.lastValue = result.value;
    int actual = cachedLevel();
    int target = clamp(actual + adjustment, 0, 100);
    if (target != actual || (adjustment < 0 && !actual && needsLastStep())) {
        update(writePanelValue(target));
        return;
    }
    update(actual);
    if (verify && result.value == result.minimum)
        verifiedPowerMenu();
}

// Diagnostic mode has no event loop. Preserve the exact hardware units,
// even when several raw values map to the same displayed percentage.
DWORD displayRaw(int percent) {
    return selectedExternal < 0 ? DWORD(percent) : externalDisplays[selectedExternal].lastValue;
}
int representableTarget(int requested, int current) {
    if (selectedExternal < 0) {
        HANDLE f = openLcd();
        if (f == INVALID_HANDLE_VALUE)
            return -1;
        panelLevels.query(f);
        CloseHandle(f);
        return panelLevels.target(current, requested);
    }
    const auto& d = externalDisplays[selectedExternal];
    return brightnessPercent(d.minimum, targetUnits(d, requested), d.maximum);
}
bool restoreDiagnosticLevel(DWORD raw, int original) {
    if (readPanel() != original || displayRaw(original) != raw) {
        if (selectedExternal < 0) {
            if (panel(original) != original)
                return false;
        } else if (!monitorApi.write(externalDisplays[selectedExternal].handle, raw))
            return false;
    }
    int actual = readPanel();
    update(actual);
    return actual == original && displayRaw(actual) == raw;
}
