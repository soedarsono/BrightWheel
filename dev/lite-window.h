// SPDX-License-Identifier: Apache-2.0
#pragma once
// Keep the two common menu sizes ready. A single window remains sufficient on failure.
// The label can stay in place only under opaque menu pixels. A conservative
// diagonal inside each rounded corner keeps this check independent of GDI.
bool coversLabel(RECT r, int x, int y, int width, int height, int radius) {
    auto smaller = [](LONG a, LONG b) { return a < b ? a : b; };
    LONG dx = smaller(r.left - x, x + width - r.right);
    LONG dy = smaller(r.top - y, y + height - r.bottom);
    return dx >= 0 && dy >= 0 && dx + dy >= radius;
}

struct LitePopup {
    HWND h;
    bool picker = false;
    RECT icon;
    int dpi, hot = -1, down = -1, result = 0, scrollTop = 0;
    int pickerOrigin = -1;
    bool done = false;
    int units(int n) const { return MulDiv(n, dpi, 96); }
    int count() const { return picker ? displayChoiceCount() : int(rowArena.used); }
    Choice choice(int i) const { return picker ? displayChoice(i) : rowArena.slots[i]; }
    int flags(int i) const { return int(choice(i).state); }
    int rowHeight(int i) const { return units(flags(i) & MF_SEPARATOR ? 8 : 23); }
    bool allowed(int i) const {
        return i >= 0 && i < count() && !(flags(i) & (MF_GRAYED | MF_DISABLED | MF_SEPARATOR));
    }
    int rowAt(POINT pt) const {
        RECT bounds;
        GetClientRect(h, &bounds);
        if (!PtInRect(&bounds, pt)) return -1;
        int y = units(4) - scrollTop;
        for (int i = 0; i < count(); ++i) {
            int next = y + rowHeight(i);
            if (pt.y >= y && pt.y < next) return allowed(i) ? i : -1;
            y = next;
        }
        return -1;
    }
    int rowTop(int index) const {
        int y = units(4);
        for (int i = 0; i < index; ++i)
            y += rowHeight(i);
        return y;
    }
    void setHot(int i) {
        if (hot == i) return;
        const int oldHot = hot, oldScroll = scrollTop;
        hot = i;
        if (hot >= 0) {
            int y = rowTop(hot);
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
        if (row < 0 || row >= count()) return;
        RECT rect;
        if (!GetClientRect(h, &rect)) return;
        rect.top = rowTop(row) - scrollTop;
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
        int width = units(session.powerPage ? 130 : picker ? 264 : 202), height = units(8);
        for (int i = 0; i < count(); ++i)
            height += rowHeight(i);
        height = clamp(height, 1, work.bottom - work.top);
        width = clamp(width, 1, work.right - work.left);
        int x = clamp((icon.left + icon.right - width) / 2, work.left, work.right - width);
        int y = icon.top - height - 2;
        if (y < work.top)
            y = clamp(icon.bottom + 2, work.top, work.bottom - height);
        const int corner = units(10);
        roundWindow(h, width, height, corner);
        if (meter && IsWindowVisible(meter)) {
            RECT label;
            if (!GetWindowRect(meter, &label) || !coversLabel(label, x, y, width, height, (corner + 1) / 2))
                ShowWindow(meter, SW_HIDE);
        }
        down = hot = -1;
        scrollTop = 0;
        // Focus is acquired explicitly in liteTrack, after positioning.
        if (!SetWindowPos(h, HWND_TOPMOST, x, y, width, height,
                          SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING)) {
            done = true;
            result = -1;
            return;
        }
        InvalidateRect(h, nullptr, FALSE);
    }
    void activate(int i) {
        if (!allowed(i)) return;
        const UINT command = choice(i).id;
        if (command == MenuId::displayPicker || (picker && !i)) {
            picker = command == MenuId::displayPicker;
            if (picker) {
                pickerOrigin = i;
                if (!displaysKnown && !discoveryPending)
                    discoverDisplays();
            }
            layout();
            setHot(picker ? 0 : pickerOrigin);
        } else if (command) {
            result = int(command);
            done = true;
        }
    }
    void key(int vk) {
        session.keyboardInput();
        switch (vk) {
        case VK_ESCAPE:
        case VK_LEFT:
        case VK_BACK:
            if (picker)
                activate(0);
            else
                done = true;
            break;
        case VK_RETURN:
        case VK_SPACE: activate(hot); break;
        case VK_RIGHT:
            if (!picker && allowed(hot) && choice(hot).id == MenuId::displayPicker)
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
        auto oldFont = SelectObject(dc, menuFont.forDpi(13, dpi));
        int y = units(4) - scrollTop;
        for (int i = 0; i < count(); ++i) {
            int bottom = y + rowHeight(i);
            if (y >= ps.rcPaint.bottom) break;
            if (bottom <= ps.rcPaint.top) {
                y = bottom;
                continue;
            }
            Choice row = choice(i);
            if (row.state & MF_SEPARATOR) {
                int line = (y + bottom) / 2;
                RECT rc = {units(10), line, bounds.right - units(10), line + 1};
                FillRect(dc, &rc, GetSysColorBrush(COLOR_3DSHADOW));
            } else {
                RECT rc = {units(3), y, bounds.right - units(3), bottom};
                drawMenu(dc, rc, dpi, row, i == hot, picker && !i);
                if (row.id == MenuId::displayPicker) {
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
        SelectObject(dc, oldFont);
        EndPaint(h, &ps);
    }
};
LitePopup* liteActive = nullptr;
void liteRefresh() {
    if (liteActive && liteActive->picker)
        liteActive->layout();
}
LRESULT CALLBACK liteProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    // These borderless windows paint every client pixel and have no title bar.
    if (msg == WM_NCPAINT) return 0;
    if (msg == WM_NCACTIVATE || msg == WM_ERASEBKGND) return TRUE;
    auto p = liteActive;
    if (!p || p->h != h) return DefWindowProcW(h, msg, wp, lp);
    POINT pt = {short(LOWORD(lp)), short(HIWORD(lp))};
    msg = wheelMessage(msg, lp);
    switch (msg) {
    case WM_TIMER:
        p->watch();
        return 0;
    case WM_MOUSEMOVE:
        if (!session.keyboard)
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
        POINT at = {};
        if (msg == WM_MOUSEWHEEL && GetCursorPos(&at) && PtInRect(&p->icon, at))
            session.wheel = delta;
        p->done = true;
        // A synchronous wheel message can run inside GetMessage. Wake the menu loop.
        if (InSendMessage())
            PostMessageW(h, WM_NULL, 0, 0);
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
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    if (!liteWindow)
        liteWindow =
            CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"BrightWheel settings", WS_POPUP,
                            anchor.left, anchor.top, 0, 0, owner, nullptr, wc.hInstance, nullptr);
    if (liteWindow && !powerWindow)
        powerWindow =
            CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"BrightWheel power", WS_POPUP,
                            anchor.left, anchor.top, 0, 0, owner, nullptr, wc.hInstance, nullptr);
    preparePopup(liteWindow);
    preparePopup(powerWindow);
}
int liteTrack(RECT anchor, MenuPage page = MenuPage::Settings) {
    if (!liteWindow)
        initLite(anchor);
    if (!liteWindow || !prepareChoices(page)) {
        rowArena.reset();
        return -1;
    }
    LitePopup view = {};
    view.h = powerWindow && page != MenuPage::Settings ? powerWindow : liteWindow;
    view.icon = anchor;
    view.dpi = GetDpiForWindow(pad);
    if (!view.dpi)
        view.dpi = 96;
    if (!powerWindow)
        SetWindowTextW(view.h, page != MenuPage::Settings ? L"BrightWheel power" : L"BrightWheel settings");
    liteActive = &view;
    view.layout();
    if (view.done || !SetTimer(view.h, 1, 100, nullptr)) {
        view.done = true;
        view.result = -1;
    }
    if (!view.done) {
        // Keep the existing wheel target over the icon while the label is hidden.
        if (pad && !IsWindowVisible(pad))
            showInput(anchor);
        SetForegroundWindow(view.h);
        SetFocus(view.h);
        SetCapture(view.h);
        if (GetCapture() != view.h) {
            view.done = true;
            view.result = -1;
        }
        if (session.keyboard && page == MenuPage::Settings)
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
    // Only a vertical wheel action over the icon immediately resumes hover.
    if (!menuUp || !session.wheel) {
        if (pad) ShowWindow(pad, SW_HIDE);
        if (meter && IsWindowVisible(meter)) ShowWindow(meter, SW_HIDE);
    }
    KillTimer(view.h, 1);
    // Hiding without activation can leave keyboard focus on an invisible window.
    ShowWindow(view.h, SW_HIDE);
    // Windows can keep flashing a background popup after it was hidden.
    FLASHWINFO stop = {sizeof(stop), view.h, FLASHW_STOP, 0, 0};
    FlashWindowEx(&stop);
    rowArena.reset();
    return view.result;
}
