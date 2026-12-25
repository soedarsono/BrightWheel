// SPDX-License-Identifier: Apache-2.0
#pragma once
// UI thread only. Share literal labels and the live display inventory. Rewind
// rows together on close. Display names are borrowed only during a single paint.
struct Choice {
    const wchar_t* label;
    UINT id, state;
};
constexpr UINT openList = 26;
constexpr int rowCount = 12;
Arena<Choice, rowCount> rowArena;
bool prepareChoices(int page = 0) {
    rowArena.reset();
    auto add = [](const wchar_t* label, UINT id, UINT state = 0) {
        if (auto slot = rowArena.take())
            *slot = {label, id, state};
    };
    if (page) {
        if (page == 1)
            add(L"More\x2026", 51);
        else {
            add(L"Restart\x2026", 52);
            add(L"Shut down\x2026", 53);
        }
        add(L"Sleep", 50);
        return rowArena.used == (page == 1 ? 2u : 3u);
    }
    add(L"Turn OFF BrightWheel", 22);
    add(L"Display settings", 21);
    add(L"Brightness display", openList);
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
    add(L"Start with Windows", 20, starts() ? MF_CHECKED : 0);
    int k = strength(minuteNow());
    add(!flux    ? L"Flux mode"
        : paused ? L"Flux mode (paused)"
        : k > 0  ? L"Flux mode (warm)"
        : k < 0  ? L"Flux mode (cool)"
                 : L"Flux mode (daylight)",
        23, flux ? MF_CHECKED : 0);
    return rowArena.used == rowCount;
}
Choice displayChoice(int row) {
    if (row == 0)
        return {L"<   Back", 0, 0};
    --row;
    if (internalAvailable) {
        if (!row)
            return {L"Built-in screen", 24, usingInternalPanel() ? UINT(MF_CHECKED) : 0u};
        --row;
    }
    if (unsigned(row) < externalCount)
        return {externalDisplays[row].label, firstExternal + unsigned(row),
                row == selectedExternal ? UINT(MF_CHECKED) : 0u};
    if (discoveryPending)
        return {L"Detecting displays\x2026", 0, MF_GRAYED};
    return {L"Detect displays again", 25, 0};
}
