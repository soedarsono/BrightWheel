// SPDX-License-Identifier: Apache-2.0
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <cstdio>
POINT cursor = {500, 570};
static BOOL WINAPI localPoint(POINT* p) {
    *p = cursor;
    return TRUE;
}
#define GetCursorPos localPoint
#include "../BrightWheel.cpp"
#undef GetCursorPos
int trial = 0, phase = 0;
bool ok = true;
static void CALLBACK test(HWND, UINT, UINT_PTR, DWORD) {
    auto p = liteActive;
    if (!p)
        return;
    auto h = p->h;
    auto key = [&](int vk) { SendMessageW(h, WM_KEYDOWN, vk, 0); };
    switch (trial) {
    case 0:
        key(VK_HOME);
        key(VK_DOWN);
        key(VK_DOWN);
        key(VK_RIGHT);
        ok &= p->picker;
        key(VK_DOWN);
        key(VK_RETURN);
        break;
    case 1:
        key(VK_END);
        key(VK_RETURN);
        break;
    case 2:
        key(VK_ESCAPE);
        break;
    case 3:
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -120), 0);
        break;
    case 4:
        SendMessageW(h, WM_RBUTTONUP, 0, 0);
        break;
    case 5:
        if (!phase++) {
            cursor = {0, 0};
            break;
        }
        if (phase >= 5)
            cursor = {500, 570};
        if (phase == 55)
            key(VK_ESCAPE);
        break;
    case 6:
        if (phase++ == 0)
            cursor = {0, 0};
        break;
    case 7:
        if (phase++ > 52)
            key(VK_ESCAPE);
        break;
    case 8: {
        int y = p->units(4) + p->rowHeight(0) + p->rowHeight(1) / 2;
        LPARAM pt = MAKELPARAM(50, y);
        SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, pt);
        SendMessageW(h, WM_LBUTTONUP, 0, pt);
        break;
    }
    case 10:
        ok &= IsWindowVisible(pad) && WindowFromPoint(cursor) == pad;
        SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, -30), 0);
        ok &= session.wheel == -30;
        break;
    case 11:
        SendMessageW(owner, WM_POINTERWHEEL, MAKEWPARAM(1, 24), 0);
        ok &= session.wheel == 24;
        break;
    case 12:
        cursor = {500, 520};
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0);
        ok &= !session.wheel;
        break;
    case 13:
        SendMessageW(h, WM_POINTERHWHEEL, MAKEWPARAM(1, 30), 0);
        ok &= !session.wheel;
        break;
    case 9:
        key(VK_HOME);
        key(VK_DOWN);
        key(VK_DOWN);
        key(VK_RIGHT);
        key(VK_LEFT);
        ok &= !p->picker && p->hot == 2;
        key(VK_ESCAPE);
        break;
    }
    if (!p->done && trial != 5 && trial != 6 && trial != 7) {
        p->done = true;
        ok = false;
    }
    if (phase > 70) {
        p->done = true;
        ok = false;
    }
}
int main() {
    auto desktop =
        CreateDesktopW(L"BrightWheelMenuTestPrivate", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop || !SetThreadDesktop(desktop))
        return 5;
    initializeDefaults();
    testing = true;
    displaysKnown = internalAvailable = flux = true;
    WNDCLASSW wc = {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"BrightWheelCustomTest";
    wc.lpfnWndProc = proc;
    RegisterClassW(&wc);
    owner = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Menu test", WS_POPUP, 0, 0, 0, 0,
                            nullptr, nullptr, wc.hInstance, nullptr);
    if (!owner)
        return 2;
    pad = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Input", WS_POPUP,
                          0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
    if (!pad)
        return 4;
    // The native fallback and custom menu share one command list.
    for (MenuPage page : {MenuPage::Settings, MenuPage::Sleep, MenuPage::More}) {
        HMENU native = build(page);
        if (!native || rowArena.used || !prepareChoices(page))
            return 10;
        if (GetMenuItemCount(native) != int(rowArena.used))
            return 11;
        if (page == MenuPage::Settings) {
            HMENU picker = GetSubMenu(native, 2);
            if (GetMenuItemID(native, 0) != MenuId::exit || GetMenuItemID(native, 1) != MenuId::displaySettings ||
                !picker || GetMenuState(picker, MenuId::rescan, MF_BYCOMMAND) == UINT(-1) ||
                GetMenuItemID(native, 10) != MenuId::startup || GetMenuItemID(native, 11) != MenuId::flux ||
                !(GetMenuState(native, MenuId::flux, MF_BYCOMMAND) & MF_CHECKED))
                return 20;
        }
        for (size_t i = 0; i < rowArena.used; ++i) {
            const Choice& row = rowArena.slots[i];
            UINT flags = GetMenuState(native, int(i), MF_BYPOSITION);
            if (row.id == MenuId::displayPicker) {
                if (!GetSubMenu(native, int(i)))
                    return 12;
            } else if (!(row.state & MF_SEPARATOR) && GetMenuItemID(native, int(i)) != row.id) {
                return 13;
            }
            // Windows marks separators disabled even when only MF_SEPARATOR was supplied.
            const UINT mask =
                (row.state & MF_SEPARATOR) ? MF_SEPARATOR : MF_SEPARATOR | MF_CHECKED | MF_GRAYED;
            if (flags == UINT(-1) || ((flags ^ row.state) & mask))
                return 14;
        }
        rowArena.reset();
        DestroyMenu(native);
    }
    // All pages have been warmed above. Repeatedly create and destroy the
    // nested native menus, including the display picker owned by Settings.
    const auto process = GetCurrentProcess();
    const DWORD users = GetGuiResources(process, GR_USEROBJECTS);
    const DWORD graphics = GetGuiResources(process, GR_GDIOBJECTS);
    for (int i = 0; i < 500; ++i) {
        for (MenuPage page : {MenuPage::Settings, MenuPage::Sleep, MenuPage::More}) {
            HMENU menu = build(page);
            if (!menu || !DestroyMenu(menu) || rowArena.used) return 21;
        }
    }
    if (GetGuiResources(process, GR_USEROBJECTS) != users ||
        GetGuiResources(process, GR_GDIOBJECTS) != graphics) return 22;
    puts("PASS: 1,500 native menu lifetimes with stable USER and GDI counts");
    puts("PASS: shared settings, sleep and power rows match the native fallback");
    session.native = nullptr;
    int expect[] = {24, 23, 0, 0, 0, 0, 0, 0, 21, 0, 0, 0, 0, 0};
    for (trial = 0; trial < int(sizeof(expect) / sizeof(*expect)); ++trial) {
        cursor = {500, 570};
        phase = session.wheel = 0;
        session.keyboard = trial == 7;
        if (session.keyboard)
            cursor = {0, 0};
        session.keyboardAt = cursor;
        session.outsideSince = 0;
        auto start = GetTickCount64();
        SetTimer(owner, 79, 100, test);
        int result = liteTrack({485, 550, 515, 590});
        KillTimer(owner, 79);
        if (liteActive || rowArena.used || IsWindowVisible(liteWindow) || IsWindowVisible(pad) ||
            GetCapture() == liteWindow || GetFocus() == liteWindow || GetForegroundWindow() == liteWindow ||
            (powerWindow && (GetFocus() == powerWindow || GetForegroundWindow() == powerWindow)))
            return 7;
        auto duration = GetTickCount64() - start;
        printf("%d -> %d (%llu ms)\n", trial, result, duration);
        fflush(stdout);
        if (!ok || result != expect[trial] || (trial == 5 && duration < 5100) ||
            (trial == 6 && duration < 5000) || (trial == 7 && duration < 5100))
            return 3;
    }
    // Releasing the second click must leave the power menu waiting for a choice.
    cursor = {500, 570};
    level = 68;
    for (int tray = 0; tray < 2; ++tray) {
        ok = false;
        if (!SetTimer(owner, 79, 100, [](HWND h, UINT, UINT_PTR id, DWORD) {
                KillTimer(h, id);
                if (!liteActive) {
                    EndMenu();
                    return;
                }
                SendMessageW(liteActive->h, WM_LBUTTONUP, 0, 0);
                ok = session.powerPage && !liteActive->done && rowArena.used == 2;
                PostMessageW(liteActive->h, WM_KEYDOWN, VK_ESCAPE, 0);
            }))
            return 15;
        if (!tray)
            SendMessageW(pad, WM_LBUTTONDBLCLK, MK_LBUTTON, 0);
        else
            SendMessageW(owner, trayMsg, 0, MAKELPARAM(WM_LBUTTONDBLCLK, 1));
        if (!ok || level != 68 || menuUp || liteActive || IsWindowVisible(pad))
            return 16;
    }
    puts("PASS: double-click opens Sleep and More at 68% from both input paths");
    DestroyWindow(pad);
    DestroyWindow(liteWindow);
    if (powerWindow) DestroyWindow(powerWindow);
    DestroyWindow(owner);
    puts("PASS: display picker, selection, Escape, wheel, right-click, icon re-entry, timeout, keyboard, "
         "pointer and back");
}
