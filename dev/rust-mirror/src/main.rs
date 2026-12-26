//! Application startup, Win32 message handling, preferences and wheel gestures.
#![windows_subsystem = "windows"]
use std::{
    cell::{Cell, RefCell},
    ffi::CStr,
    mem::size_of,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::{w, GUID},
    Win32::{
        Foundation::*,
        Graphics::Gdi::*,
        System::{
            LibraryLoader::*,
            Memory::*,
            Power::*,
            Registry::*,
            SystemInformation::*,
            SystemServices::{
                HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, HEAP_OPTIMIZE_RESOURCES_INFORMATION,
            },
            Threading::*,
        },
        UI::{
            HiDpi::*,
            Input::{
                GetCurrentInputMessageSource, KeyboardAndMouse::*, IMDT_TOUCHPAD,
                INPUT_MESSAGE_SOURCE,
            },
            Shell::*,
            WindowsAndMessaging::*,
        },
    },
};
mod display;
mod display_worker;
mod flux;
mod launcher;
mod registry;
use registry::*;
mod tray;
use tray::*;

// All timers share the owner window. Registration and WM_TIMER must use the same ID.
mod timer {
    pub const HOVER: usize = 1;
    pub const TRAY_RETRY: usize = 2;
    pub const TOPOLOGY: usize = 3;
    pub const FLUX: usize = 5;
    pub const IDLE: usize = 6;
    pub const MENU: usize = 7;
    pub const PANEL_SYNC: usize = 8;
    pub const DISPLAY_RETRY: usize = 9;
    pub const FIRST_CLEANUP: usize = 13;
    pub const LAST_CLEANUP: usize = 14;
}

fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}
fn string(v: &[u16]) -> String {
    String::from_utf16_lossy(&v[..v.iter().position(|c| *c == 0).unwrap_or(v.len())])
}
struct Library(HMODULE);
impl Library {
    unsafe fn open(name: *const u16) -> Option<Self> {
        let m = LoadLibraryExW(name, null_mut(), LOAD_LIBRARY_SEARCH_SYSTEM32);
        (!m.is_null()).then_some(Self(m))
    }
    // T must match the named Win32 export's signature and calling convention.
    // Callers keep this library alive for as long as they use the function.
    unsafe fn get<T: Copy>(&self, name: &CStr) -> Option<T> {
        let addr = GetProcAddress(self.0, name.as_ptr().cast())?;
        assert_eq!(size_of::<T>(), size_of_val(&addr));
        Some(std::mem::transmute_copy(&addr))
    }
}
impl Drop for Library {
    fn drop(&mut self) {
        if !self.0.is_null() {
            unsafe {
                FreeLibrary(self.0);
            }
        }
    }
}
const NAME: *const u16 = w!("BrightWheel");
const PREF: *const u16 = w!(r"Software\BrightWheel");
const RUN: *const u16 = w!(r"Software\Microsoft\Windows\CurrentVersion\Run");
const CLASS: *const u16 = w!("BrightWheelNative");
const BRIGHT: GUID = GUID::from_u128(0x8ffee2c6_2d01_46be_adb9_398addc5b4ff);
const TRAY: u32 = WM_APP + 12;
const DISPLAY_DONE: u32 = WM_APP + 13;
const STEP_LIFETIME_MS: u64 = 1500;
// Outside the 0–100 brightness range, matching the C++ gesture result.
const SHOW_POWER_MENU: i32 = 101;
#[derive(Default, Clone, Copy)]
struct Scroll {
    carry: i32,
    amount: i32,
    precision: bool,
    dismissed: bool,
    last: u64,
    since: u64,
}
impl Scroll {
    // A pause starts a new gesture. Do not carry a partial notch across gestures.
    fn new_burst(&self, now: u64) -> bool {
        self.last == 0 || now.saturating_sub(self.last) > 430
    }
    fn ticks(&mut self, delta: i32, now: u64) -> i32 {
        if self.new_burst(now) || (self.carry != 0 && self.carry.signum() != delta.signum()) {
            self.carry = 0;
        }
        self.last = now;
        self.carry += delta;
        let ticks = self.carry / 120;
        self.carry %= 120;
        ticks
    }
    fn apply(&mut self, delta: i32, now: u64, level: i32, step: i32, touchpad: bool) -> i32 {
        if self.new_burst(now) || delta > 0 || level != 0 {
            self.since = 0;
            self.amount = 0;
            self.precision = false;
            self.dismissed = false;
        }
        if delta < 0 && level == 0 {
            self.last = now;
            // Ignore momentum from the swipe that just dismissed the Sleep menu.
            if self.dismissed {
                return 0;
            }
            if self.amount == 0 {
                self.since = now
            }
            self.precision |= touchpad || delta % 120 != 0;
            self.amount -= delta;
            self.carry = 0;
            let (delay, units) = if self.precision { (250, 90) } else { (500, 180) };
            if now.saturating_sub(self.since) >= delay && self.amount >= units {
                *self = Self::default();
                return SHOW_POWER_MENU;
            }
            return 0;
        }
        (level + self.ticks(delta, now) * step).clamp(0, 100)
    }
}
#[derive(Default, Clone, Copy)]
struct Ui {
    owner: HWND,
    pad: HWND,
    meter: HWND,
    meter_size: (i32, i32),
    icons: [HICON; 4],
    level: i32,
    step: i32,
    last_tier: i32,
    rect: RECT,
    active: bool,
    menu: bool,
    added: bool,
    flux: bool,
    paused: bool,
    test: bool,
    shell_msg: u32,
    last_read: u64,
    relaxed_hover: bool,
    panel_dirty: bool,
    settled: bool,
    checking_minimum: bool,
    recovery_delay: u32,
    recovery_queued: bool,
    scroll: Scroll,
}
// Window messages run on the tray thread. Copy UI state before calling Win32,
// since a Win32 call may synchronously dispatch another window message.
thread_local! {
    static UI: Cell<Ui> = Cell::new(Ui {
        level: -1,
        step: 5,
        last_tier: -1,
        ..Default::default()
    });
    static DISPLAYS: RefCell<display::Displays> = RefCell::new(Default::default());
}
fn ui() -> Ui {
    UI.get()
}
fn edit<R>(f: impl FnOnce(&mut Ui) -> R) -> R {
    let mut s = ui();
    let result = f(&mut s);
    UI.set(s);
    result
}
unsafe fn recover_display() {
    let u = ui();
    if u.test || u.recovery_queued || u.recovery_delay > 8000 {
        return;
    }
    let delay = u.recovery_delay.max(500);
    if SetTimer(u.owner, timer::DISPLAY_RETRY, delay, None) != 0 {
        edit(|u| {
            u.recovery_queued = true;
            u.recovery_delay = delay * 2;
        });
    }
}
unsafe fn clear_recovery() {
    if ui().recovery_queued {
        KillTimer(ui().owner, timer::DISPLAY_RETRY);
    }
    edit(|u| {
        u.recovery_queued = false;
        u.recovery_delay = 0;
    });
}
unsafe fn read_level() {
    if ui().recovery_queued {
        update(None);
        return;
    }
    let level = DISPLAYS.with_borrow_mut(|d| d.read());
    edit(|u| u.panel_dirty = false);
    KillTimer(ui().owner, timer::PANEL_SYNC);
    update(level);
    if level.is_none() && DISPLAYS.with_borrow(|d| !d.scanning) {
        recover_display()
    }
}
unsafe fn detect() {
    clear_recovery();
    edit(|u| u.checking_minimum = false);
    if !DISPLAYS.with_borrow_mut(|d| d.init(false)) {
        recover_display();
    }
    if DISPLAYS.with_borrow(|d| d.selected.is_none()) {
        read_level();
    }
}
unsafe fn discover_external() {
    edit(|u| u.checking_minimum = false);
    if !DISPLAYS.with_borrow_mut(|d| d.discover()) {
        recover_display();
    } else if DISPLAYS.with_borrow(|d| !d.using_panel()) {
        update(None);
    }
}
// Wheel input can arrive before the worker's notification. Reconcile the
// previous result before deriving another target from the displayed value.
unsafe fn finish_display() {
    use display_worker::Response;
    let Some(response) = DISPLAYS.with_borrow_mut(|d| d.poll()) else {
        return;
    };
    let scan = matches!(response, Response::Discovered(_));
    let confirm = matches!(response, Response::Sample { check_minimum: true, .. });
    if !DISPLAYS.with_borrow_mut(|d| d.apply_result(response)) {
        return;
    }
    if scan {
        if DISPLAYS.with_borrow_mut(|d| std::mem::take(&mut d.rescan)) {
            discover_external();
            return;
        }
        refresh_picker();
    }
    if DISPLAYS.with_borrow(|d| d.selected.is_none()) {
        if scan {
            read_level();
        }
        return;
    }
    let mut level = DISPLAYS.with_borrow(|d| d.external_level());
    // Consume the preview once, including when the user left or the read failed.
    let pending = DISPLAYS.with_borrow_mut(|d| d.take_steps());
    if let (Some(actual), Some(steps)) = (level, pending) {
        let target = steps.apply(actual);
        let finish_down =
            steps.last_step_down && target == 0 && DISPLAYS.with_borrow(|d| d.rounded_above_min());
        if ui().active
            && GetTickCount64().saturating_sub(ui().scroll.last) <= STEP_LIFETIME_MS
            && (actual != target || finish_down)
        {
            level = DISPLAYS.with_borrow_mut(|d| d.write(actual, target));
        }
    }
    update(level);
    if level.is_none() {
        recover_display();
    } else {
        clear_recovery();
    }
    if confirm
        && edit(|u| std::mem::take(&mut u.checking_minimum))
        && ui().active
        && inside()
        && DISPLAYS.with_borrow(|d| d.at_min())
    {
        popup(MenuPage::Sleep, false)
    }
}
unsafe fn release_unused_heap_pages() {
    let info = HEAP_OPTIMIZE_RESOURCES_INFORMATION {
        Version: HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION,
        Flags: 0,
    };
    HeapSetInformation(
        null_mut(),
        HeapOptimizeResources,
        (&info as *const HEAP_OPTIMIZE_RESOURCES_INFORMATION).cast(),
        size_of_val(&info),
    );
}
const QUIET_MS: u32 = 4500;
unsafe fn idle_after(ms: u32) {
    if !ui().test {
        edit(|u| u.settled = false);
        SetTimer(ui().owner, timer::IDLE, ms, None);
    }
}
unsafe fn clean_idle(id: usize) {
    let u = ui();
    KillTimer(u.owner, id);
    if u.active || u.menu {
        return;
    }
    if DISPLAYS.with_borrow(display::Displays::busy) {
        if id == timer::IDLE {
            idle_after(QUIET_MS);
        }
        return;
    }
    if id != timer::IDLE && (!u.settled || !launcher::over_budget()) {
        return;
    }
    edit(|u| u.settled = true);
    SetProcessWorkingSetSize(GetCurrentProcess(), usize::MAX, usize::MAX);
}
unsafe fn notice(message: *const u16) {
    MessageBoxW(ui().owner, message, NAME, MB_OK);
}
unsafe fn launch(target: *const u16, args: *const u16, show: i32) {
    if ShellExecuteW(null_mut(), w!("open"), target, args, null(), show) as isize <= 32 {
        notice(w!("Windows could not open the requested item."));
    }
}
unsafe fn power(action: usize) {
    if ui().test {
        return;
    }
    if action == command::SLEEP {
        type Suspend = unsafe extern "system" fn(bool, bool, bool) -> bool;
        let slept = Library::open(w!("PowrProf.dll")).is_some_and(|dll| {
            dll.get::<Suspend>(c"SetSuspendState")
                .is_some_and(|suspend| suspend(false, false, false))
        });
        if !slept {
            notice(w!("Sleep is unavailable."));
        }
        return;
    }
    let restart = action == command::RESTART;
    if MessageBoxW(
        ui().owner,
        if restart {
            w!("Restart this PC now? Save your work first.")
        } else {
            w!("Shut down this PC now? Save your work first.")
        },
        NAME,
        MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION | MB_SETFOREGROUND,
    ) == IDYES
    {
        let mut dir = [0u16; 260];
        let n = GetSystemDirectoryW(dir.as_mut_ptr(), 260) as usize;
        if n == 0 || n >= 260 {
            return;
        }
        let path = wide(&format!("{}\\shutdown.exe", string(&dir)));
        let args = if restart { w!("/r /t 0") } else { w!("/s /t 0") };
        launch(path.as_ptr(), args, SW_HIDE);
    }
}
unsafe fn wheel(d: i32) {
    if !ui().test && !inside() {
        return;
    }
    if d > 0 {
        edit(|u| u.checking_minimum = false);
    }
    finish_display();
    let t = GetTickCount64();
    let state = ui();
    if !state.active {
        return;
    }
    if state.panel_dirty || state.level < 0 || t.saturating_sub(state.last_read) > 3000 {
        read_level()
    }
    let level = ui().level;
    if level < 0 {
        return;
    }
    // An external control may have changed the monitor since the last hover.
    // Preview signed steps, then rebase them on the in-flight hardware sample.
    if DISPLAYS.with_borrow(|d| d.read_pending()) {
        if t.saturating_sub(state.scroll.last) > STEP_LIFETIME_MS {
            DISPLAYS.with_borrow_mut(|d| d.cancel_steps());
        }
        let change = edit(|u| u.scroll.ticks(d, t) * u.step);
        if change != 0 {
            DISPLAYS.with_borrow_mut(|d| d.defer(change));
            update(Some((level + change).clamp(0, 100)));
        }
        return;
    }
    // Rounded 0% can still represent a nonzero hardware tick.
    let b = if d < 0 && level == 0 && DISPLAYS.with_borrow(|d| d.rounded_above_min()) {
        edit(|u| u.scroll = Scroll::default());
        0
    } else {
        let mut input = INPUT_MESSAGE_SOURCE::default();
        let touchpad = level == 0
            && d < 0
            && GetCurrentInputMessageSource(&mut input) != 0
            && input.deviceType == IMDT_TOUCHPAD;
        let next = edit(|u| u.scroll.apply(d, t, u.level, u.step, touchpad));
        if next == level {
            return;
        }
        next
    };
    if b == SHOW_POWER_MENU {
        if DISPLAYS.with_borrow(|d| d.selected.is_some()) {
            if DISPLAYS.with_borrow_mut(|d| d.confirm_minimum()) {
                edit(|u| u.checking_minimum = true);
            }
        } else {
            read_level();
            if ui().level == 0 {
                popup(MenuPage::Sleep, false)
            }
        }
        return;
    }
    let result = DISPLAYS.with_borrow_mut(|driver| driver.write(level, b));
    update(result);
    if result.is_none() {
        recover_display();
    }
}
// A timer posted for the old panel can outlive the panel handle.
unsafe fn invalidate_panel() {
    cancel_menu();
    leave();
    clear_recovery();
    KillTimer(ui().owner, timer::PANEL_SYNC);
    edit(|u| u.panel_dirty = false);
    DISPLAYS.with_borrow_mut(|d| d.release_panel());
}

unsafe extern "system" fn proc(h: HWND, msg: u32, wp: usize, lp: isize) -> isize {
    let u = ui();
    if h == u.meter && msg == WM_PAINT {
        paint();
        return 0;
    }
    if h == u.pad {
        match msg {
            0x2a3 if u.active && !inside() => leave(),
            WM_MOUSEACTIVATE => return MA_NOACTIVATE as isize,
            WM_LBUTTONDBLCLK => popup(MenuPage::Sleep, false),
            WM_RBUTTONUP => popup(MenuPage::Settings, false),
            WM_MOUSEWHEEL | WM_POINTERWHEEL if u.active => wheel((wp >> 16) as i16 as i32),
            _ => return DefWindowProcW(h, msg, wp, lp),
        }
        return 0;
    }
    if h == u.owner {
        if msg == u.shell_msg && msg != 0 {
            cancel_menu();
            leave();
            add_tray();
            return 0;
        }
        match msg {
            DISPLAY_DONE => finish_display(),
            WM_INITMENUPOPUP => open_picker(wp as HMENU),
            TRAY => {
                match lp as u32 & 0xffff {
                    WM_MOUSEMOVE | NIN_POPUPOPEN => hover(),
                    WM_LBUTTONDBLCLK => popup(MenuPage::Sleep, false),
                    WM_RBUTTONUP => popup(MenuPage::Settings, false),
                    WM_CONTEXTMENU => popup(MenuPage::Settings, wp as u32 == u32::MAX),
                    0x401 => popup(MenuPage::Settings, true), // NIN_KEYSELECT
                    _ => {}
                }
            }
            WM_TIMER => match wp {
                timer::HOVER if u.active => {
                    if cursor()
                        .is_none_or(|p| PtInRect(&u.rect, p) == 0 || WindowFromPoint(p) != u.pad)
                        || area().map(rect_tuple) != Some(rect_tuple(u.rect))
                    {
                        leave()
                    } else if !u.relaxed_hover {
                        if SetTimer(h, timer::HOVER, 1200, None) == 0 {
                            leave();
                        } else {
                            edit(|u| u.relaxed_hover = true);
                        }
                    }
                }
                timer::TRAY_RETRY if !u.added => add_tray(),
                timer::TOPOLOGY if !u.menu => {
                    KillTimer(h, timer::TOPOLOGY);
                    leave();
                    detect();
                    flux::schedule();
                }
                timer::DISPLAY_RETRY if u.recovery_queued && !u.menu => {
                    KillTimer(h, timer::DISPLAY_RETRY);
                    edit(|u| u.recovery_queued = false);
                    DISPLAYS.with_borrow_mut(|d| d.refresh_panel());
                    discover_external();
                }
                // Ignore delayed notifications from our own writes. Read the actual
                // panel once the gesture settles in case a hardware key also fired.
                timer::PANEL_SYNC => {
                    KillTimer(h, timer::PANEL_SYNC);
                    if u.panel_dirty && DISPLAYS.with_borrow(|d| d.selected.is_none()) {
                        read_level();
                    }
                }
                timer::FLUX => flux::schedule(),
                timer::IDLE | timer::FIRST_CLEANUP | timer::LAST_CLEANUP => clean_idle(wp),
                _ => {}
            },
            WM_POWERBROADCAST => {
                if wp == PBT_POWERSETTINGCHANGE as usize && lp != 0 {
                    let n = &*(lp as *const POWERBROADCAST_SETTING);
                    if n.PowerSetting.data1 == BRIGHT.data1
                        && n.PowerSetting.data2 == BRIGHT.data2
                        && n.PowerSetting.data3 == BRIGHT.data3
                        && n.PowerSetting.data4 == BRIGHT.data4
                        && n.DataLength >= 1
                        && DISPLAYS.with_borrow(|d| d.using_panel())
                    {
                        if u.active && GetTickCount64().saturating_sub(u.scroll.last) <= 500 {
                            if i32::from(n.Data[0]) != u.level {
                                edit(|u| u.panel_dirty = true);
                                SetTimer(h, timer::PANEL_SYNC, 500, None);
                            }
                        } else {
                            update(Some(i32::from(n.Data[0])));
                        }
                    }
                }
                if wp == PBT_APMSUSPEND as usize || wp == PBT_APMRESUMEAUTOMATIC as usize {
                    invalidate_panel();
                }
                if wp == PBT_APMRESUMEAUTOMATIC as usize {
                    SetTimer(h, timer::TOPOLOGY, 500, None);
                }
                return 1;
            }
            WM_FONTCHANGE => {
                reset_font();
                if u.active {
                    InvalidateRect(u.meter, null(), 0);
                }
            }
            WM_TIMECHANGE => flux::schedule(),
            WM_DISPLAYCHANGE => {
                invalidate_panel();
                SetTimer(h, timer::TOPOLOGY, 900, None);
            }
            WM_CLOSE | WM_ENDSESSION => {
                if msg == WM_CLOSE || wp != 0 {
                    cancel_menu();
                    flux::apply(0);
                    PostQuitMessage(0)
                }
            }
            _ => return DefWindowProcW(h, msg, wp, lp),
        }
        return 0;
    }
    DefWindowProcW(h, msg, wp, lp)
}
unsafe fn window(extra: u32, title: *const u16) -> HWND {
    CreateWindowExW(
        WS_EX_TOOLWINDOW | extra,
        CLASS,
        title,
        WS_POPUP,
        0,
        0,
        0,
        0,
        null_mut(),
        null_mut(),
        GetModuleHandleW(null()),
        null(),
    )
}
unsafe fn run() -> i32 {
    let cmd = std::env::args_os().nth(1).and_then(|a| a.into_string().ok());
    if cmd.as_deref() == Some(launcher::ARG) && std::env::args_os().len() == 2 {
        return launcher::run();
    }
    if cmd.as_deref() == Some("--displays") {
        DISPLAYS.with_borrow_mut(|d| {
            d.init(true);
            d.report()
        });
        return 0;
    }
    let test = cmd.as_deref() == Some("--test");
    release_unused_heap_pages();
    // This tray app has no text input. Avoid loading an IME just to disable it.
    let ime = GetModuleHandleW(w!("imm32.dll"));
    if !ime.is_null() {
        if let Some(addr) = GetProcAddress(ime, c"ImmDisableIME".as_ptr().cast()) {
            let disable: unsafe extern "system" fn(u32) -> i32 = std::mem::transmute(addr);
            disable(u32::MAX);
        }
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    let singleton = CreateMutexW(
        null(),
        0,
        if test { w!(r"Local\BWTestWindow") } else { w!(r"Local\BrightWheelDesktop") },
    );
    if singleton.is_null() {
        return 1;
    }
    if GetLastError() == ERROR_ALREADY_EXISTS {
        CloseHandle(singleton);
        return 0;
    }
    let inst = GetModuleHandleW(null());
    let wc = WNDCLASSW {
        style: CS_DBLCLKS,
        lpfnWndProc: Some(proc),
        hInstance: inst,
        hCursor: LoadCursorW(null_mut(), IDC_ARROW),
        lpszClassName: CLASS,
        ..Default::default()
    };
    if RegisterClassW(&wc) == 0 {
        return 2;
    }
    let owner = window(0, NAME);
    let pad = window(WS_EX_NOACTIVATE | WS_EX_LAYERED, w!("Brightness Input"));
    let meter = window(WS_EX_NOACTIVATE, w!("Brightness Level"));
    if owner.is_null()
        || pad.is_null()
        || meter.is_null()
        || SetLayeredWindowAttributes(pad, 0, 2, LWA_ALPHA) == 0
    {
        return 2;
    }
    let icons = std::array::from_fn(|i| sun(i));
    let pref = read_pref(w!("Step"), 5) as i32;
    let shell_msg = RegisterWindowMessageW(w!("TaskbarCreated"));
    edit(|u| {
        u.owner = owner;
        u.pad = pad;
        u.meter = meter;
        u.test = test;
        u.icons = icons;
        u.shell_msg = shell_msg;
        u.step = if [1, 2, 5, 10].contains(&pref) { pref } else { 5 };
    });
    if !DISPLAYS.with_borrow_mut(|d| d.init(test)) {
        recover_display();
    }
    read_level();
    let code = if test {
        self_test()
    } else {
        let note = RegisterPowerSettingNotification(owner, &BRIGHT, DEVICE_NOTIFY_WINDOW_HANDLE);
        edit(|u| u.flux = read_pref(w!("Flux"), 0) == 1);
        add_tray();
        flux::schedule();
        idle_after(1500);
        let mut msg = MSG::default();
        while GetMessageW(&mut msg, null_mut(), 0, 0) > 0 {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if note != 0 {
            UnregisterPowerSettingNotification(note);
        }
        Shell_NotifyIconW(NIM_DELETE, &icon_data());
        0
    };
    flux::apply(0);
    reset_font();
    let retiring = DISPLAYS.with_borrow_mut(|d| d.release());
    for h in [ui().pad, ui().meter, owner] {
        if !h.is_null() {
            DestroyWindow(h);
        }
    }
    for i in icons {
        DestroyIcon(i);
    }
    // The tray and UI have already gone. Only a call in progress can keep
    // its physical monitor and driver alive until it returns.
    if let Some(thread) = retiring {
        let _ = thread.join();
    }
    CloseHandle(singleton);
    code
}
fn main() {
    std::process::exit(unsafe { run() })
}
unsafe fn self_test() -> i32 {
    let orig = ui().level;
    if orig < 0 {
        return 4;
    }
    edit(|u| {
        u.active = true;
        u.step = 5
    });
    let original_raw = DISPLAYS.with_borrow(|d| d.current());
    let mut sign = if orig > 94 { -1 } else { 1 };
    let mut expected = DISPLAYS.with_borrow_mut(|d| d.diagnostic_target(orig, 5 * sign));
    if expected == Some(orig) {
        sign = -sign;
        expected = DISPLAYS.with_borrow_mut(|d| d.diagnostic_target(orig, 5 * sign));
    }
    SendMessageW(ui().pad, WM_MOUSEWHEEL, ((sign * 120) as u16 as usize) << 16, 0);
    Sleep(300);
    let after = DISPLAYS.with_borrow_mut(|d| d.read());
    let expected_return =
        after.and_then(|n| DISPLAYS.with_borrow_mut(|d| d.diagnostic_target(n, -5 * sign)));
    update(after);
    for _ in 0..4 {
        SendMessageW(ui().pad, WM_MOUSEWHEEL, ((-sign * 30) as u16 as usize) << 16, 0);
    }
    Sleep(300);
    let reversed = DISPLAYS.with_borrow_mut(|d| d.read());
    let restored = DISPLAYS.with_borrow_mut(|d| d.restore(orig, original_raw));
    let menu = build_menu(MenuPage::Settings);
    let short = build_menu(MenuPage::Sleep);
    let more = build_menu(MenuPage::More);
    let displays = GetSubMenu(menu, 2);
    let menu_ok = GetMenuItemID(menu, 0) == command::EXIT as u32
        && GetMenuItemID(menu, 1) == command::SETTINGS as u32
        && !displays.is_null()
        && GetMenuState(displays, command::RESCAN as u32, MF_BYCOMMAND) != u32::MAX
        && GetMenuItemID(menu, 10) == command::STARTUP as u32
        && GetMenuItemID(menu, 11) == command::FLUX as u32
        && GetMenuItemID(short, 0) == command::MORE as u32
        && GetMenuItemID(short, 1) == command::SLEEP as u32
        && GetMenuItemID(more, 0) == command::RESTART as u32
        && GetMenuItemID(more, 1) == command::SHUT_DOWN as u32
        && GetMenuItemID(more, 2) == command::SLEEP as u32;
    DestroyMenu(short);
    DestroyMenu(more);
    DestroyMenu(menu);
    let warm = flux::apply(1000);
    let cool = flux::apply(-1000);
    let neutral = flux::apply(0);
    let filter = warm && cool && neutral;
    println!("Panel {orig} -> {after:?} -> {reversed:?}. Restored {restored}, menus {menu_ok}, color {filter}");
    if after.is_some()
        && after == expected
        && reversed.is_some()
        && reversed == expected_return
        && restored
        && menu_ok
        && filter
        && ui().icons.iter().all(|i| !i.is_null())
    {
        0
    } else {
        5
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn power_and_display_changes_drop_stale_input() {
        // Exercise the owner callback without a tray, real monitor or hardware writes.
        unsafe {
            let h = CreateWindowExW(
                0,
                w!("STATIC"),
                null(),
                0,
                0,
                0,
                0,
                0,
                HWND_MESSAGE,
                null_mut(),
                null_mut(),
                null(),
            );
            assert!(!h.is_null());
            let saved = ui();
            for (message, reason) in [
                (WM_POWERBROADCAST, PBT_APMSUSPEND as usize),
                (WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC as usize),
                (WM_DISPLAYCHANGE, 0),
            ] {
                edit(|u| {
                    u.owner = h;
                    u.test = true;
                    u.active = true;
                    u.panel_dirty = true;
                    u.checking_minimum = true;
                });
                proc(h, message, reason, 0);
                let state = ui();
                assert!(!state.active && !state.panel_dirty && !state.checking_minimum);
            }
            UI.set(saved);
            DestroyWindow(h);
        }
    }
    #[test]
    fn gesture() {
        let mut s = Scroll::default();
        assert_eq!(s.apply(-120, 100, 0, 5, false), 0);
        assert_eq!(s.apply(-120, 350, 0, 5, false), 0);
        assert_eq!(s.apply(-120, 600, 0, 5, false), SHOW_POWER_MENU);
        assert_eq!(s.apply(-45, 700, 0, 5, false), 0);
        assert_eq!(s.apply(-45, 950, 0, 5, false), SHOW_POWER_MENU);
        assert_eq!(s.apply(-120, 1200, 0, 5, true), 0);
        assert_eq!(s.apply(-120, 1450, 0, 5, true), SHOW_POWER_MENU);
    }
    #[test]
    fn color_schedule() {
        for (m, k) in [
            (270, 1000),
            (330, 500),
            (390, 0),
            (420, -1000),
            (540, 0),
            (1050, 0),
            (1095, 500),
            (1140, 1000),
        ] {
            assert_eq!(flux::strength(m), k)
        }
    }
    #[test]
    fn ranges() {
        assert_eq!(display::percent(10, 20, 30), Some(50));
        assert_eq!(display::percent(10, 10, 10), None);
        assert_eq!(display::percent(0, u32::MAX, u32::MAX), Some(100));
    }
}
