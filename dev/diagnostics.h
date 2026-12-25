// SPDX-License-Identifier: Apache-2.0
#pragma once

void printDisplays() {
    discoverDisplays(true);
    printLine(internalAvailable ? L"Built-in brightness: available"
                                : L"Built-in brightness: unavailable");
    wchar_t line[160];
    Text(line).write(L"Physical displays exposing DDC/CI brightness: ", externalCount);
    printLine(line);
    for (size_t i = 0; i < externalCount; i++) {
        const auto& display = externalDisplays[i];
        Text(line).write(L"Display ", i + 1, L": range ", display.minimum, L"..",
                         display.maximum, L", current ", display.lastValue);
        printLine(line);
    }
    releaseDisplays();
}

int runHardwareTest() {
    int orig = level;
    step = 5;
    if (orig < 0)
        return 4;
    active = true;
    int direction = orig > 94 ? -1 : 1;
    const DWORD originalRaw = displayRaw(orig);
    int expected = representableTarget(orig + direction * 5, orig);
    if (expected == orig) {
        direction = -direction;
        expected = representableTarget(clamp(orig + direction * 5, 0, 100), orig);
    }
    SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, 120 * direction), 0);
    Sleep(300);
    int after = readPanel();
    int reverse = after < 0 ? -1 : representableTarget(clamp(after - direction * 5, 0, 100), after);
    for (int i = 0; i < 4; i++)
        SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -30 * direction), 0);
    Sleep(300);
    int reversed = readPanel();
    if (!restoreDiagnosticLevel(originalRaw, orig))
        return 5;
    int restored = level;
    Scroll s;
    bool ok = s.apply(-120, 100, 5) == 0;
    ok &= s.apply(-120, 200, 0) == 0 && s.apply(-120, 500, 0) == 0;
    ok &= s.apply(-120, 699, 0) == 0 && s.apply(-120, 700, 0) == showPower;
    ok &= s.apply(-45, 900, 0) == 0 && s.apply(-45, 1150, 0) == showPower;
    ok &= s.apply(-120, 2400, 0) == 0 && s.apply(-120, 3600, 0) == 0;
    HMENU m = build(MenuPage::Sleep), m2 = build(MenuPage::More);
    ok &= GetMenuItemCount(m) == 2 && GetMenuItemID(m, 0) == 51 && GetMenuItemID(m, 1) == 50 &&
          GetMenuItemCount(m2) == 3 && GetMenuItemID(m2, 0) == 52 && GetMenuItemID(m2, 1) == 53 &&
          GetMenuItemID(m2, 2) == 50;
    DestroyMenu(m);
    DestroyMenu(m2);
    for (auto ic : icons)
        ok &= ic != nullptr;
    ok &= tier(0) == 0 && tier(1) == 1 && tier(33) == 1 && tier(34) == 2 && tier(66) == 2 &&
          tier(67) == 3 && tier(100) == 3;
    update(-1);
    ok &= level == -1;
    update(orig);
    ok &= brightnessPercent(20, 70, 120) == 50 && brightnessUnits(20, 120, 50) == 70;
    ok &= brightnessPercent(0, 0, 0) == -1 && brightnessPercent(10, 9, 20) == -1;
    ok &= brightnessPercent(1, 0xffffffff, 0xffffffff) == 100;
    ok &= brightnessUnits(1, 0xffffffff, 100) == 0xffffffff;
    ok &= brightnessUnits(5, 25, 0) == 5 && brightnessUnits(5, 25, 100) == 25;
    for (int i = 0; i < 4; i++) {
        SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, 120 * direction), 0);
        ok &= level == expected;
        SendMessageW(pad, WM_MOUSEWHEEL, MAKEWPARAM(0, -120 * direction), 0);
        // Only the hardware self-test waits for the panel to finish the pair.
        Sleep(100);
        ok &= restoreDiagnosticLevel(originalRaw, orig);
    }
    Sleep(250);
    ok &= restoreDiagnosticLevel(originalRaw, orig);
    ok &= strength(269) == 1000 && strength(270) == 1000 && strength(330) == 500 &&
          strength(360) == 250 && strength(389) == 8 && strength(390) == 0 &&
          strength(420) == -1000 && strength(540) == 0 && strength(1050) == 0 &&
          strength(1095) == 500 && strength(1140) == 1000;
    for (int i = 0; i < 1440; i++)
        ok &= (strength(i) - strength((i + 1) % 1440) >= -34 &&
               strength(i) - strength((i + 1) % 1440) <= 34);
    flux = true;
    HMENU menu = build(MenuPage::Settings);
    HMENU displays = GetSubMenu(menu, 2);
    ok &= GetMenuItemID(menu, 0) == 22 && GetMenuItemID(menu, 1) == 21 && displays &&
          GetMenuState(displays, 25, MF_BYCOMMAND) != UINT(-1);
    ok &= GetMenuItemID(menu, 10) == 20 && GetMenuItemID(menu, 11) == 23;
    ok &= (GetMenuState(menu, 23, MF_BYCOMMAND) & MF_CHECKED) != 0;
    DestroyMenu(menu);
    bool warm = setColor(1000), cool = setColor(-1000), normal = setColor(0);
    MAGCOLOREFFECT check = {};
    normal = normal && colorApi.read && colorApi.read(&check) && equalColor(check, neutral());
    wchar_t line[128];
    Text(line).write(L"warm ", warm, L" cool ", cool, L" normal ", normal);
    printLine(line);
    endColor();
    ok &= warm && cool && normal;
    ok &= after >= 0 && after == expected && reversed >= 0 && reversed == reverse && restored == orig;
    Text(line).write(L"Panel ", orig, L" -> ", after, L" -> ", restored,
                     ok ? L"; gesture timing, icons and power menu OK" : L"; self-test failed");
    printLine(line);
    return ok ? 0 : 5;
}
