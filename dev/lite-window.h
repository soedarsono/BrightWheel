// SPDX-License-Identifier: Apache-2.0
#pragma once
// Reuse one borderless window for settings, display selection and power.
struct LitePopup {
    HWND h;
    bool picker = false;
    RECT icon;
    int dpi, hot = -1, down = -1, result = 0, scrollTop = 0;
    bool done = false;
    int units(int n) const { return MulDiv(n, dpi, 96); }
    bool sub() const { return picker; }
    int count() const {
        return picker ? 2 + int(internalAvailable) + int(externalCount) : int(rowArena.used);
    }
    Choice choice(int i) const { return picker ? displayChoice(i) : rowArena.slots[i]; }
    int flags(int i) const { return int(choice(i).state); }
    int rowHeight(int i) const { return units(flags(i) & MF_SEPARATOR ? 8 : 23); }
    bool allowed(int i) const {
        return i >= 0 && i < count() && !(flags(i) & (MF_GRAYED | MF_DISABLED | MF_SEPARATOR));
    }
    int rowAt(POINT pt) const {
        RECT bounds;
        GetClientRect(h, &bounds);
        if (!PtInRect(&bounds, pt))
            return -1;
        int y = units(4) - scrollTop;
        for (int i = 0; i < count(); ++i) {
            int next = y + rowHeight(i);
            if (pt.y >= y && pt.y < next)
                return allowed(i) ? i : -1;
            y = next;
        }
        return -1;
    }
    void setHot(int i) {
        if (hot == i)
            return;
        const int oldHot = hot, oldScroll = scrollTop;
        hot = i;
        if (hot >= 0) {
            int y = units(4);
            for (int j = 0; j < hot; ++j)
                y += rowHeight(j);
            RECT r;
            GetClientRect(h, &r);
            if (y < scrollTop)
                scrollTop = y;
            if (y + rowHeight(hot) > scrollTop + r.bottom)
                scrollTop = y + rowHeight(hot) - r.bottom;
        }
        if (oldScroll != scrollTop)
            InvalidateRect(h, nullptr, FALSE);
        else {
            invalidateRow(oldHot);
            invalidateRow(hot);
        }
    }
    void invalidateRow(int row) {
        if (row < 0 || row >= count())
            return;
        RECT rect;
        if (!GetClientRect(h, &rect))
            return;
        rect.top = units(4) - scrollTop;
        for (int i = 0; i < row; i++)
            rect.top += rowHeight(i);
        rect.bottom = rect.top + rowHeight(row);
        InvalidateRect(h, &rect, FALSE);
    }
    void layout() {
        MONITORINFO mi = {sizeof(mi)};
        if (!GetMonitorInfoW(MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST), &mi)) {
            done = true;
            return;
        }
        RECT work = mi.rcWork;
        int width = units(powerPage ? 130 : sub() ? 264 : 202), height = units(8);
        for (int i = 0; i < count(); ++i)
            height += rowHeight(i);
        if (height > work.bottom - work.top)
            height = work.bottom - work.top;
        if (width > work.right - work.left)
            width = work.right - work.left;
        int x = clamp((icon.left + icon.right - width) / 2, work.left, work.right - width);
        int y = icon.top - height - 2;
        if (y < work.top)
            y = clamp(icon.bottom + 2, work.top, work.bottom - height);
        roundWindow(h, width, height, units(10));
        down = hot = -1;
        scrollTop = 0;
        SetWindowPos(h, HWND_TOPMOST, x, y, width, height, SWP_SHOWWINDOW);
        InvalidateRect(h, nullptr, FALSE);
    }
    void activate(int i) {
        if (!allowed(i))
            return;
        if (sub() && !i) {
            picker = false;
            layout();
            setHot(2);
            return;
        }
        if (choice(i).id == openList) {
            if (!displaysKnown && !discoveryPending)
                discoverDisplays();
            picker = true;
            layout();
            setHot(0);
            return;
        }
        result = int(choice(i).id);
        if (result > 0)
            done = true;
    }
    void key(int vk) {
        keyboardMenu = GetCursorPos(&keyboardPointer) != 0;
        outsideSince = 0;
        switch (vk) {
        case VK_ESCAPE:
        case VK_LEFT:
        case VK_BACK:
            if (sub())
                activate(0);
            else
                done = true;
            break;
        case VK_RETURN:
        case VK_SPACE:
            activate(hot);
            break;
        case VK_RIGHT:
            if (!sub() && allowed(hot) && choice(hot).id == openList)
                activate(hot);
            break;
        case VK_UP:
        case VK_DOWN:
        case VK_HOME:
        case VK_END: {
            int n = count(), dir = vk == VK_UP || vk == VK_END ? -1 : 1;
            int next = vk == VK_HOME ? -1 : vk == VK_END ? 0 : hot;
            if (next < 0 && dir == -1)
                next = 0;
            for (int j = 0; j < n; ++j) {
                next = (next + dir + n) % n;
                if (allowed(next)) {
                    setHot(next);
                    break;
                }
            }
            break;
        }
        }
    }
    void watch() {
        POINT p = {};
        RECT rc = {};
        if (!GetCursorPos(&p) || !GetWindowRect(h, &rc) ||
            menuExpired(p, icon, PtInRect(&rc, p), GetTickCount64()))
            done = true;
    }
    void paintWindow() {
        PAINTSTRUCT ps = {};
        auto dc = BeginPaint(h, &ps);
        RECT bounds;
        GetClientRect(h, &bounds);
        FillRect(dc, &bounds, GetSysColorBrush(COLOR_MENU));
        int y = units(4) - scrollTop;
        for (int i = 0; i < count(); ++i) {
            int bottom = y + rowHeight(i);
            if (y >= ps.rcPaint.bottom)
                break;
            if (bottom <= ps.rcPaint.top) {
                y = bottom;
                continue;
            }
            int state = flags(i);
            if (state & MF_SEPARATOR) {
                int line = (y + bottom) / 2;
                RECT rc = {units(10), line, bounds.right - units(10), line + 1};
                FillRect(dc, &rc, GetSysColorBrush(COLOR_3DSHADOW));
            } else if (sub() && !i) {
                RECT rc = {units(3), y, bounds.right - units(3), bottom};
                auto font = menuFont.forDpi(13, dpi);
                auto old = SelectObject(dc, font);
                SetBkColor(dc, GetSysColor(!hot ? COLOR_HIGHLIGHT : COLOR_MENU));
                SetTextColor(dc, GetSysColor(!hot ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT));
                drawLabel(dc, units(14), (bottom + y - menuFont.line(dc)) / 2, ETO_OPAQUE | ETO_CLIPPED,
                          &rc, L"<   Back", 8, nullptr);
                SelectObject(dc, old);
            } else {
                DRAWITEMSTRUCT row = {};
                row.CtlType = ODT_MENU;
                row.hDC = dc;
                row.itemData = rowTag | (ULONG_PTR(dpi) << 32) | WORD(i - int(sub()));
                row.itemState = (state & MF_CHECKED ? ODS_CHECKED : 0) |
                                (state & MF_GRAYED ? ODS_GRAYED : 0) | (i == hot ? ODS_SELECTED : 0);
                row.rcItem = {units(3), y, bounds.right - units(3), bottom};
                drawMenu(&row, choice(i).label);
                if (!sub() && choice(i).id == openList) {
                    int x = bounds.right - units(15), cy = (y + bottom) / 2, u = units(3);
                    POINT arrow[] = {{x - u, cy - u}, {x, cy}, {x - u, cy + u}};
                    auto pen = CreatePen(PS_SOLID, units(1),
                                         GetSysColor(hot == i ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT));
                    auto old = SelectObject(dc, pen);
                    Polyline(dc, arrow, 3);
                    SelectObject(dc, old);
                    DeleteObject(pen);
                }
            }
            y = bottom;
        }
        EndPaint(h, &ps);
    }
};
LitePopup* liteActive = nullptr;
void liteRefresh() {
    if (liteActive && liteActive->sub())
        liteActive->layout();
}
LRESULT CALLBACK liteProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    // These borderless windows paint every client pixel and have no title bar.
    if (msg == WM_NCPAINT)
        return 0;
    if (msg == WM_NCACTIVATE || msg == WM_ERASEBKGND)
        return TRUE;
    auto p = liteActive;
    if (!p || p->h != h)
        return DefWindowProcW(h, msg, wp, lp);
    POINT pt = {short(LOWORD(lp)), short(HIWORD(lp))};
    switch (msg) {
    case WM_TIMER:
        p->watch();
        return 0;
    case WM_MOUSEMOVE:
        if (!keyboardMenu)
            p->setHot(p->rowAt(pt));
        return 0;
    case WM_LBUTTONDOWN: {
        RECT r;
        GetClientRect(h, &r);
        if (!PtInRect(&r, pt))
            p->done = true;
        p->down = p->rowAt(pt);
        return 0;
    }
    case WM_LBUTTONUP:
        if (p->down >= 0 && p->down == p->rowAt(pt))
            p->activate(p->down);
        p->down = -1;
        return 0;
    case WM_KEYDOWN:
        p->key(int(wp));
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE)
            p->done = true;
        return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (keepPowerMenu(msg, delta))
            return 0;
        POINT at = {};
        if (powerPage && GetCursorPos(&at) && PtInRect(&p->icon, at))
            resumeWheel = delta;
        p->done = true;
        return 0;
    }
    case WM_RBUTTONUP:
    case WM_CLOSE:
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
    case WM_DISPLAYCHANGE:
        p->done = true;
        return 0;
    case WM_PAINT:
        p->paintWindow();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
HWND liteWindow = nullptr;
void initLite(RECT anchor) {
    WNDCLASSW wc = {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = liteProc;
    wc.lpszClassName = L"BrightWheelLiteMenu";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    if (!liteWindow)
        liteWindow =
            CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"BrightWheel settings", WS_POPUP,
                            anchor.left, anchor.top, 0, 0, owner, nullptr, wc.hInstance, nullptr);
}
int liteTrack(RECT anchor, int page = 0) {
    if (!prepareChoices(page)) {
        rowArena.reset();
        return -1;
    }
    LitePopup view = {};
    view.icon = anchor;
    if (!liteWindow)
        initLite(anchor);
    view.h = liteWindow;
    if (!view.h) {
        rowArena.reset();
        return -1;
    }
    view.dpi = GetDpiForWindow(pad);
    if (!view.dpi)
        view.dpi = 96;
    if (page)
        SetWindowTextW(view.h, L"BrightWheel power");
    liteActive = &view;
    view.layout();
    if (view.done || !SetTimer(view.h, 1, 100, nullptr)) {
        view.done = true;
        view.result = -1;
    }
    if (!view.done) {
        SetForegroundWindow(view.h);
        SetFocus(view.h);
        SetCapture(view.h);
        if (GetCapture() != view.h && page) {
            view.done = true;
            view.result = -1;
        }
        if (keyboardMenu && !page)
            view.key(VK_HOME);
    }
    MSG msg;
    while (!view.done) {
        int status = GetMessageW(&msg, nullptr, 0, 0);
        if (status <= 0) {
            if (!status)
                PostQuitMessage(int(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    liteActive = nullptr;
    if (GetCapture() == view.h)
        ReleaseCapture();
    KillTimer(view.h, 1);
    ShowWindow(view.h, SW_HIDE);
    if (page)
        SetWindowTextW(view.h, L"BrightWheel settings");
    rowArena.reset();
    return view.result;
}
