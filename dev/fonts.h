// SPDX-License-Identifier: Apache-2.0
#pragma once
// Two GDI fonts shared by all repaints. Lifetime ends on a DPI change or exit.
struct LabelFont {
    HFONT h;
    int dpi, height;
    void reset() {
        if (h)
            DeleteObject(h);
        h = nullptr;
        dpi = 0;
        height = 0;
    }
    HFONT forDpi(int size, int scale) {
        if (h && dpi == scale)
            return h;
        reset();
        dpi = scale;
        h = CreateFontW(-MulDiv(size, dpi, 96), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                        CLEARTYPE_QUALITY, 0, L"Segoe UI");
        return h;
    }
    int line(HDC dc) {
        if (!height) {
            TEXTMETRICW tm = {};
            GetTextMetricsW(dc, &tm);
            height = tm.tmHeight;
        }
        return height;
    }
    void prepare(HDC dc, int size, int scale) {
        auto old = SelectObject(dc, forDpi(size, scale));
        if (old) {
            line(dc);
            SelectObject(dc, old);
        }
    }
};
LabelFont labelFont, menuFont;
void prepareFonts() {
    auto dc = GetDC(meter);
    if (!dc)
        return;
    auto dpi = GetDpiForWindow(meter);
    labelFont.prepare(dc, 12, dpi);
    menuFont.prepare(dc, 13, dpi);
    ReleaseDC(meter, dc);
}

// Direct glyphs only for simple labels in this selected font. Preserve
// Windows shaping and fallback for Unicode monitor names or missing glyphs.
BOOL drawLabel(HDC dc, int x, int y, UINT options, const RECT* clip, LPCWSTR text, UINT len,
               const INT* dx) {
    WORD glyphs[64];
    bool simple = len > 0 && len <= _countof(glyphs) && !dx && !(GetLayout(dc) & LAYOUT_RTL);
    for (UINT i = 0; simple && i < len; i++)
        simple = (text[i] >= 32 && text[i] <= 126) || text[i] == 0x2026;
    if (simple && GetGlyphIndicesW(dc, text, int(len), glyphs, GGI_MARK_NONEXISTING_GLYPHS) == len) {
        for (UINT i = 0; i < len; i++)
            if (glyphs[i] == 0xffff) {
                simple = false;
                break;
            }
        if (simple && ExtTextOutW(dc, x, y, options | ETO_GLYPH_INDEX, clip,
                                  reinterpret_cast<LPCWSTR>(glyphs), len, nullptr))
            return TRUE;
    }
    return ExtTextOutW(dc, x, y, options, clip, text, len, dx);
}
