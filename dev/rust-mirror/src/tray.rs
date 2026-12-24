//! Notification icon, hover label and right-click menus.
use super::*;
pub(super) fn rect_tuple(r: RECT) -> (i32, i32, i32, i32) {
    (r.left, r.top, r.right, r.bottom)
}
pub(super) unsafe fn cursor() -> POINT {
    let mut p = POINT::default();
    GetCursorPos(&mut p);
    p
}
pub(super) unsafe fn inside() -> bool {
    PtInRect(&ui().rect, cursor()) != 0
}
pub(super) unsafe fn area() -> Option<RECT> {
    let mut r = RECT::default();
    let id = NOTIFYICONIDENTIFIER {
        cbSize: size_of::<NOTIFYICONIDENTIFIER>() as u32,
        hWnd: ui().owner,
        uID: 1,
        ..Default::default()
    };
    (Shell_NotifyIconGetRect(&id, &mut r) >= 0 && IsRectEmpty(&r) == 0).then_some(r)
}
pub(super) unsafe fn sun(i: usize) -> HICON {
    LoadImageW(
        GetModuleHandleW(null()),
        (100 + i) as *const u16,
        IMAGE_ICON,
        32,
        32,
        0,
    )
}
fn tier(b: i32) -> usize {
    match b {
        ..=0 => 0,
        1..=33 => 1,
        34..=66 => 2,
        _ => 3,
    }
}
pub(super) fn icon_data() -> NOTIFYICONDATAW {
    let u = ui();
    NOTIFYICONDATAW {
        cbSize: size_of::<NOTIFYICONDATAW>() as u32,
        hWnd: u.owner,
        uID: 1,
        uFlags: NIF_MESSAGE | NIF_ICON | NIF_TIP,
        uCallbackMessage: TRAY,
        hIcon: u.icons[tier(u.level)],
        ..Default::default()
    }
}
pub(super) unsafe fn add_tray() {
    let mut n = icon_data();
    let added = Shell_NotifyIconW(NIM_ADD, &n) != 0;
    edit(|u| u.added = added);
    if added {
        n.Anonymous.uVersion = 4;
        Shell_NotifyIconW(NIM_SETVERSION, &n);
        edit(|u| u.last_tier = tier(u.level) as i32);
        KillTimer(ui().owner, 2);
    } else {
        SetTimer(ui().owner, 2, 3000, None);
    }
}
pub(super) unsafe fn update(b: Option<i32>) {
    let new = b.filter(|n| (0..=100).contains(n)).unwrap_or(-1);
    edit(|u| {
        u.level = new;
        if new >= 0 {
            u.last_read = GetTickCount64()
        }
    });
    let u = ui();
    let t = tier(new) as i32;
    if new >= 0 && u.added && u.last_tier != t && Shell_NotifyIconW(NIM_MODIFY, &icon_data()) != 0 {
        edit(|u| u.last_tier = t)
    }
    if u.active {
        InvalidateRect(u.meter, null(), 0);
    }
}
pub(super) unsafe fn leave() {
    let u = ui();
    edit(|u| {
        u.active = false;
        u.scroll = Scroll::default()
    });
    KillTimer(u.owner, 1);
    ShowWindow(u.pad, SW_HIDE);
    ShowWindow(u.meter, SW_HIDE);
    idle()
}
pub(super) unsafe fn hover() {
    let u = ui();
    if u.active || u.menu {
        return;
    }
    let Some(r) = area() else { return };
    if PtInRect(&r, cursor()) == 0 {
        return;
    }
    KillTimer(u.owner, 6);
    edit(|u| {
        u.rect = r;
        u.active = true;
        u.scroll = Scroll::default()
    });
    SetWindowPos(
        u.pad,
        HWND_TOPMOST,
        r.left,
        r.top,
        r.right - r.left,
        r.bottom - r.top,
        SWP_NOACTIVATE | SWP_SHOWWINDOW,
    );
    read_level();
    let mut mi = MONITORINFO {
        cbSize: size_of::<MONITORINFO>() as u32,
        ..Default::default()
    };
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mut mi);
    let scale = |x: i32| (x * GetDpiForWindow(u.pad) as i32 + 48) / 96;
    let width = scale(if ui().level >= 0 { 128 } else { 180 });
    let height = scale(31);
    let x = ((r.left + r.right - width) / 2)
        .max(mi.rcWork.left + 8)
        .min(mi.rcWork.right - width - 8);
    let mut y = r.top - height - scale(5);
    if y < mi.rcWork.top {
        y = r.bottom + 10
    }
    let region = CreateRoundRectRgn(0, 0, width + 1, height + 1, height / 4, height / 4);
    if SetWindowRgn(u.meter, region, 0) == 0 {
        DeleteObject(region);
    }
    SetWindowPos(
        u.meter,
        HWND_TOPMOST,
        x,
        y,
        width,
        height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW,
    );
    let mut track = TRACKMOUSEEVENT {
        cbSize: size_of::<TRACKMOUSEEVENT>() as u32,
        dwFlags: TME_LEAVE,
        hwndTrack: u.pad,
        ..Default::default()
    };
    TrackMouseEvent(&mut track);
    SetTimer(u.owner, 1, 360, None);
}
pub(super) unsafe fn paint() {
    let u = ui();
    let mut ps = PAINTSTRUCT::default();
    let dc = BeginPaint(u.meter, &mut ps);
    let mut r = RECT::default();
    GetClientRect(u.meter, &mut r);
    SetDCBrushColor(dc, 0x3a3a3a);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT as i32);
    SetTextColor(dc, 0xf6f6f6);
    let font = CreateFontW(
        -((12 * GetDpiForWindow(u.meter) + 48) as i32 / 96),
        0,
        0,
        0,
        400,
        0,
        0,
        0,
        DEFAULT_CHARSET as u32,
        0,
        0,
        CLEARTYPE_QUALITY as u32,
        0,
        w!("Segoe UI"),
    );
    let prev = SelectObject(dc, font);
    let label = if u.level >= 0 {
        wide(&format!("Brightness: {}%", u.level))
    } else {
        wide("Use display settings")
    };
    DrawTextW(
        dc,
        label.as_ptr(),
        -1,
        &mut r,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
    );
    SelectObject(dc, prev);
    DeleteObject(font);
    EndPaint(u.meter, &ps);
}
pub(super) unsafe fn build_menu(page: usize) -> HMENU {
    let m = CreatePopupMenu();
    let add = |id: usize, label: &str, flag: u32| {
        AppendMenuW(m, flag, id, wide(label).as_ptr());
    };
    let checked = |b: bool| if b { MF_CHECKED } else { 0 };
    let u = ui();
    if page == 0 {
        add(21, "Display settings", 0);
        let sub = CreatePopupMenu();
        DISPLAYS.with_borrow(|d| {
            if d.internal {
                AppendMenuW(
                    sub,
                    checked(d.selected.is_none()),
                    24,
                    w!("Built-in screen"),
                );
            }
            for (i, name) in d.labels().enumerate() {
                AppendMenuW(
                    sub,
                    checked(d.selected == Some(i)),
                    1000 + i,
                    wide(name).as_ptr(),
                );
            }
        });
        AppendMenuW(sub, 0, 25, w!("Detect displays again"));
        add(sub as usize, "Brightness display", MF_POPUP);
        add(0, "", MF_SEPARATOR);
        add(0, "Screen brightness", MF_GRAYED);
        for n in [1, 2, 5, 10] {
            add(n, &format!("{n}% per step"), checked(n == u.step as usize))
        }
        add(0, "", MF_SEPARATOR);
        add(20, "Start with Windows", checked(startup()));
        let k = flux::strength(flux::time().0);
        add(
            23,
            if !u.flux {
                "Flux mode"
            } else if u.paused {
                "Flux mode (paused)"
            } else if k > 0 {
                "Flux mode (warm)"
            } else if k < 0 {
                "Flux mode (cool)"
            } else {
                "Flux mode (daylight)"
            },
            checked(u.flux),
        );
        add(22, "Exit", 0);
    } else {
        if page == 1 {
            add(51, "More…", 0)
        } else {
            add(52, "Restart…", 0);
            add(53, "Shut down…", 0)
        }
        add(50, "Sleep", 0)
    }
    m
}
thread_local! {
    static RESUME_WHEEL: Cell<i32> = const { Cell::new(0) };
    static OPEN_SETTINGS_MENU: Cell<bool> = const { Cell::new(false) };
    static POWER_MENU: Cell<Option<(HMENU, RECT, u64)>> = const { Cell::new(None) };
}
unsafe extern "system" fn check_power_menu(_: HWND, _: u32, _: usize, _: u32) {
    let Some((menu, anchor, deadline)) = POWER_MENU.get() else {
        return;
    };
    let p = cursor();
    if GetTickCount64() < deadline {
        if PtInRect(&anchor, p) != 0 {
            return;
        }
        for i in 0..GetMenuItemCount(menu) {
            let mut row = RECT::default();
            if GetMenuItemRect(null_mut(), menu, i as u32, &mut row) != 0 {
                InflateRect(&mut row, 5, 5);
                if PtInRect(&row, p) != 0 {
                    return;
                }
            }
        }
    }
    EndMenu();
}
unsafe extern "system" fn filter_power_input(code: i32, wp: usize, lp: isize) -> isize {
    if code == MSGF_MENU as i32 && POWER_MENU.get().is_some() {
        let msg = &*(lp as *const MSG);
        match msg.message {
            WM_RBUTTONDOWN => return 1,
            WM_MOUSEWHEEL | WM_MOUSEHWHEEL | WM_RBUTTONUP => {
                OPEN_SETTINGS_MENU.set(msg.message == WM_RBUTTONUP);
                if msg.message == WM_MOUSEWHEEL {
                    RESUME_WHEEL.set((msg.wParam >> 16) as i16 as i32);
                }
                EndMenu();
                return 1;
            }
            _ => {}
        }
    }
    CallNextHookEx(null_mut(), code, wp, lp)
}
pub(super) unsafe fn popup(mut page: usize) {
    if ui().menu {
        return;
    }
    edit(|u| u.menu = true);
    leave();
    if page == 0 && !DISPLAYS.with_borrow(|d| d.known) {
        detect()
    }
    let p = cursor();
    let r = area().unwrap_or(RECT {
        left: p.x,
        right: p.x,
        top: p.y,
        bottom: p.y,
    });
    let owner = ui().owner;
    SetForegroundWindow(owner);
    loop {
        let m = build_menu(page);
        let mut filter = null_mut();
        if page != 0 {
            RESUME_WHEEL.set(0);
            OPEN_SETTINGS_MENU.set(false);
            let mut anchor = r;
            InflateRect(&mut anchor, 5, 5);
            POWER_MENU.set(Some((m, anchor, GetTickCount64() + 5000)));
            filter = SetWindowsHookExW(
                WH_MSGFILTER,
                Some(filter_power_input),
                null_mut(),
                GetCurrentThreadId(),
            );
            if filter.is_null() || SetTimer(owner, 7, 100, Some(check_power_menu)) == 0 {
                if !filter.is_null() {
                    UnhookWindowsHookEx(filter);
                }
                POWER_MENU.set(None);
                DestroyMenu(m);
                break;
            }
        }
        let item = TrackPopupMenuEx(
            m,
            TPM_RETURNCMD
                | TPM_NONOTIFY
                | TPM_CENTERALIGN
                | TPM_BOTTOMALIGN
                | if page == 0 { TPM_RIGHTBUTTON } else { 0 },
            (r.left + r.right) / 2,
            r.top - 2,
            owner,
            null(),
        ) as usize;
        if page != 0 {
            POWER_MENU.set(None);
            KillTimer(owner, 7);
            UnhookWindowsHookEx(filter);
        }
        DestroyMenu(m);
        if !filter.is_null() && OPEN_SETTINGS_MENU.replace(false) {
            page = 0;
            if !DISPLAYS.with_borrow(|d| d.known) {
                detect();
            }
            continue;
        }
        match item {
            51 => {
                page = 2;
                continue;
            }
            1 | 2 | 5 | 10 => {
                if save(w!("Step"), item as u32) {
                    edit(|u| u.step = item as i32)
                } else {
                    MessageBoxW(
                        owner,
                        w!("Could not save the brightness step."),
                        NAME,
                        MB_OK,
                    );
                }
            }
            20 => toggle_start(),
            21 => settings(),
            22 => {
                PostMessageW(owner, WM_CLOSE, 0, 0);
            }
            23 => {
                let value = !ui().flux;
                if save(w!("Flux"), value as u32) {
                    edit(|u| u.flux = value);
                    flux::schedule()
                } else {
                    MessageBoxW(owner, w!("Could not save Flux mode."), NAME, MB_OK);
                }
            }
            25 => detect(),
            24 => {
                DISPLAYS.with_borrow_mut(|d| d.select(None));
                read_level()
            }
            1000.. => {
                DISPLAYS.with_borrow_mut(|d| {
                    if item - 1000 < d.labels().count() {
                        d.select(Some(item - 1000))
                    }
                });
                read_level()
            }
            50 | 52 | 53 => power(item),
            _ => {}
        }
        break;
    }
    PostMessageW(owner, WM_NULL, 0, 0);
    edit(|u| u.menu = false);
    idle();
    let delta = RESUME_WHEEL.replace(0);
    if delta != 0 {
        if delta < 0 {
            edit(|u| u.last_dismiss_wheel = GetTickCount64());
        }
        hover();
        if ui().active && (delta > 0 || ui().level > 0) {
            wheel(delta);
        }
    }
}
