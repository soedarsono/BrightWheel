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
    if (orig < 0) return 4;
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
    if (!restoreDiagnosticLevel(originalRaw, orig)) return 5;
    int restored = level;
    bool ok = true;
    for (auto ic : icons)
        ok &= ic != nullptr;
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
    flux = true;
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
                     ok ? L"; icons and color OK" : L"; self-test failed");
    printLine(line);
    return ok ? 0 : 5;
}
