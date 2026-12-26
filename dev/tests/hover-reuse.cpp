// SPDX-License-Identifier: Apache-2.0
// This executable uses only its own hidden desktop. It never asks the LCD to change.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <initializer_list>
static POINT cursor;
static BOOL WINAPI localPoint(POINT* out) { *out = cursor; return TRUE; }
#define GetCursorPos localPoint
#include "../BrightWheel.cpp"
#undef GetCursorPos

static void testCoverage() {
    unsigned covered = 0, hidden = 0;
    for (int dpi : {96, 120, 144, 168, 192, 216, 240, 288, 384}) {
        auto u = [=](int n) { return MulDiv(n, dpi, 96); };
        for (int size : {130, 202, 264}) {
            int w = u(size), h = u(8) + 2 * u(23), diameter = u(10), radius = (diameter + 1) / 2;
            HRGN region = CreateRoundRectRgn(0, 0, w + 1, h + 1, diameter, diameter);
            assert(region);
            for (int dx = -2; dx <= radius + 2; ++dx) {
                for (int dy = -2; dy <= radius + 2; ++dy) {
                    RECT label{dx, dy, w - dx, h - dy};
                    if (!coversLabel(label, 0, 0, w, h, radius)) {
                        ++hidden;
                        continue;
                    }
                    for (LONG x : {label.left, label.right - 1})
                        for (LONG y : {label.top, label.bottom - 1})
                            assert(PtInRegion(region, x, y));
                    ++covered;
                }
            }
            DeleteObject(region);
        }
    }
    assert(covered && hidden);
    printf("PASS: %u covered and %u clipped rectangles across 9 DPI scales\n", covered, hidden);
}

static HWND expected;
static bool keep, wheel, observed;
static void CALLBACK inspect(HWND h, UINT, UINT_PTR timer, DWORD) {
    KillTimer(h, timer);
    assert(liteActive && liteActive->h == expected && IsWindowVisible(expected));
    assert(bool(IsWindowVisible(meter)) == keep && IsWindowVisible(pad));
    observed = true;
    if (wheel)
        PostMessageW(expected, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0);
    else
        PostMessageW(expected, WM_KEYDOWN, VK_ESCAPE, 0);
}
static void check(MenuPage page, bool fits, bool scroll) {
    RECT anchor{475, 520, 515, 560};
    cursor = {490, 540};
    session = {};
    session.powerPage = page != MenuPage::Settings;
    expected = session.powerPage && powerWindow ? powerWindow : liteWindow;
    keep = fits;
    wheel = scroll;
    observed = false;
    showInput(anchor);
    assert(SetWindowPos(meter, HWND_TOPMOST, fits ? 465 : 20, 490, 60, 20,
                        SWP_NOACTIVATE | SWP_SHOWWINDOW));
    menuUp = true;
    assert(SetTimer(owner, 78, 120, inspect));
    int result = liteTrack(anchor, page);
    menuUp = false;
    assert(!result && observed && !liteActive && !rowArena.used);
    assert(!IsWindowVisible(expected) && GetCapture() != expected);
    assert(bool(IsWindowVisible(meter)) == (scroll && fits));
    assert(bool(IsWindowVisible(pad)) == scroll);
    assert(session.wheel == (scroll ? 120 : 0));
    leave();
    assert(!IsWindowVisible(meter) && !IsWindowVisible(pad));
}
// Simulate the interval between the menu covering the meter and a wheel
// event uncovering it. Keep the panel on the in-memory, positive-level path.
static void checkMeterReuse() {
    const RECT anchor{475, 520, 515, 560};
    cursor = {490, 540};
    internalAvailable = true;
    level = 55;
    hover(&anchor);
    assert(active && IsWindowVisible(meter));
    RedrawWindow(meter, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    assert(paintedLevel == 55);
    leave(true);
    hover(&anchor);
    assert(active && !GetUpdateRect(meter, nullptr, FALSE));
    leave(true);
    update(60);
    hover(&anchor);
    assert(active && GetUpdateRect(meter, nullptr, FALSE));
    UpdateWindow(meter);
    assert(paintedLevel == 60);
    leave();
    internalAvailable = false;
    puts("PASS: skip unchanged label on wheel dismissal and redraw a stale meter");
}
int main() {
    testCoverage();
    HDESK desktop = CreateDesktopW(L"BrightWheelCoverQA", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    assert(desktop && SetThreadDesktop(desktop));
    initializeDefaults();
    testing = true;
    WNDCLASSW wc = {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"BrightWheelCoverTest";
    wc.lpfnWndProc = proc;
    assert(RegisterClassW(&wc));
    auto make = [&](DWORD ex) {
        return CreateWindowExW(ex | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP,
                               0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
    };
    owner = make(0);
    pad = make(WS_EX_NOACTIVATE);
    meter = make(WS_EX_NOACTIVATE);
    initLite({});
    assert(owner && meter && pad && liteWindow && powerWindow);
    checkMeterReuse();
    for (auto page : {MenuPage::Settings, MenuPage::Sleep, MenuPage::More}) {
        check(page, true, true);
        check(page, false, true);
        check(page, true, false);
    }
    DestroyWindow(powerWindow);
    powerWindow = nullptr;
    check(MenuPage::Sleep, true, true);
    check(MenuPage::Settings, true, false);
    DestroyWindow(liteWindow);
    DestroyWindow(meter);
    DestroyWindow(pad);
    DestroyWindow(owner);
    puts("PASS: retained label, off-edge fallback, both menu windows, Escape, wheel and single-window fallback");
}
