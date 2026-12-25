// SPDX-License-Identifier: Apache-2.0
#define _UNICODE
#define _WIN32_WINNT 0x0a00
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <ntddvdeo.h>
#include <highlevelmonitorconfigurationapi.h>
#include <magnification.h>
extern "C" {
BOOL WINAPI MagInitialize();
BOOL WINAPI MagUninitialize();
BOOL WINAPI MagGetFullscreenColorEffect(MAGCOLOREFFECT*);
BOOL WINAPI MagSetFullscreenColorEffect(MAGCOLOREFFECT*);
}
#include <powrprof.h>
#include "text.h"

#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
constexpr auto name = L"BrightWheel";
constexpr auto run = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr bool validStep(DWORD value) { return value == 1 || value == 2 || value == 5 || value == 10; }
constexpr UINT trayMsg = WM_APP + 12;
constexpr UINT hoverTimer = 1, trayRetryTimer = 2, topologyTimer = 3;
HWND owner, pad, meter;
HICON icons[4];
int level, step, lastTier;
DWORD taskbar;
bool active = false, menuUp = false, added = false, testing = false;
bool firstHoverCheck = false;
ULONGLONG readTime = 0;
RECT box;
template <class Function> Function systemProc(HMODULE module, const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}
#include "tray-shell.h"
#include "registry.h"
#include "displays.h"
constexpr auto prefs = L"Software\\BrightWheel";
// Keep writable globals in one zero-filled section. Set the nonzero defaults
// explicitly before any startup path, including hardware diagnostics.
void initializeDefaults() {
    level = lastTier = selectedExternal = -1;
    step = 5;
}
#include "flux.h"

int tier(int b) { return b <= 0 ? 0 : b <= 33 ? 1 : b <= 66 ? 2 : 3; }
// Four precompiled icons, starting with a crescent at zero.
HICON sun(int t) {
    return (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(100 + t), IMAGE_ICON, 32, 32, 0);
}
bool area(RECT& r) {
    NOTIFYICONIDENTIFIER id = {sizeof(id)};
    id.hWnd = owner;
    id.uID = 1;
    auto rect = shell.get<decltype(&Shell_NotifyIconGetRect)>("Shell_NotifyIconGetRect");
    return rect && SUCCEEDED(rect(&id, &r)) && !IsRectEmpty(&r);
}
// Construct the Explorer message only during an actual change. The tray
// identity lives in the owner HWND and icon ID. Only ADD sets the callback.
bool notifyTray(DWORD command) {
    NOTIFYICONDATAW ni = {sizeof(ni)};
    ni.hWnd = owner;
    ni.uID = 1;
    if (command == NIM_ADD || command == NIM_MODIFY) {
        ni.uFlags = NIF_ICON;
        ni.hIcon = icons[tier(level)];
    }
    if (command == NIM_ADD) {
        ni.uFlags |= NIF_MESSAGE | NIF_TIP;
        ni.uCallbackMessage = trayMsg;
    }
    if (command == NIM_SETVERSION)
        ni.uVersion = NOTIFYICON_VERSION_4;
    return sendTray(command, ni);
}
// Only merge label paints during a rapid burst. The LCD, tray tier and
// first step respond immediately. Later input never moves the deadline.
constexpr UINT meterTimer = 8;
constexpr UINT labelIntervalMs = 12;
bool meterPending;
ULONGLONG lastLabel;
void cancelLabelTimer() {
    if (meterPending) {
        KillTimer(owner, meterTimer);
        meterPending = false;
    }
}
void redrawLabel(bool urgent, ULONGLONG now) {
    if (!urgent && lastLabel && now - lastLabel < labelIntervalMs) {
        if (!meterPending)
            meterPending = SetTimer(owner, meterTimer, USER_TIMER_MINIMUM, nullptr) != 0;
        if (meterPending) return;
    }
    cancelLabelTimer();
    lastLabel = now;
    InvalidateRect(meter, nullptr, FALSE);
}
void update(int b) {
    level = b >= 0 && b <= 100 ? b : -1;
    if (level >= 0)
        readTime = GetTickCount64();
    const bool changeIcon = added && level >= 0 && tier(level) != lastTier;
    if (active)
        redrawLabel(changeIcon || level <= 0 || level == 100, readTime);
    if (!changeIcon) return;
    // Explorer can block a tier change. Paint the number before calling it.
    if (active)
        UpdateWindow(meter);
    if (notifyTray(NIM_MODIFY))
        lastTier = tier(level);
}
void addTray() {
    added = notifyTray(NIM_ADD);
    if (added) {
        notifyTray(NIM_SETVERSION);
        lastTier = tier(level);
        KillTimer(owner, trayRetryTimer);
    } else
        SetTimer(owner, trayRetryTimer, 3000, nullptr);
}
constexpr int showPower = 101; // Outside the 0-100 brightness range.
bool fromTouchpad() {
    INPUT_MESSAGE_SOURCE input = {};
    return GetCurrentInputMessageSource(&input) && input.deviceType == IMDT_TOUCHPAD;
}
// Wheel deltas can arrive in fractions of a notch. Keep that remainder
// separate from the extra downward travel needed to open Sleep at zero.
struct Scroll {
    int carry = 0, amount = 0;
    bool precision = false, dismissed = false;
    ULONGLONG last = 0, since = 0;
    bool newBurst(ULONGLONG now) const { return !last || now - last > 430; }
    int ticks(int delta, ULONGLONG now) {
        if (newBurst(now) || (carry != 0 && (delta > 0) != (carry > 0)))
            carry = 0;
        last = now;
        carry += delta;
        int whole = carry / WHEEL_DELTA;
        carry %= WHEEL_DELTA;
        return whole;
    }
    int apply(int delta, ULONGLONG now, int value, bool touchpad = false) {
        if (newBurst(now) || delta > 0 || value != 0) {
            since = 0;
            amount = 0;
            precision = dismissed = false;
        }
        if (delta < 0 && value == 0) {
            last = now;
            if (dismissed) return 0; // Ignore the tail of the swipe that closed a menu at zero.
            if (!amount)
                since = now;
            // Some drivers expose two-finger scroll as fractional wheel messages.
            precision |= touchpad || delta % WHEEL_DELTA != 0;
            amount -= delta;
            carry = 0;
            if (now - since >= (precision ? 250u : 500u) && amount >= (precision ? 90 : 180)) {
                *this = {};
                return showPower;
            }
            return 0;
        }
        return clamp(value + ticks(delta, now) * step, 0, 100);
    }
} scroll;

// Budget transitions happen at launch, first interaction and idle.
constexpr SIZE_T activeKiB = 876, idleKiB = 320;
constexpr UINT idleTimer = 6;
constexpr UINT quietMs = 4500;
bool idleBudget, trimRequested;
void idleLater() {
    if (!testing)
        SetTimer(owner, idleTimer, quietMs, nullptr);
}
bool residentBudget(SIZE_T kib) {
    return SetProcessWorkingSetSizeEx(GetCurrentProcess(), 80u * 1024, kib * 1024,
                                      QUOTA_LIMITS_HARDWS_MAX_ENABLE) != FALSE;
}
void resumeWork() {
    trimRequested = false;
    if (!idleBudget) return;
    idleBudget = false;
    if (!residentBudget(activeKiB)) {
        // If the active budget was rejected, drop enforcement for this process.
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), 80u * 1024, idleKiB * 1024,
                                   QUOTA_LIMITS_HARDWS_MAX_DISABLE);
    }
    idleLater();
}
void finishIdle() {
    trimRequested = false;
    if (active || menuUp) return;
    if (monitorWorker.busy()) {
        idleLater();
        return;
    }
    idleBudget = residentBudget(idleKiB);
    K32EmptyWorkingSet(GetCurrentProcess());
}
void leave() {
    cancelLabelTimer();
    lastLabel = 0;
    cancelPowerCheck();
    cancelDisplaySteps();
    idleLater();
    active = false;
    KillTimer(owner, hoverTimer);
    ShowWindow(pad, SW_HIDE);
    ShowWindow(meter, SW_HIDE);
    scroll = {};
}
struct Bounds {
    int w, h, corner;
};
Bounds meterShape, menuShape;
void roundWindow(HWND h, int w, int height, int corner) {
    auto& saved = h == meter ? meterShape : menuShape;
    if (saved.w == w && saved.h == height && saved.corner == corner) return;
    HRGN region = CreateRoundRectRgn(0, 0, w + 1, height + 1, corner, corner);
    if (!region) return;
    if (SetWindowRgn(h, region, FALSE))
        saved = {w, height, corner};
    else
        DeleteObject(region);
}
void showInput(const RECT& r) {
    SetWindowPos(pad, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
void hover() {
    if (active || menuUp) return;
    resumeWork();
    POINT p = {};
    if (!GetCursorPos(&p) || !area(box) || !PtInRect(&box, p)) return;
    KillTimer(owner, idleTimer);
    active = true;
    scroll = {};
    showInput(box);
    update(readPanel());
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), &mi);
    int dpi = GetDpiForWindow(pad), w = MulDiv(level < 0 ? 180 : 128, dpi, 96), h = MulDiv(31, dpi, 96);
    int x =
        clamp(int(box.left + box.right - w) / 2, int(mi.rcWork.left + 8), int(mi.rcWork.right - w - 8));
    int y = box.top - h - MulDiv(5, dpi, 96);
    if (y < mi.rcWork.top)
        y = box.bottom + 10;
    roundWindow(meter, w, h, h / 4);
    SetWindowPos(meter, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, pad, 0};
    TrackMouseEvent(&track);
    firstHoverCheck = true;
    if (!SetTimer(owner, hoverTimer, 360, nullptr))
        leave();
}
#include "fonts.h"
void paint() {
    PAINTSTRUCT ps = {};
    HDC dc = BeginPaint(meter, &ps);
    RECT rc = {};
    GetClientRect(meter, &rc);
    int w = rc.right, h = rc.bottom;
    SetBkColor(dc, RGB(58, 58, 58));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(246, 246, 246));
    HFONT font = labelFont.forDpi(12, GetDpiForWindow(meter));
    auto prior = SelectObject(dc, font);
    wchar_t label[40] = L"Use display settings";
    if (level >= 0)
        Text(label).write(L"Brightness: ", level, L"%");
    SetTextAlign(dc, TA_CENTER | TA_TOP);
    drawLabel(dc, w / 2, (h - labelFont.line(dc)) / 2, ETO_OPAQUE | ETO_CLIPPED, &rc, label,
              lstrlenW(label), nullptr);
    SelectObject(dc, prior);
    EndPaint(meter, &ps);
}
bool starts() {
    wchar_t saved[MAX_PATH + 3] = {}, file[MAX_PATH] = {};
    DWORD bytes = sizeof(saved);
    if (Registry().read(run, name, RRF_RT_REG_SZ, saved, &bytes) != ERROR_SUCCESS) return false;
    DWORD length = GetModuleFileNameW(nullptr, file, MAX_PATH);
    if (!length || length >= MAX_PATH) return false;
    if (saved[0] != L'"') return lstrcmpiW(saved, file) == 0;
    if (saved[length + 1] != L'"' || saved[length + 2]) return false;
    saved[length + 1] = 0;
    return lstrcmpiW(saved + 1, file) == 0;
}
void toggleStartup() {
    wchar_t file[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, file, _countof(file));
    if (!length || length >= _countof(file)) {
        MessageBoxW(owner, L"Could not read the startup path.", name, MB_OK);
        return;
    }
    wchar_t cmd[MAX_PATH + 3];
    Text(cmd).write(L"\"", file, L"\"");
    Registry registry;
    LONG err = starts() ? registry.remove(run, name)
                        : registry.write(run, name, REG_SZ, cmd, DWORD((length + 3) * sizeof(wchar_t)));
    if (err)
        MessageBoxW(owner, L"Couldn't update startup settings.", name, MB_OK);
}
void openDisplaySettings() {
    leave();
    launchItem(owner, L"ms-settings:display", nullptr, SW_SHOWNORMAL);
}
#include "menus.h"

void verifiedPowerMenu() {
    POINT p = {};
    if (active && !menuUp && GetCursorPos(&p) && PtInRect(&box, p))
        popup(MenuPage::Sleep);
}
void releaseUnusedHeapPages() {
    HEAP_OPTIMIZE_RESOURCES_INFORMATION hints = {HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
    HeapSetInformation(nullptr, HeapOptimizeResources, &hints, sizeof(hints));
}
// Hover has its own timer. While hidden, only the icon needs to catch up.
constexpr UINT lcdSyncTimer = 12;
constexpr UINT lcdSyncMs = 3000;
void checkLcd() {
    if (!usingInternalPanel() || menuUp || GetTickCount64() - scroll.last < 500) return;
    int b = panel();
    // An earlier NIM_MODIFY may have failed even if the LCD value is unchanged.
    const bool iconStale = b >= 0 && added && tier(b) != lastTier;
    if (b < 0 || (b == level && !iconStale)) return;
    if (iconStale)
        resumeWork();
    update(b);
}
void scrollBrightness(int delta) {
    POINT p = {};
    if (!testing && (!GetCursorPos(&p) || !PtInRect(&box, p))) return;
    if (delta > 0)
        cancelPowerCheck();
    if (displayReadPending || displayWritePending || discoveryPending)
        finishDisplayWrite();
    if (!active) return;

    // Hardware keys can change brightness after hover. Read once on the first
    // step and reuse its policy if this same event needs to write to the LCD.
    const auto now = GetTickCount64();
    const bool stale = level < 0 || now - readTime > lcdSyncMs;
    PanelReading fresh;
    int current = level;
    if (usingInternalPanel() && (stale || scroll.newBurst(now))) {
        if (!fresh.read()) {
            update(-1);
            requestRecovery();
            return;
        }
        current = fresh.value;
    } else if (stale) {
        update(readPanel());
        current = level;
    }
    if (current < 0) return;
    if (displayReadPending) {
        int change = scroll.ticks(delta, now) * step;
        if (change)
            deferDisplayStep(change, now);
        return;
    }
    if (delta < 0 && !current && needsLastStep()) {
        scroll = {};
        update(writePanelValue(0));
        return;
    }

    const bool atMinimum = current == 0 && delta < 0;
    int target = scroll.apply(delta, now, current, atMinimum && fromTouchpad());
    if (target == current || target == showPower) {
        if (current != level)
            update(current);
        if (target == showPower && powerMenuReady())
            popup(MenuPage::Sleep);
        return;
    }
    int applied = fresh.value >= 0 ? fresh.write(target) : writePanelValue(target);
    update(applied);
    if (applied < 0)
        requestRecovery();
}
void checkHover() {
    POINT p = {};
    RECT current;
    if (!GetCursorPos(&p) || !PtInRect(&box, p) || !area(current) ||
        !EqualRect(&box, &current) || WindowFromPoint(p) != pad) {
        leave();
        return;
    }
    checkLcd();
    if (firstHoverCheck) {
        firstHoverCheck = false;
        if (!SetTimer(owner, hoverTimer, 1200, nullptr))
            leave();
    }
}

void handleTimer(UINT_PTR timer) {
    // Routine LCD polling should never raise the idle working-set limit.
    if (timer == lcdSyncTimer) {
        if (fluxTimerFailed)
            schedule();
        if (!active)
            checkLcd();
        return;
    }
    if (timer == idleTimer) {
        KillTimer(owner, idleTimer);
        trimRequested = !active && !menuUp;
        return;
    }
    if (timer == meterTimer) {
        if (meterPending)
            redrawLabel(true, GetTickCount64());
        return;
    }
    resumeWork();
    switch (timer) {
    case trayRetryTimer:
        if (!added)
            addTray();
        break;
    case hoverTimer:
        if (active)
            checkHover();
        break;
    case topologyTimer:
        if (!menuUp) {
            KillTimer(owner, topologyTimer);
            leave();
            topologyChanged();
            schedule();
            update(readPanel());
        }
        break;
    case displayRetryTimer:
        if (!menuUp)
            retryDisplays();
        break;
    case fluxTimer: schedule(); break;
    }
}
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    // The popup has no nonclient decorations. Its paint handler fills the client.
    if (msg == WM_NCPAINT) return 0;
    if (msg == WM_NCACTIVATE || msg == WM_ERASEBKGND) return TRUE;
    if (h == meter && msg == WM_PAINT) {
        paint();
        return 0;
    }
    // Precision touchpads can target the icon under the cursor instead of the focused menu.
    if (liteActive && (msg == WM_GESTURE || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL ||
                       msg == WM_POINTERWHEEL || msg == WM_POINTERHWHEEL))
        return liteProc(liteActive->h, msg, wp, lp);
    if (h == pad) {
        if (msg == WM_MOUSELEAVE && active) {
            POINT pt = {};
            if (!GetCursorPos(&pt) || !PtInRect(&box, pt))
                leave();
            return 0;
        }
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONUP) {
            popup(msg == WM_LBUTTONDBLCLK ? MenuPage::Sleep : MenuPage::Settings);
            return 0;
        }
        if (active && (msg == WM_MOUSEWHEEL || msg == WM_POINTERWHEEL)) {
            scrollBrightness(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }
    }
    if (h == owner) {
        if (msg == WM_TIMER) {
            handleTimer(wp);
            return 0;
        }
        const bool trayRestart = taskbar && msg == taskbar;
        if ((idleBudget || trimRequested) &&
            (msg == WM_CLOSE || msg == WM_ENDSESSION || msg == WM_TIMECHANGE || msg == WM_DISPLAYCHANGE ||
             msg == WM_POWERBROADCAST || msg == WM_FONTCHANGE || msg == MonitorWorker::completion ||
             trayRestart))
            resumeWork();
        if (msg == WM_CANCELMODE || msg == WM_DISPLAYCHANGE || trayRestart ||
            (msg == WM_POWERBROADCAST && wp == PBT_APMSUSPEND) || msg == WM_CLOSE ||
            (msg == WM_ENDSESSION && wp)) {
            session.wheel = 0;
            if (liteActive) liteActive->done = true;
            if (session.native && msg != WM_CANCELMODE) EndMenu();
        }
        if (msg == WM_INITMENUPOPUP && session.picker && HMENU(wp) == session.picker) {
            if (!displaysKnown && !discoveryPending)
                discoverDisplays();
            fillDisplays(HMENU(wp));
            return 0;
        }
        if (msg == MonitorWorker::completion) {
            finishDisplayWrite();
            return 0;
        }
        if (msg == trayMsg) {
            lp = LOWORD(lp);
            if (lp == WM_MOUSEMOVE || lp == NIN_POPUPOPEN)
                hover();
            if (lp == WM_LBUTTONDBLCLK)
                popup(MenuPage::Sleep);
            if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU || lp == NIN_KEYSELECT)
                popup(MenuPage::Settings,
                      lp == NIN_KEYSELECT || (lp == WM_CONTEXTMENU && DWORD(wp) == 0xffffffff));
            return 0;
        }
        if (trayRestart) {
            leave();
            addTray();
            return 0;
        }
        if (msg == WM_POWERBROADCAST) {
            if (wp == PBT_APMSUSPEND || wp == PBT_APMRESUMEAUTOMATIC)
                releaseLcd();
            if (wp == PBT_APMRESUMEAUTOMATIC) {
                SetTimer(owner, topologyTimer, 500, nullptr);
            }
            return TRUE;
        }
        if (msg == WM_FONTCHANGE) {
            labelFont.reset();
            menuFont.reset();
        }
        if (msg == WM_TIMECHANGE) {
            schedule();
            return 0;
        }
        if (msg == WM_DISPLAYCHANGE) {
            leave();
            releaseLcd();
            SetTimer(owner, topologyTimer, 900, nullptr);
        }
        if (msg == WM_CLOSE || msg == WM_ENDSESSION) {
            if (msg == WM_CLOSE || wp) {
                endColor();
                PostQuitMessage(0);
            }
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

#include "diagnostics.h"

void initializeBrightness() {
    const int initialLevel = panel();
    internalAvailable = initialLevel >= 0;
    if (internalAvailable) {
        update(initialLevel);
    } else {
        discoverDisplays();
        update(readPanel());
    }
}

int runApp(HINSTANCE instance, const wchar_t* cmd) {
    initializeDefaults();
    if (sameText(cmd, L"--displays")) {
        printDisplays();
        return 0;
    }
    testing = sameText(cmd, L"--test");
    // Reclaim loader scratch space before creating the windows and tray icon.
    releaseUnusedHeapPages();
    // Windows may already have loaded the input-method manager.
    if (auto ime = GetModuleHandleW(L"imm32.dll")) {
        auto disable = systemProc<decltype(&ImmDisableIME)>(ime, "ImmDisableIME");
        if (disable)
            disable(DWORD(-1));
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleton =
        CreateMutexW(nullptr, FALSE, testing ? L"Local\\BWTestWindow" : L"Local\\BrightWheelDesktop");
    if (!singleton) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(singleton);
        return 0;
    }
    WNDCLASSW wc = {};
    wc.style = CS_DBLCLKS;
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"BrightWheelNative";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    auto make = [&](DWORD ex, const wchar_t* title) {
        return CreateWindowExW(WS_EX_TOOLWINDOW | ex, wc.lpszClassName, title, WS_POPUP, 0, 0, 0, 0,
                               nullptr, nullptr, instance, nullptr);
    };
    owner = make(0, name);
    pad = make(WS_EX_NOACTIVATE | WS_EX_LAYERED, L"Brightness Input");
    meter = make(WS_EX_NOACTIVATE, L"Brightness Level");
    if (!owner || !pad || !meter || !SetLayeredWindowAttributes(pad, 0, 2, LWA_ALPHA)) return 2;
    for (int i = 0; i < 4; i++)
        icons[i] = sun(i);
    DWORD n = sizeof(step), pref = 5;
    if (!Registry().read(prefs, L"Step", RRF_RT_REG_DWORD, &pref, &n) && validStep(pref))
        step = pref;
    taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    initializeBrightness();
    int code = 0;
    if (testing) {
        code = runHardwareTest();
    } else {
        DWORD flag = 0;
        n = sizeof flag;
        flux = Registry().read(prefs, L"Flux", RRF_RT_REG_DWORD, &flag, &n) == ERROR_SUCCESS && flag == 1;
        addTray();
        schedule();
        // Set up the two common shapes after Flux. Any change in size or DPI
        // replaces the corresponding region when its window next opens.
        initLite({});
        int dpi = GetDpiForWindow(pad);
        int height = MulDiv(31, dpi, 96);
        roundWindow(meter, MulDiv(128, dpi, 96), height, height / 4);
        if (liteWindow)
            roundWindow(liteWindow, MulDiv(202, dpi, 96),
                        3 * MulDiv(8, dpi, 96) + 10 * MulDiv(23, dpi, 96), MulDiv(10, dpi, 96));
        prepareFonts();
        RECT r = {};
        area(r);
        wchar_t title[128];
        Text(title).write(name, L" | ", level, L"% | tray ", r.left, L",", r.top, L" ",
                          r.right - r.left, L"x", r.bottom - r.top);
        SetWindowTextW(owner, title);
        releaseUnusedHeapPages();
        SetTimer(owner, lcdSyncTimer, lcdSyncMs, nullptr);
        residentBudget(activeKiB);
        SetTimer(owner, idleTimer, 1500, nullptr);
        // Reuse the LCD timer for one cleanup opportunity after startup workers retire.
        unsigned startupTicks = 11;
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_TIMER && msg.hwnd == owner && msg.wParam == lcdSyncTimer && !msg.lParam) {
                // Only the owner's callback-free LCD check can bypass normal dispatch.
                if (startupTicks && --startupTicks == 0 && idleBudget && !active && !menuUp &&
                    !monitorWorker.busy())
                    K32EmptyWorkingSet(GetCurrentProcess());
                handleTimer(lcdSyncTimer);
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            // Finish the idle transition after the timer handler unwinds.
            if (trimRequested)
                finishIdle();
        }
        KillTimer(owner, lcdSyncTimer);
        notifyTray(NIM_DELETE);
    }
    releaseDisplays();
    if (liteWindow)
        DestroyWindow(liteWindow);
    labelFont.reset();
    menuFont.reset();
    DestroyWindow(pad);
    DestroyWindow(meter);
    DestroyWindow(owner);
    for (auto ic : icons)
        DestroyIcon(ic);
    CloseHandle(singleton);
    return code;
}

// Only diagnostic switches need parsing. Skip Shell32 for a lone executable path.
bool mayHaveArguments(const wchar_t* command) {
    if (*command == L'"') {
        ++command;
        while (*command && *command != L'"')
            ++command;
        return *command && command[1];
    }
    for (; *command; ++command)
        if (*command == L' ' || *command == L'\t' || *command == L'"') return true;
    return false;
}

extern "C" void entry() {
    const wchar_t* command = GetCommandLineW();
    int argc = 0;
    LPWSTR* args = nullptr;
    if (mayHaveArguments(command)) {
        ShellModule parser = {};
        auto parse = parser.get<decltype(&CommandLineToArgvW)>("CommandLineToArgvW");
        if (parse)
            args = parse(command, &argc);
        parser.close();
        if (!args)
            ExitProcess(2);
    }
    const wchar_t* option = (args && argc == 2) ? args[1] : L"";
    int rc = runApp(GetModuleHandleW(nullptr), option);
    if (args)
        LocalFree(args);
    shell.close();
    if (monitorWorker.deferExit(rc))
        ExitThread(rc);
    ExitProcess(rc);
}
