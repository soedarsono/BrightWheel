// SPDX-License-Identifier: Apache-2.0
#pragma once
// Share the same row painter between the reusable popup and the native fallback.
constexpr ULONG_PTR rowTag = 0x4257000000000000ULL;
void markMenu(HMENU m, HWND host, WORD width) {
    UINT dpi = GetDpiForWindow(host);
    if (!dpi)
        dpi = 96;
    int count = GetMenuItemCount(m);
    for (int i = 0; i < count && i < 65536; i++) {
        MENUITEMINFOW mi = {sizeof mi};
        mi.fMask = MIIM_FTYPE;
        if (!GetMenuItemInfoW(m, i, TRUE, &mi) || (mi.fType & MFT_SEPARATOR))
            continue;
        mi.fMask |= MIIM_DATA;
        mi.fType |= MFT_OWNERDRAW;
        mi.dwItemData = rowTag | (ULONG_PTR(dpi) << 32) | (ULONG_PTR(width) << 16) | unsigned(i);
        SetMenuItemInfoW(m, i, TRUE, &mi);
    }
}
bool measureMenu(MEASUREITEMSTRUCT* item) {
    if (!item || item->CtlType != ODT_MENU || (item->itemData >> 48) != (rowTag >> 48))
        return false;
    int dpi = WORD(item->itemData >> 32);
    item->itemHeight = MulDiv(23, dpi, 96);
    item->itemWidth = MulDiv(WORD(item->itemData >> 16), dpi, 96);
    return true;
}
bool drawMenu(DRAWITEMSTRUCT* item, const wchar_t* source = nullptr) {
    if (!item || item->CtlType != ODT_MENU || (item->itemData >> 48) != (rowTag >> 48))
        return false;
    HDC dc = item->hDC;
    RECT r = item->rcItem;
    const int dpi = WORD(item->itemData >> 32);
    const bool focus = item->itemState & ODS_SELECTED,
               disabled = item->itemState & (ODS_DISABLED | ODS_GRAYED);
    const auto fore = GetSysColor(disabled ? COLOR_GRAYTEXT
                                  : focus  ? COLOR_HIGHLIGHTTEXT
                                           : COLOR_MENUTEXT);
    const auto bg = GetSysColor(focus && !disabled ? COLOR_HIGHLIGHT : COLOR_MENU);
    wchar_t text[256] = {};
    int n = source ? lstrlenW(source)
                   : GetMenuStringW(reinterpret_cast<HMENU>(item->hwndItem), WORD(item->itemData), text,
                                    256, MF_BYPOSITION);
    if (!source)
        source = text;
    int len = 0;
    for (int i = 0; i < n && len < 255; ++i) {
        if (source[i] == '&' && source[i + 1] == '&')
            ++i;
        text[len++] = source[i];
    }
    auto font = menuFont.forDpi(13, dpi);
    auto old = SelectObject(dc, font);
    auto oldText = SetTextColor(dc, fore);
    auto oldBg = SetBkColor(dc, bg);
    int cy = (r.top + r.bottom) / 2;

    drawLabel(dc, r.left + MulDiv(29, dpi, 96), cy - menuFont.line(dc) / 2, ETO_OPAQUE | ETO_CLIPPED, &r,
              text, len, nullptr);
    if (item->itemState & ODS_CHECKED) {
        int x = r.left + MulDiv(14, dpi, 96), u = MulDiv(2, dpi, 96);
        auto pen = CreatePen(PS_SOLID, MulDiv(1, dpi, 96), fore);
        auto prev = SelectObject(dc, pen);
        POINT points[] = {{x - 3 * u, cy}, {x - u, cy + 2 * u}, {x + 3 * u, cy - 2 * u}};
        Polyline(dc, points, 3);
        SelectObject(dc, prev);
        DeleteObject(pen);
    }
    SetBkColor(dc, oldBg);
    SetTextColor(dc, oldText);
    SelectObject(dc, old);
    return true;
}
