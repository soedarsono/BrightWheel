// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "choices.h"
void power(int item) {
    if (testing)
        return;
    if (item == MenuId::sleep) {
        auto lib = LoadLibraryExW(L"PowrProf.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto suspend = lib ? systemProc<decltype(&SetSuspendState)>(lib, "SetSuspendState") : nullptr;
        bool slept = suspend && suspend(FALSE, FALSE, FALSE);
        if (lib)
            FreeLibrary(lib);
        if (!slept)
            MessageBoxW(owner, L"Sleep is unavailable.", name, MB_OK);
    } else if (item == MenuId::restart || item == MenuId::shutDown) {
        bool restart = item == MenuId::restart;
        if (MessageBoxW(owner,
                        restart ? L"Restart this PC now? Save your work first."
                                : L"Shut down this PC now? Save your work first.",
                        name, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES)
            return;
        wchar_t file[MAX_PATH] = {};
        UINT count = GetSystemDirectoryW(file, MAX_PATH);
        if (!count || count + _countof(L"\\shutdown.exe") > MAX_PATH)
            return;
        lstrcatW(file, L"\\shutdown.exe");
        launchItem(owner, file, restart ? L"/r /t 0" : L"/s /t 0", SW_HIDE);
    }
}
#include "menu-paint.h"
void fillDisplays(HMENU displays) {
    while (GetMenuItemCount(displays) > 0) {
        if (!DeleteMenu(displays, 0, MF_BYPOSITION))
            return;
    }
    for (int i = 1; i < displayChoiceCount(); ++i) {
        Choice row = displayChoice(i);
        AppendMenuW(displays, MF_STRING | row.state, row.id, row.label);
    }
}
HMENU build(MenuPage page, HMENU* displayMenu = nullptr) {
    // The fallback owns the row storage only while copying it to Win32.
    struct ResetRows {
        ~ResetRows() { rowArena.reset(); }
    } reset;
    if (!prepareChoices(page))
        return nullptr;
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    HMENU picker = nullptr;
    for (size_t i = 0; i < rowArena.used; ++i) {
        const auto& row = rowArena.slots[i];
        HMENU child = nullptr;
        if (row.id == MenuId::displayPicker) {
            child = CreatePopupMenu();
            if (!child) {
                DestroyMenu(menu);
                return nullptr;
            }
            fillDisplays(child);
            picker = child;
        }
        const UINT flags = row.state | (child ? MF_POPUP : MF_STRING);
        const UINT_PTR id = child ? reinterpret_cast<UINT_PTR>(child) : row.id;
        if (!AppendMenuW(menu, flags, id, row.label)) {
            if (child)
                DestroyMenu(child);
            DestroyMenu(menu);
            return nullptr;
        }
    }
    if (displayMenu)
        *displayMenu = picker;
    return menu;
}
// TrackPopupMenuEx runs a nested message loop. Watch its input only while open.
HMENU trackedMenu = nullptr, trackedDisplayMenu = nullptr;
RECT trayBounds = {};
bool keyboardMenu = false;
POINT keyboardPointer = {};
void liteRefresh();
void displayListChanged() {
    liteRefresh();
    if (trackedDisplayMenu)
        fillDisplays(trackedDisplayMenu);
}
bool powerPage = false;
ULONGLONG outsideSince = 0, nextAnchorCheck = 0;
int resumeWheel = 0;
bool overMenu(POINT p);
// Start a fresh grace period on each departure. The icon and its gap to
// the menu count as hover, including when moving back from the More page.
bool menuExpired(POINT p, RECT icon, bool overPopup, ULONGLONG now) {
    // Explorer can move the icon while either menu is open. Release the
    // transparent input window if its saved rectangle belongs to a new icon.
    if (nextAnchorCheck && now >= nextAnchorCheck) {
        RECT current;
        nextAnchorCheck = now + 1000;
        if (!area(current) || !EqualRect(&icon, &current))
            return true;
    }
    if (keyboardMenu) {
        if (keyboardPointer.x == p.x && keyboardPointer.y == p.y)
            return false;
        keyboardMenu = false;
    }
    InflateRect(&icon, 5, 5);
    if (overPopup || PtInRect(&icon, p)) {
        outsideSince = 0;
        return false;
    }
    if (!outsideSince)
        outsideSince = now;
    return now - outsideSince >= 5000;
}
UINT wheelMessage(UINT msg, LPARAM lp) {
    if (msg == WM_GESTURE) {
        GESTUREINFO info = {sizeof(info)};
        auto handle = reinterpret_cast<HGESTUREINFO>(lp);
        if (GetGestureInfo(handle, &info) && (info.dwID == GID_ZOOM || info.dwID == GID_PAN)) {
            CloseGestureInfoHandle(handle);
            return WM_MOUSEHWHEEL; // Dismiss without generating a brightness step.
        }
    }
    if (msg == WM_POINTERWHEEL)
        return WM_MOUSEWHEEL;
    if (msg == WM_POINTERHWHEEL)
        return WM_MOUSEHWHEEL;
    return msg;
}
LRESULT CALLBACK trayWheel(int code, WPARAM msg, LPARAM data) {
    if (code == HC_ACTION && trackedMenu && (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL)) {
        const auto& mouse = *reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
        bool onMenu = overMenu(mouse.pt);
        bool onIcon = PtInRect(&trayBounds, mouse.pt) && !onMenu;
        if (onIcon || onMenu) {
            int delta = static_cast<short>(HIWORD(mouse.mouseData));
            if (onIcon && msg == WM_MOUSEWHEEL)
                resumeWheel = delta;
            EndMenu();
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, msg, data);
}
bool overMenu(POINT p) {
    HWND h = WindowFromPoint(p);
    if (!h || GetWindowThreadProcessId(h, nullptr) != GetCurrentThreadId())
        return false;
    wchar_t cls[16] = {};
    GetClassNameW(h, cls, 16);
    return sameText(cls, L"#32768"); // Includes the open display-picker submenu.
}
void CALLBACK checkMenu(HWND, UINT, UINT_PTR, DWORD) {
    if (!trackedMenu)
        return;
    POINT p = {};
    if (!GetCursorPos(&p) || menuExpired(p, trayBounds, overMenu(p), GetTickCount64()))
        EndMenu();
}
LRESULT CALLBACK filterMenuInput(int code, WPARAM wp, LPARAM lp) {
    if (code == MSGF_MENU && trackedMenu) {
        auto& msg = *reinterpret_cast<MSG*>(lp);
        if (msg.message == WM_RBUTTONDOWN)
            return 1;
        const UINT event = wheelMessage(msg.message, msg.lParam);
        if (event == WM_RBUTTONUP || event == WM_MOUSEWHEEL || event == WM_MOUSEHWHEEL) {
            int delta = GET_WHEEL_DELTA_WPARAM(msg.wParam);
            POINT p = {};
            if (event == WM_MOUSEWHEEL && GetCursorPos(&p) &&
                PtInRect(&trayBounds, p) && !overMenu(p))
                resumeWheel = delta;
            EndMenu();
            return 1;
        }
        if (msg.message == WM_KEYDOWN) {
            outsideSince = 0;
            keyboardMenu = GetCursorPos(&keyboardPointer) != FALSE;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
#include "lite-window.h"
int trackNativeMenu(RECT anchor, MenuPage page) {
    SetForegroundWindow(owner);
    HMENU menu = build(page, &trackedDisplayMenu);
    if (!menu)
        return 0;
    trackedMenu = menu;
    constexpr UINT menuWatchTimer = 7;
    auto timer = SetTimer(owner, menuWatchTimer, 100, checkMenu);
    HHOOK filter = SetWindowsHookExW(WH_MSGFILTER, filterMenuInput, nullptr, GetCurrentThreadId());
    HHOOK wheel = SetWindowsHookExW(WH_MOUSE_LL, trayWheel, GetModuleHandleW(nullptr), 0);
    int item = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_CENTERALIGN | TPM_BOTTOMALIGN,
                                (anchor.left + anchor.right) / 2, anchor.top - 2, owner, nullptr);
    trackedMenu = trackedDisplayMenu = nullptr;
    if (timer)
        KillTimer(owner, timer);
    if (wheel)
        UnhookWindowsHookEx(wheel);
    if (filter)
        UnhookWindowsHookEx(filter);
    DestroyMenu(menu);
    return item;
}

void executeMenuCommand(int item) {
    switch (item) {
    case 0:
        if (keyboardMenu && added)
            notifyTray(NIM_SETFOCUS);
        break;
    case MenuId::flux:
        toggleFlux();
        break;
    case MenuId::startup:
        toggleStartup();
        break;
    case MenuId::displaySettings:
        openDisplaySettings();
        break;
    case MenuId::exit:
        PostMessageW(owner, WM_CLOSE, 0, 0);
        break;
    case MenuId::rescan:
        discoverDisplays();
        break;
    case MenuId::sleep:
    case MenuId::restart:
    case MenuId::shutDown:
        power(item);
        break;
    default:
        if (validStep(item)) {
            DWORD value = DWORD(item);
            if (Registry().write(prefs, L"Step", REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS)
                step = item;
            else
                MessageBoxW(owner, L"Could not save the brightness step.", name, MB_OK);
        } else if (item == MenuId::builtIn ||
                   (item >= int(firstExternal) && size_t(item - firstExternal) < externalCount)) {
            selectDisplay(item == MenuId::builtIn ? -1 : int(item - firstExternal));
            update(readPanel());
        }
    }
}

void popup(MenuPage page, bool keyboard = false) {
    if (menuUp)
        return;
    resumeWork();
    RECT r = {};
    const bool anchored = area(r);
    if (!anchored) {
        POINT p = {};
        if (!GetCursorPos(&p))
            return;
        r = {p.x, p.y, p.x + 1, p.y + 1};
    }
    menuUp = true;
    leave();
    for (;;) {
        resumeWheel = 0;
        outsideSince = 0;
        trayBounds = r;
        nextAnchorCheck = anchored ? GetTickCount64() + 1000 : 0;
        keyboardMenu = keyboard && GetCursorPos(&keyboardPointer);
        powerPage = page != MenuPage::Settings;
        int item = liteTrack(r, page);
        if (item < 0)
            item = trackNativeMenu(r, page);
        if (item == MenuId::more) {
            page = MenuPage::More;
            continue;
        }
        executeMenuCommand(item);
        break;
    }
    PostMessageW(owner, WM_NULL, 0, 0);
    menuUp = false;
    nextAnchorCheck = 0;
    idleLater();
    if (resumeWheel) {
        int delta = resumeWheel;
        resumeWheel = 0;
        hover();
        if (active) {
            if (delta < 0 && level == 0) {
                scroll.dismissed = true;
                scroll.last = GetTickCount64();
            }
            SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), 0);
        }
    }
}
