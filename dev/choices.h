// SPDX-License-Identifier: Apache-2.0
#pragma once
// UI thread only. Share literal labels and the live display inventory. Rewind
// rows together on close. Display names are borrowed only during a single paint.
struct Choice {
    const wchar_t* label;
    UINT id, state;
};
// A page selects the rows to draw. A command identifies the row that was chosen.
enum class MenuPage { Settings, Sleep, More };
namespace MenuId {
enum : int {
    startup = 20, displaySettings, exit, flux, builtIn, rescan, displayPicker,
    sleep = 50, more, restart, shutDown
};
}
constexpr int rowCount = 12;
Arena<Choice, rowCount> rowArena;
const wchar_t* fluxLabel() {
    if (!flux) return L"Flux mode";
    if (paused) return L"Flux mode (paused)";
    const int k = strength(minuteNow());
    if (k > 0) return L"Flux mode (warm)";
    if (k < 0) return L"Flux mode (cool)";
    return L"Flux mode (daylight)";
}
bool prepareChoices(MenuPage page = MenuPage::Settings) {
    rowArena.reset();
    bool complete = true;
    auto add = [&](const wchar_t* label, UINT id, UINT state = 0) {
        if (auto slot = rowArena.take())
            *slot = {label, id, state};
        else
            complete = false;
    };
    if (page != MenuPage::Settings) {
        if (page == MenuPage::Sleep)
            add(L"More\x2026", MenuId::more);
        else {
            add(L"Restart\x2026", MenuId::restart);
            add(L"Shut down\x2026", MenuId::shutDown);
        }
        add(L"Sleep", MenuId::sleep);
        return complete;
    }
    add(L"Turn OFF BrightWheel", MenuId::exit);
    add(L"Display settings", MenuId::displaySettings);
    add(L"Brightness display", MenuId::displayPicker);
    add(nullptr, 0, MF_SEPARATOR);
    add(L"Screen brightness", 0, MF_GRAYED);
    // Store the labels inline. A table of pointers needs another relocation page.
    struct Preset {
        int id;
        wchar_t label[13];
    };
    static constexpr Preset steps[] = {
        {1, L"1% per step"}, {2, L"2% per step"}, {5, L"5% per step"}, {10, L"10% per step"}};
    for (const auto& item : steps)
        add(item.label, item.id, step == item.id ? MF_CHECKED : 0);
    add(nullptr, 0, MF_SEPARATOR);
    add(L"Start with Windows", MenuId::startup, starts() ? MF_CHECKED : 0);
    add(fluxLabel(), MenuId::flux, flux ? MF_CHECKED : 0);
    return complete;
}
int displayChoiceCount() {
    return 2 + int(internalAvailable) + int(externalCount); // Back, screens, rescan.
}
Choice displayChoice(int row) {
    if (row == 0) return {L"<   Back", 0, 0};
    --row;
    if (internalAvailable) {
        if (!row)
            return {L"Built-in screen", MenuId::builtIn, usingInternalPanel() ? UINT(MF_CHECKED) : 0u};
        --row;
    }
    if (unsigned(row) < externalCount)
        return {externalDisplays[row].label, firstExternal + unsigned(row),
                row == selectedExternal ? UINT(MF_CHECKED) : 0u};
    if (discoveryPending) return {L"Detecting displays\x2026", 0, MF_GRAYED};
    return {L"Detect displays again", MenuId::rescan, 0};
}
