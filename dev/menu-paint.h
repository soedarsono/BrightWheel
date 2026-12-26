// SPDX-License-Identifier: Apache-2.0
#pragma once
// The normal popup draws its own rows. Windows draws the fallback menu.
void drawMenu(HDC dc, RECT r, int dpi, Choice choice, bool focus, bool back) {
    const bool disabled = choice.state & (MF_DISABLED | MF_GRAYED);
    const auto fore = GetSysColor(disabled ? COLOR_GRAYTEXT
                                  : focus  ? COLOR_HIGHLIGHTTEXT
                                           : COLOR_MENUTEXT);
    const auto bg = GetSysColor(focus && !disabled ? COLOR_HIGHLIGHT : COLOR_MENU);
    wchar_t text[256]; // drawLabel receives the exact length, including for escaped names.
    auto source = choice.label;
    int len = 0;
    for (int i = 0; source[i] && len < 255; ++i) {
        if (source[i] == '&' && source[i + 1] == '&')
            ++i;
        text[len++] = source[i];
    }

    SetTextColor(dc, fore);
    SetBkColor(dc, bg);
    int cy = (r.top + r.bottom) / 2;

    drawLabel(dc, r.left + MulDiv(back ? 14 : 29, dpi, 96), cy - menuFont.line(dc) / 2, ETO_OPAQUE | ETO_CLIPPED, &r,
              text, len, nullptr);
    if (choice.id != MenuId::displayPicker && !(choice.state & MF_CHECKED)) return;
    auto pen = CreatePen(PS_SOLID, MulDiv(1, dpi, 96), fore);
    if (!pen) return;
    if (auto previous = SelectObject(dc, pen)) {
        if (choice.id == MenuId::displayPicker) {
            const int u = MulDiv(3, dpi, 96), x = r.right + u - MulDiv(15, dpi, 96);
            POINT arrow[] = {{x - u, cy - u}, {x, cy}, {x - u, cy + u}};
            Polyline(dc, arrow, 3);
        } else {
            const int x = r.left + MulDiv(14, dpi, 96), u = MulDiv(2, dpi, 96);
            POINT tick[] = {{x - 3 * u, cy}, {x - u, cy + 2 * u}, {x + 3 * u, cy - 2 * u}};
            Polyline(dc, tick, 3);
        }
        SelectObject(dc, previous);
    }
    DeleteObject(pen);
}
