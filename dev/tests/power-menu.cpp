// SPDX-License-Identifier: Apache-2.0
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <cstdio>
static POINT pointer;
static BOOL WINAPI testCursor(POINT* p) {
    *p = pointer;
    return TRUE;
}
#define GetCursorPos testCursor
#include "../BrightWheel.cpp"
#undef GetCursorPos

enum Action { moveAway, wheel, rightClick, iconHover };
struct Case {
    const char* name;
    MenuPage page;
    Action action;
    unsigned minMs, maxMs;
    UINT message = WM_MOUSEWHEEL;
    int delta = 30;
};
static const Case cases[] = {
    {"Sleep hover back to icon", MenuPage::Sleep, iconHover, 10400, 12800},
    {"Sleep pointer departure", MenuPage::Sleep, moveAway, 5200, 6900},
    {"More pointer departure", MenuPage::More, moveAway, 5200, 6900},
    {"Settings down", MenuPage::Settings, wheel, 200, 1300, WM_MOUSEWHEEL, -30},
    {"Sleep down", MenuPage::Sleep, wheel, 200, 1300, WM_MOUSEWHEEL, -30},
    {"Sleep up", MenuPage::Sleep, wheel, 200, 1300},
    {"Sleep horizontal", MenuPage::Sleep, wheel, 200, 1300, WM_MOUSEHWHEEL},
    {"More pinch out", MenuPage::More, wheel, 200, 1300, WM_MOUSEWHEEL, -12},
    {"More pinch in", MenuPage::More, wheel, 200, 1300, WM_MOUSEWHEEL, 12},
    {"Sleep right-click", MenuPage::Sleep, rightClick, 200, 1400},
};
static const Case* current;
static ULONGLONG opened;
static void CALLBACK inject(HWND h, UINT, UINT_PTR timer, DWORD) {
    HWND menu = nullptr;
    DWORD pid = 0;
    while ((menu = FindWindowExW(nullptr, menu, L"#32768", nullptr))) {
        GetWindowThreadProcessId(menu, &pid);
        if (pid == GetCurrentProcessId())
            break;
    }
    if (liteActive)
        menu = liteActive->h;
    if (!menu)
        return;
    switch (current->action) {
    case iconHover: {
        if (GetTickCount64() - opened < 5400) {
            RECT row = {};
            if (liteActive)
                GetWindowRect(menu, &row);
            else
                GetMenuItemRect(nullptr, session.native, 0, &row);
            pointer = {(row.left + row.right) / 2, (row.top + row.bottom) / 2};
            return;
        }
        pointer = {(session.anchor.left + session.anchor.right) / 2, (session.anchor.top + session.anchor.bottom) / 2};
        if (GetTickCount64() - opened < 10500)
            return;
        PostMessageW(menu, WM_KEYDOWN, VK_ESCAPE, 0);
        break;
    }
    case moveAway:
        pointer = {-20000, -20000};
        break;
    case wheel:
        PostMessageW(menu, current->message, MAKEWPARAM(current->page == MenuPage::More ? MK_CONTROL : 0, current->delta), 0);
        break;
    case rightClick:
        PostMessageW(menu, WM_RBUTTONDOWN, MK_RBUTTON, 0);
        PostMessageW(menu, WM_RBUTTONUP, 0, 0);
        break;
    }
    KillTimer(h, timer);
}
bool gestures() {
    Scroll s;
    s.dismissed = true;
    s.last = 100;
    if (s.apply(-120, 200, 0) || s.apply(-120, 600, 0) || s.apply(-120, 900, 0) ||
        s.apply(-120, 1500, 0) || s.apply(-120, 1800, 0) || s.apply(-120, 2000, 0) != showPower)
        return false;
    s = {};
    // Time and travel must both qualify, and the step to zero does not count.
    if (s.apply(-120, 100, 5) || s.apply(-45, 200, 0) || s.apply(-44, 450, 0) ||
        s.apply(-1, 451, 0) != showPower)
        return false;
    if (s.apply(-120, 600, 0, true) || s.apply(-120, 849, 0, true) ||
        s.apply(-120, 850, 0, true) != showPower)
        return false;
    if (s.apply(-120, 900, 0) || s.apply(-120, 1150, 0) || s.apply(-120, 1399, 0) ||
        s.apply(-120, 1400, 0) != showPower)
        return false;
    // A pause and a reversal each cancel the partial gesture.
    return !s.apply(-60, 1500, 0) && !s.apply(-60, 2000, 0) && !s.apply(30, 2100, 0) &&
           !s.apply(-60, 2300, 0) && s.apply(-30, 2550, 0) == showPower;
}
bool hoverTimers() {
    RECT icon = {100, 100, 130, 130};
    POINT away = {0, 0};
    for (MenuPage page : {MenuPage::Settings, MenuPage::Sleep, MenuPage::More}) {
        session.powerPage = page != MenuPage::Settings;
        session.outsideSince = 0;
        constexpr ULONGLONG limit = 5000;
        if (menuExpired(away, icon, false, 100) || menuExpired({115, 98}, icon, false, 100 + limit) ||
            menuExpired(away, icon, true, 30000) || menuExpired(away, icon, false, 40000) ||
            menuExpired(away, icon, false, 40000 + limit - 1) ||
            !menuExpired(away, icon, false, 40000 + limit))
            return false;
    }
    session.outsideSince = 0;
    return true;
}
// Exercise the menu loop on a private desktop without changing power or brightness.
int main() {
    HDESK desktop =
        CreateDesktopW(L"BrightWheelArenaPowerCheck", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop || !SetThreadDesktop(desktop))
        return 4;
    initializeDefaults();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    testing = true;
    if (!gestures() || !hoverTimers())
        return 13;
    puts("PASS: touchpad, fractional and mouse gestures, hover gap and grace periods");
    displaysKnown = true;
    WNDCLASSW wc = {};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"BrightWheelDismissQA";
    if (!RegisterClassW(&wc))
        return 1;
    owner = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Dismiss test", WS_POPUP, 0, 0, 1, 1,
                            nullptr, nullptr, wc.hInstance, nullptr);
    if (!owner)
        return 1;
    // Verify the power pages do not inherit the display picker shortcut.
    if (!prepareChoices(MenuPage::Sleep) || rowArena.used != 2 || rowArena.slots[0].id != MenuId::more ||
        rowArena.slots[1].id != MenuId::sleep)
        return 8;
    if (!prepareChoices(MenuPage::More) || rowArena.used != 3 || rowArena.slots[0].id != MenuId::restart ||
        rowArena.slots[1].id != MenuId::shutDown || rowArena.slots[2].id != MenuId::sleep)
        return 9;
    session.powerPage = true;
    LitePopup probe = {};
    probe.hot = 2;
    probe.key(VK_RIGHT);
    if (probe.done || probe.result)
        return 10;
    probe.key(VK_RETURN);
    if (!probe.done || probe.result != 50)
        return 11;
    rowArena.reset();
    session.powerPage = false;
    session.keyboard = false;
    HMENU settingsMenu = build(MenuPage::Settings);
    wchar_t label[40] = {};
    GetMenuStringW(settingsMenu, 22, label, 40, MF_BYCOMMAND);
    DestroyMenu(settingsMenu);
    if (!sameText(label, L"Turn OFF BrightWheel"))
        return 2;
    for (const auto& c : cases) {
        pointer = {GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
        current = &c;
        opened = GetTickCount64();
        if (!SetTimer(owner, 77, 300, inject) ||
            !SetTimer(owner, 78, c.maxMs + 100, [](HWND, UINT, UINT_PTR, DWORD) {
                if (liteActive)
                    liteActive->done = true;
                else
                    EndMenu();
            }))
            return 12;
        popup(c.page);
        auto elapsed = GetTickCount64() - opened;
        KillTimer(owner, 77);
        KillTimer(owner, 78);
        printf("%s: %llu ms\n", c.name, elapsed);
        fflush(stdout);
        if (elapsed < c.minMs || elapsed > c.maxMs || session.native || menuUp || liteActive ||
            rowArena.used)
            return 3;
    }
    if (liteWindow)
        DestroyWindow(liteWindow);
    if (powerWindow) DestroyWindow(powerWindow);
    DestroyWindow(owner);
    puts("PASS: shared scroll dismissal, timeout and More");
}
