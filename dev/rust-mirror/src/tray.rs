//! Notification icon, hover label and right-click menus.
use super::*;
pub(super) fn rect_tuple(r: RECT) -> (i32, i32, i32, i32) {
    (r.left, r.top, r.right, r.bottom)
}
pub(super) unsafe fn cursor() -> Option<POINT> {
    let mut p = POINT::default();
    (GetCursorPos(&mut p) != 0).then_some(p)
}
pub(super) unsafe fn inside() -> bool {
    cursor().is_some_and(|p| PtInRect(&ui().rect, p) != 0)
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
    LoadImageW(GetModuleHandleW(null()), (100 + i) as *const u16, IMAGE_ICON, 32, 32, 0)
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
        KillTimer(ui().owner, timer::TRAY_RETRY);
    } else {
        SetTimer(ui().owner, timer::TRAY_RETRY, 3000, None);
    }
}
pub(super) unsafe fn update(b: Option<i32>) {
    let new = b.filter(|n| (0..=100).contains(n)).unwrap_or(-1);
    let changed = edit(|u| {
        if new >= 0 {
            u.last_read = GetTickCount64()
        }
        std::mem::replace(&mut u.level, new) != new
    });
    let u = ui();
    // A repeated read can still need a tray retry even if the label is current.
    if changed && u.active && !u.meter.is_null() {
        InvalidateRect(u.meter, null(), 0);
    }
    let t = tier(new) as i32;
    if new < 0 || !u.added || u.last_tier == t {
        return;
    }
    // Paint before calling Explorer, which may block during a tier change.
    if u.active {
        UpdateWindow(u.meter);
    }
    if Shell_NotifyIconW(NIM_MODIFY, &icon_data()) != 0 {
        edit(|u| u.last_tier = t)
    }
}
pub(super) unsafe fn leave() {
    DISPLAYS.with_borrow_mut(|d| d.cancel_steps());
    let u = ui();
    edit(|u| {
        u.active = false;
        u.checking_minimum = false;
        u.scroll = Scroll::default()
    });
    KillTimer(u.owner, timer::HOVER);
    ShowWindow(u.pad, SW_HIDE);
    ShowWindow(u.meter, SW_HIDE);
    if !u.menu {
        idle_after(QUIET_MS);
    }
}
pub(super) unsafe fn hover() {
    let u = ui();
    if u.active || u.menu {
        return;
    }
    let Some(r) = area() else { return };
    if cursor().is_none_or(|p| PtInRect(&r, p) == 0) {
        return;
    }
    KillTimer(u.owner, timer::IDLE);
    edit(|u| {
        u.rect = r;
        u.active = true;
        u.relaxed_hover = false;
        u.scroll = Scroll::default()
    });
    if SetWindowPos(
        u.pad,
        HWND_TOPMOST,
        r.left,
        r.top,
        r.right - r.left,
        r.bottom - r.top,
        SWP_NOACTIVATE | SWP_SHOWWINDOW,
    ) == 0
    {
        return leave();
    }
    read_level();
    let mut mi = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    if GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mut mi) == 0 {
        return leave();
    }
    let dpi = GetDpiForWindow(u.pad) as i32;
    let scale = |x: i32| (x * dpi + 48) / 96;
    let width = scale(if ui().level >= 0 { 128 } else { 180 });
    let height = scale(31);
    let x =
        ((r.left + r.right - width) / 2).max(mi.rcWork.left + 8).min(mi.rcWork.right - width - 8);
    let mut y = r.top - height - scale(5);
    if y < mi.rcWork.top {
        y = r.bottom + 10
    }
    if u.meter_size != (width, height) {
        let region = CreateRoundRectRgn(0, 0, width + 1, height + 1, height / 4, height / 4);
        if !region.is_null() {
            // On success the window owns the region. Retry failures on the next hover.
            if SetWindowRgn(u.meter, region, 0) != 0 {
                edit(|u| u.meter_size = (width, height));
            } else {
                DeleteObject(region);
            }
        }
    }
    if SetWindowPos(u.meter, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW)
        == 0
    {
        return leave();
    }
    InvalidateRect(u.meter, null(), 0);
    let mut track = TRACKMOUSEEVENT {
        cbSize: size_of::<TRACKMOUSEEVENT>() as u32,
        dwFlags: TME_LEAVE,
        hwndTrack: u.pad,
        ..Default::default()
    };
    TrackMouseEvent(&mut track);
    if SetTimer(u.owner, timer::HOVER, 360, None) == 0 {
        leave();
    }
}
// Take the font out while selected. No Rust borrow spans a Win32 callback,
// and clearing the cache cannot delete a font still in a device context.
thread_local! {
    static FONT: Cell<Option<MeterFont>> = const { Cell::new(None) };
}
pub(super) fn reset_font() {
    FONT.set(None);
}
struct MeterFont {
    height: i32,
    handle: HFONT,
}
impl Drop for MeterFont {
    fn drop(&mut self) {
        if !self.handle.is_null() {
            unsafe {
                DeleteObject(self.handle);
            }
        }
    }
}
impl MeterFont {
    unsafe fn acquire(height: i32) -> Self {
        if let Some(font) = FONT.take().filter(|font| font.height == height) {
            return font;
        }
        let handle = CreateFontW(
            height,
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
        Self { height, handle }
    }
    fn recycle(self) {
        if !self.handle.is_null() {
            FONT.set(Some(self));
        }
    }
}

#[test]
fn meter_font_is_reused_only_at_the_requested_height() {
    unsafe {
        let a = MeterFont::acquire(-12);
        let first = a.handle;
        assert!(!first.is_null());
        a.recycle();
        let b = MeterFont::acquire(-12);
        assert_eq!(b.handle, first);
        b.recycle();
        let c = MeterFont::acquire(-18);
        assert!(!c.handle.is_null());
        assert_eq!(c.height, -18);
        let mut data = LOGFONTW::default();
        assert_ne!(
            GetObjectW(c.handle, size_of::<LOGFONTW>() as i32, (&mut data as *mut LOGFONTW).cast()),
            0
        );
        assert_eq!(data.lfHeight, -18);
        c.recycle();
        reset_font();
        assert!(FONT.take().is_none());
    }
}

pub(super) unsafe fn paint() {
    let u = ui();
    let mut ps = PAINTSTRUCT::default();
    let dc = BeginPaint(u.meter, &mut ps);
    let mut r = RECT::default();
    GetClientRect(u.meter, &mut r);
    SetBkColor(dc, 0x3a3a3a);
    SetTextColor(dc, 0xf6f6f6);
    let height = -((12 * GetDpiForWindow(u.meter) + 48) as i32 / 96);
    let font = MeterFont::acquire(height);
    let prev = SelectObject(dc, font.handle);
    let mut label = [0u16; 20];
    let length = label_text(&mut label, u.level);
    SetBkMode(dc, TRANSPARENT as i32);
    SetTextAlign(dc, TA_CENTER | TA_TOP);
    let mut metrics = TEXTMETRICW::default();
    GetTextMetricsW(dc, &mut metrics);
    ExtTextOutW(
        dc,
        r.right / 2,
        (r.bottom - metrics.tmHeight) / 2,
        ETO_OPAQUE | ETO_CLIPPED,
        &r,
        label.as_ptr(),
        length as u32,
        null(),
    );
    SelectObject(dc, prev);
    font.recycle();
    EndPaint(u.meter, &ps);
}
#[cfg(test)]
#[test]
fn stack_labels_cover_entire_range() {
    let mut text = [0; 20];
    let n = label_text(&mut text, -1);
    assert_eq!(string(&text[..n]), "Use display settings");
    for level in 0..=100 {
        let n = label_text(&mut text, level);
        assert_eq!(string(&text[..n]), format!("Brightness: {level}%"));
    }
}
fn label_text(buffer: &mut [u16; 20], level: i32) -> usize {
    let text = if level < 0 { "Use display settings" } else { "Brightness: " };
    for (slot, unit) in buffer.iter_mut().zip(text.encode_utf16()) {
        *slot = unit;
    }
    let mut used = text.len();
    if level >= 0 {
        for divisor in [100, 10, 1] {
            if level >= divisor || divisor == 1 {
                buffer[used] = u16::from(b'0') + ((level / divisor) % 10) as u16;
                used += 1;
            }
        }
        buffer[used] = u16::from(b'%');
        used += 1;
    }
    used
}
unsafe fn populate_picker(sub: HMENU) {
    while GetMenuItemCount(sub) > 0 {
        if DeleteMenu(sub, 0, MF_BYPOSITION) == 0 {
            break;
        }
    }
    DISPLAYS.with_borrow(|d| {
        if d.internal {
            AppendMenuW(
                sub,
                if d.using_panel() { MF_CHECKED } else { 0 },
                command::BUILT_IN,
                w!("Built-in screen"),
            );
        }
        if d.scanning {
            AppendMenuW(sub, MF_GRAYED, 0, w!("Detecting displays…"));
        } else {
            for (i, name) in d.labels().enumerate() {
                AppendMenuW(
                    sub,
                    if d.selected == Some(i) { MF_CHECKED } else { 0 },
                    command::FIRST_EXTERNAL + i,
                    name.as_ptr(),
                );
            }
            AppendMenuW(sub, 0, command::RESCAN, w!("Detect displays again"));
        }
    });
}
pub(super) unsafe fn open_picker(sub: HMENU) {
    if sub.is_null() || sub != MENU.get().picker {
        return;
    }
    if DISPLAYS.with_borrow(|d| !d.known && !d.scanning) {
        discover_external();
        populate_picker(sub);
    }
}
pub(super) unsafe fn refresh_picker() {
    let sub = MENU.get().picker;
    if !sub.is_null() {
        populate_picker(sub);
    }
}
#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum MenuPage {
    Settings,
    Sleep,
    More,
}

// Win32 returns a numeric command. Reserve 1..=10 for percentage steps
// and a separate range for the indices of discovered external monitors.
pub(super) mod command {
    pub const STARTUP: usize = 20;
    pub const SETTINGS: usize = 21;
    pub const EXIT: usize = 22;
    pub const FLUX: usize = 23;
    pub const BUILT_IN: usize = 24;
    pub const RESCAN: usize = 25;
    pub const SLEEP: usize = 50;
    pub const MORE: usize = 51;
    pub const RESTART: usize = 52;
    pub const SHUT_DOWN: usize = 53;
    pub const FIRST_EXTERNAL: usize = 1000;
}
pub(super) unsafe fn build_menu(page: MenuPage) -> HMENU {
    let m = CreatePopupMenu();
    if m.is_null() {
        return m;
    }
    let add = |id: usize, label: *const u16, flag: u32| {
        AppendMenuW(m, flag, id, label);
    };
    let checked = |b: bool| if b { MF_CHECKED } else { 0 };
    let u = ui();
    if page == MenuPage::Settings {
        add(command::EXIT, w!("Turn OFF BrightWheel"), 0);
        add(command::SETTINGS, w!("Display settings"), 0);
        let sub = CreatePopupMenu();
        if sub.is_null() || AppendMenuW(m, MF_POPUP, sub as usize, w!("Brightness display")) == 0 {
            if !sub.is_null() {
                DestroyMenu(sub);
            }
            DestroyMenu(m);
            return null_mut();
        }
        populate_picker(sub);
        add(0, w!(""), MF_SEPARATOR);
        add(0, w!("Screen brightness"), MF_GRAYED);
        for (n, label) in [
            (1, w!("1% per step")),
            (2, w!("2% per step")),
            (5, w!("5% per step")),
            (10, w!("10% per step")),
        ] {
            add(n, label, checked(n == u.step as usize))
        }
        add(0, w!(""), MF_SEPARATOR);
        add(command::STARTUP, w!("Start with Windows"), checked(startup()));
        let label = match (u.flux, u.paused) {
            (false, _) => w!("Flux mode"),
            (_, true) => w!("Flux mode (paused)"),
            _ => match flux::strength(flux::time().0) {
                1.. => w!("Flux mode (warm)"),
                ..=-1 => w!("Flux mode (cool)"),
                0 => w!("Flux mode (daylight)"),
            },
        };
        add(command::FLUX, label, checked(u.flux));
    } else {
        if page == MenuPage::Sleep {
            add(command::MORE, w!("More…"), 0)
        } else {
            add(command::RESTART, w!("Restart…"), 0);
            add(command::SHUT_DOWN, w!("Shut down…"), 0)
        }
        add(command::SLEEP, w!("Sleep"), 0)
    }
    m
}
// TrackPopupMenuEx dispatches messages before it returns. Each callback reads
// a snapshot, so no borrow crosses a Win32 call that can re-enter the tray.
#[derive(Default, Clone, Copy)]
struct MenuSession {
    picker: HMENU,
    anchor: Option<RECT>,
    keyboard_at: Option<POINT>,
    outside_since: u64,
    next_anchor_check: u64,
    wheel: i32,
}
thread_local! {
    static MENU: Cell<MenuSession> = Cell::new(MenuSession::default());
}
pub(super) unsafe fn cancel_menu() {
    if MENU.get().anchor.is_some() {
        MENU.set(MenuSession::default());
        EndMenu();
    }
}
unsafe fn over_menu_at(p: POINT) -> bool {
    let h = WindowFromPoint(p);
    let mut class = [0u16; 16];
    !h.is_null()
        && GetWindowThreadProcessId(h, null_mut()) == GetCurrentThreadId()
        && GetClassNameW(h, class.as_mut_ptr(), 16) == 6
        && class[..6].iter().copied().eq("#32768".encode_utf16())
}
// Only a vertical scroll over the icon resumes brightness control. Wait for
// the native menu loop to unwind before replaying that delta exactly once.
unsafe fn dismiss_wheel(anchor: RECT, point: POINT, message: u32, data: usize) -> bool {
    let on_menu = over_menu_at(point);
    let on_icon = !on_menu && PtInRect(&anchor, point) != 0;
    if on_icon && matches!(message, WM_MOUSEWHEEL | WM_POINTERWHEEL) {
        MENU.set(MenuSession { wheel: (data >> 16) as i16 as i32, ..MENU.get() });
    }
    on_icon || on_menu
}
unsafe extern "system" fn tray_wheel(code: i32, msg: usize, data: isize) -> isize {
    if code == HC_ACTION as i32 && matches!(msg as u32, WM_MOUSEWHEEL | WM_MOUSEHWHEEL) {
        let m = &*(data as *const MSLLHOOKSTRUCT);
        if MENU
            .get()
            .anchor
            .is_some_and(|r| dismiss_wheel(r, m.pt, msg as u32, m.mouseData as usize))
        {
            EndMenu();
            return 1;
        }
    }
    CallNextHookEx(null_mut(), code, msg, data)
}
unsafe extern "system" fn check_menu(_: HWND, _: u32, _: usize, _: u32) {
    let mut state = MENU.get();
    let Some(mut margin) = state.anchor else { return };
    let now = GetTickCount64();
    if state.next_anchor_check != 0 && now >= state.next_anchor_check {
        if area().map(rect_tuple) != Some(rect_tuple(margin)) {
            cancel_menu();
            return;
        }
        state.next_anchor_check = now + 1000;
        MENU.set(state);
    }
    let Some(p) = cursor() else {
        cancel_menu();
        return;
    };
    if state.keyboard_at.is_some_and(|q| q.x == p.x && q.y == p.y) {
        return;
    }
    state.keyboard_at = None;
    InflateRect(&mut margin, 5, 5);
    if over_menu_at(p) || PtInRect(&margin, p) != 0 {
        state.outside_since = 0;
    } else if state.outside_since == 0 {
        state.outside_since = now;
    } else if now - state.outside_since >= 5000 {
        cancel_menu();
        return;
    }
    MENU.set(state);
}
unsafe fn consume_gesture(lp: isize) -> bool {
    use windows_sys::Win32::UI::Input::Touch::*;
    let handle = lp as HGESTUREINFO;
    let mut info = GESTUREINFO { cbSize: size_of::<GESTUREINFO>() as u32, ..Default::default() };
    if GetGestureInfo(handle, &mut info) == 0 || !matches!(info.dwID, GID_ZOOM | GID_PAN) {
        return false;
    }
    CloseGestureInfoHandle(handle);
    true
}
unsafe extern "system" fn filter_menu_input(code: i32, wp: usize, lp: isize) -> isize {
    if code == MSGF_MENU as i32 && MENU.get().anchor.is_some() {
        let msg = &*(lp as *const MSG);
        let dismiss = match msg.message {
            WM_KEYDOWN => {
                MENU.set(MenuSession { outside_since: 0, keyboard_at: cursor(), ..MENU.get() });
                false
            }
            WM_RBUTTONDOWN => return 1,
            WM_RBUTTONUP => true,
            WM_GESTURE => consume_gesture(msg.lParam),
            WM_MOUSEWHEEL | WM_MOUSEHWHEEL | WM_POINTERWHEEL | WM_POINTERHWHEEL => {
                if let (Some(anchor), Some(p)) = (MENU.get().anchor, cursor()) {
                    dismiss_wheel(anchor, p, msg.message, msg.wParam);
                }
                true
            }
            _ => false,
        };
        if dismiss {
            EndMenu();
            return 1;
        }
    }
    CallNextHookEx(null_mut(), code, wp, lp)
}
pub(super) unsafe fn popup(mut page: MenuPage, keyboard: bool) {
    if ui().menu {
        return;
    }
    let initial = cursor();
    let anchor = area();
    let Some(r) = anchor
        .or_else(|| initial.map(|p| RECT { left: p.x, right: p.x + 1, top: p.y, bottom: p.y + 1 }))
    else {
        return;
    };
    edit(|u| u.menu = true);
    leave();
    let owner = ui().owner;
    SetForegroundWindow(owner);
    let mut delta = 0;
    let mut delay = QUIET_MS;
    loop {
        let m = build_menu(page);
        if m.is_null() {
            break;
        }
        let timer = SetTimer(owner, timer::MENU, 100, Some(check_menu));
        if timer == 0 {
            DestroyMenu(m);
            break;
        }
        MENU.set(MenuSession {
            anchor: Some(r),
            picker: if page == MenuPage::Settings { GetSubMenu(m, 2) } else { null_mut() },
            keyboard_at: if keyboard { initial } else { None },
            next_anchor_check: anchor.map_or(0, |_| GetTickCount64() + 1000),
            ..Default::default()
        });
        let filter = SetWindowsHookExW(
            WH_MSGFILTER,
            Some(filter_menu_input),
            null_mut(),
            GetCurrentThreadId(),
        );
        let wheel = SetWindowsHookExW(WH_MOUSE_LL, Some(tray_wheel), GetModuleHandleW(null()), 0);
        let item = TrackPopupMenuEx(
            m,
            TPM_RETURNCMD | TPM_CENTERALIGN | TPM_BOTTOMALIGN,
            (r.left + r.right) / 2,
            r.top - 2,
            owner,
            null(),
        ) as usize;
        let finished = MENU.take();
        delta = finished.wheel;
        KillTimer(owner, timer::MENU);
        for hook in [wheel, filter] {
            if !hook.is_null() {
                UnhookWindowsHookEx(hook);
            }
        }
        DestroyMenu(m);
        if finished.keyboard_at.is_some() && item == 0 && ui().added {
            Shell_NotifyIconW(NIM_SETFOCUS, &icon_data());
        }
        match item {
            command::MORE => {
                page = MenuPage::More;
                continue;
            }
            1 | 2 | 5 | 10 => {
                if save(w!("Step"), item as u32) {
                    edit(|u| u.step = item as i32)
                } else {
                    notice(w!("Could not save the brightness step."));
                }
            }
            command::STARTUP => toggle_start(),
            command::SETTINGS => {
                launcher::open();
                delay = USER_TIMER_MINIMUM;
            }
            command::EXIT => {
                PostMessageW(owner, WM_CLOSE, 0, 0);
            }
            command::FLUX => {
                let value = !ui().flux;
                if save(w!("Flux"), value as u32) {
                    edit(|u| u.flux = value);
                    flux::schedule()
                } else {
                    notice(w!("Could not save Flux mode."));
                }
            }
            command::RESCAN => {
                clear_recovery();
                discover_external()
            }
            command::BUILT_IN | command::FIRST_EXTERNAL.. => {
                clear_recovery();
                DISPLAYS.with_borrow_mut(|d| {
                    let index = item.checked_sub(command::FIRST_EXTERNAL);
                    if index.is_none_or(|i| i < d.labels().count()) {
                        d.select(index)
                    }
                });
                read_level()
            }
            command::SLEEP | command::RESTART | command::SHUT_DOWN => power(item),
            _ => {}
        }
        break;
    }
    PostMessageW(owner, WM_NULL, 0, 0);
    edit(|u| u.menu = false);
    idle_after(delay);

    if delta != 0 {
        hover();
        if ui().active {
            if delta < 0 && ui().level == 0 {
                edit(|u| {
                    u.scroll.dismissed = true;
                    u.scroll.last = GetTickCount64();
                });
            }
            wheel(delta);
        }
    }
}
