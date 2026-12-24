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
        UI::{HiDpi::*, Input::KeyboardAndMouse::*, Shell::*, WindowsAndMessaging::*},
    },
};
mod display;
mod display_worker;
mod flux;
mod tray;
use tray::*;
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
const DISPLAY_WRITE_DONE: u32 = WM_APP + 13;
// Outside the 0–100 brightness range, matching the C++ gesture result.
const SHOW_POWER_MENU: i32 = 101;
#[derive(Default, Clone, Copy)]
struct Scroll {
    carry: i32,
    amount: i32,
    last: u64,
    since: u64,
}
impl Scroll {
    fn apply(&mut self, delta: i32, now: u64, level: i32, step: i32) -> i32 {
        let gap = now.saturating_sub(self.last) > 430;
        if gap || delta > 0 || level != 0 {
            self.since = 0;
            self.amount = 0
        }
        if gap || (self.carry != 0 && self.carry.signum() != delta.signum()) {
            self.carry = 0
        }
        self.last = now;
        if delta < 0 && level == 0 {
            if self.since == 0 {
                self.since = now
            }
            self.amount -= delta;
            self.carry = 0;
            if now - self.since >= 500 && self.amount >= 180 {
                self.since = 0;
                self.amount = 0;
                return SHOW_POWER_MENU;
            }
            return 0;
        }
        self.carry += delta;
        let steps = self.carry / 120;
        self.carry %= 120;
        (level + steps * step).clamp(0, 100)
    }
}
#[derive(Default, Clone, Copy)]
struct Ui {
    owner: HWND,
    pad: HWND,
    meter: HWND,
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
    last_dismiss_wheel: u64,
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
unsafe fn read_pref(key: *const u16, default: u32) -> u32 {
    let mut n = 4;
    let mut v = 0u32;
    if RegGetValueW(
        HKEY_CURRENT_USER,
        PREF,
        key,
        RRF_RT_REG_DWORD,
        null_mut(),
        (&mut v as *mut u32).cast(),
        &mut n,
    ) == 0
    {
        v
    } else {
        default
    }
}
unsafe fn save(key: *const u16, v: u32) -> bool {
    RegSetKeyValueW(
        HKEY_CURRENT_USER,
        PREF,
        key,
        REG_DWORD,
        (&v as *const u32).cast(),
        4,
    ) == 0
}
unsafe fn startup() -> bool {
    RegGetValueW(
        HKEY_CURRENT_USER,
        RUN,
        NAME,
        RRF_RT_REG_SZ,
        null_mut(),
        null_mut(),
        null_mut(),
    ) == 0
}
unsafe fn toggle_start() {
    let err = if startup() {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, NAME)
    } else {
        let Ok(path) = std::env::current_exe() else {
            return;
        };
        use std::os::windows::ffi::OsStrExt;
        let s: Vec<u16> = Some(34)
            .into_iter()
            .chain(path.as_os_str().encode_wide())
            .chain([34, 0])
            .collect();
        RegSetKeyValueW(
            HKEY_CURRENT_USER,
            RUN,
            NAME,
            REG_SZ,
            s.as_ptr().cast(),
            (s.len() * 2) as u32,
        )
    };
    if err != 0 {
        MessageBoxW(
            ui().owner,
            w!("Could not change startup settings."),
            NAME,
            MB_OK,
        );
    }
}
unsafe fn read_level() {
    update(DISPLAYS.with_borrow_mut(|d| d.read()))
}
unsafe fn detect() {
    DISPLAYS.with_borrow_mut(|d| d.discover());
    read_level()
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
unsafe fn idle() {
    if !ui().test {
        SetTimer(ui().owner, 6, 30000, None);
    }
}
unsafe fn power(action: usize) {
    if ui().test {
        return;
    }
    if action == 50 {
        type Suspend = unsafe extern "system" fn(bool, bool, bool) -> bool;
        let slept = Library::open(w!("PowrProf.dll")).is_some_and(|dll| {
            dll.get::<Suspend>(c"SetSuspendState")
                .is_some_and(|suspend| suspend(false, false, false))
        });
        if !slept {
            MessageBoxW(ui().owner, w!("Sleep is unavailable."), NAME, MB_OK);
        }
        return;
    }
    let restart = action == 52;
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
        ShellExecuteW(
            null_mut(),
            w!("open"),
            path.as_ptr(),
            if restart {
                w!("/r /t 0")
            } else {
                w!("/s /t 0")
            },
            null(),
            SW_HIDE,
        );
    }
}
unsafe fn settings() {
    leave();
    ShellExecuteW(
        null_mut(),
        w!("open"),
        w!("ms-settings:display"),
        null(),
        null(),
        SW_SHOWNORMAL,
    );
}
unsafe fn wheel(d: i32) {
    let state = ui();
    if !state.test && !inside() {
        return;
    }
    let t = GetTickCount64();
    if state.last_dismiss_wheel != 0 {
        if d < 0 && state.level == 0 && t - state.last_dismiss_wheel <= 430 {
            edit(|u| u.last_dismiss_wheel = t);
            return;
        }
        edit(|u| u.last_dismiss_wheel = 0);
    }
    if state.level < 0 || t - state.last_read > 3000 {
        read_level()
    }
    if ui().level < 0 {
        return;
    }
    let b = edit(|u| u.scroll.apply(d, t, u.level, u.step));
    if b == SHOW_POWER_MENU {
        if DISPLAYS.with_borrow_mut(|d| d.confirmed_read()) == Some(0) {
            popup(1)
        }
    } else if b != ui().level {
        let result = DISPLAYS.with_borrow_mut(|driver| driver.write(b));
        update(result);
        if result.is_none() {
            SetTimer(state.owner, 3, 350, None);
        }
    }
}
unsafe extern "system" fn proc(h: HWND, msg: u32, wp: usize, lp: isize) -> isize {
    let u = ui();
    if h == u.meter && msg == WM_PAINT {
        paint();
        return 0;
    }
    if h == u.pad {
        match msg {
            0x2a3 if u.active => {
                if !inside() {
                    leave()
                }
                return 0;
            }
            WM_MOUSEACTIVATE => return MA_NOACTIVATE as isize,
            WM_RBUTTONUP => {
                popup(0);
                return 0;
            }
            WM_LBUTTONUP => {
                settings();
                return 0;
            }
            WM_MOUSEWHEEL if u.active => {
                wheel((wp >> 16) as i16 as i32);
                return 0;
            }
            _ => {}
        }
    }
    if h == u.owner {
        if msg == u.shell_msg && msg != 0 {
            leave();
            add_tray();
            return 0;
        }
        match msg {
            DISPLAY_WRITE_DONE => {
                // A queued completion can arrive after selection or discovery.
                // Only harvest the currently owned worker and display.
                if let Some((confirmed, failed)) = DISPLAYS.with_borrow_mut(|d| d.harvest()) {
                    if failed {
                        read_level();
                        SetTimer(h, 3, 350, None);
                    } else {
                        update(confirmed);
                    }
                }
                return 0;
            }
            TRAY => {
                match lp as u32 & 0xffff {
                    WM_MOUSEMOVE | NIN_POPUPOPEN => hover(),
                    WM_LBUTTONUP => settings(),
                    WM_RBUTTONUP | WM_CONTEXTMENU | 0x401 => popup(0),
                    _ => {}
                }
                return 0;
            }
            WM_TIMER => {
                match wp {
                    1 if u.active => {
                        let r = area();
                        if !inside()
                            || r.map(rect_tuple) != Some(rect_tuple(u.rect))
                            || WindowFromPoint(cursor()) != u.pad
                        {
                            leave()
                        }
                    }
                    2 => add_tray(),
                    3 if !u.menu => {
                        KillTimer(h, 3);
                        leave();
                        detect();
                        flux::schedule();
                        idle()
                    }
                    5 => flux::schedule(),
                    6 => {
                        KillTimer(h, 6);
                        if !u.active && !u.menu {
                            release_unused_heap_pages();
                            SetProcessWorkingSetSize(GetCurrentProcess(), usize::MAX, usize::MAX);
                        }
                    }
                    _ => {}
                }
                return 0;
            }
            WM_POWERBROADCAST => {
                if wp == PBT_POWERSETTINGCHANGE as usize && lp != 0 {
                    let n = &*(lp as *const POWERBROADCAST_SETTING);
                    if n.PowerSetting.data1 == BRIGHT.data1
                        && n.PowerSetting.data2 == BRIGHT.data2
                        && n.PowerSetting.data3 == BRIGHT.data3
                        && n.PowerSetting.data4 == BRIGHT.data4
                        && n.DataLength >= 1
                        && DISPLAYS.with_borrow(|d| d.internal && d.selected.is_none())
                        && (!u.active || GetTickCount64() - u.scroll.last > 500)
                    {
                        update(Some(i32::from(n.Data[0])))
                    }
                }
                if wp == PBT_APMRESUMEAUTOMATIC as usize {
                    SetTimer(h, 3, 500, None);
                }
                return 1;
            }
            WM_TIMECHANGE => {
                flux::schedule();
                return 0;
            }
            WM_DISPLAYCHANGE => {
                leave();
                SetTimer(h, 3, 900, None);
                return 0;
            }
            WM_CLOSE | WM_ENDSESSION => {
                if msg == WM_CLOSE || wp != 0 {
                    flux::apply(0);
                    PostQuitMessage(0)
                }
                return 0;
            }
            _ => {}
        }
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
    let cmd = std::env::args_os()
        .nth(1)
        .and_then(|a| a.into_string().ok());
    if cmd.as_deref() == Some("--displays") {
        DISPLAYS.with_borrow_mut(|d| {
            d.discover();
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
        if test {
            w!(r"Local\BWTestWindow")
        } else {
            w!(r"Local\BrightWheelDesktop")
        },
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
        u.step = if [1, 2, 5, 10].contains(&pref) {
            pref
        } else {
            5
        };
    });
    DISPLAYS.with_borrow_mut(|d| d.init());
    read_level();
    let code = if test {
        self_test()
    } else {
        let note = RegisterPowerSettingNotification(owner, &BRIGHT, DEVICE_NOTIFY_WINDOW_HANDLE);
        edit(|u| u.flux = read_pref(w!("Flux"), 0) == 1);
        add_tray();
        flux::schedule();
        SetTimer(owner, 6, 8000, None);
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
    DISPLAYS.with_borrow_mut(|d| *d = Default::default());
    for h in [ui().pad, ui().meter, owner] {
        if !h.is_null() {
            DestroyWindow(h);
        }
    }
    for i in icons {
        DestroyIcon(i);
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
    let sign = if orig > 94 { -1 } else { 1 };
    SendMessageW(
        ui().pad,
        WM_MOUSEWHEEL,
        ((sign * 120) as u16 as usize) << 16,
        0,
    );
    Sleep(300);
    let after = DISPLAYS.with_borrow_mut(|d| d.diagnostic_read());
    for _ in 0..4 {
        SendMessageW(
            ui().pad,
            WM_MOUSEWHEEL,
            ((-sign * 30) as u16 as usize) << 16,
            0,
        );
    }
    Sleep(300);
    let restored = DISPLAYS.with_borrow_mut(|d| d.diagnostic_read());
    if restored != Some(orig) {
        DISPLAYS.with_borrow_mut(|d| {
            d.write(orig);
            d.diagnostic_read()
        });
    }
    let menu = build_menu(0);
    let short = build_menu(1);
    let more = build_menu(2);
    let displays = GetSubMenu(menu, 2);
    let menu_ok = GetMenuItemID(menu, 0) == 22
        && GetMenuItemID(menu, 1) == 21
        && !displays.is_null()
        && GetMenuState(displays, 25, MF_BYCOMMAND) != u32::MAX
        && GetMenuItemID(menu, 10) == 20
        && GetMenuItemID(menu, 11) == 23
        && GetMenuItemID(short, 0) == 51
        && GetMenuItemID(short, 1) == 50
        && GetMenuItemID(more, 0) == 52
        && GetMenuItemID(more, 1) == 53
        && GetMenuItemID(more, 2) == 50;
    DestroyMenu(short);
    DestroyMenu(more);
    DestroyMenu(menu);
    let warm = flux::apply(1000);
    let cool = flux::apply(-1000);
    let neutral = flux::apply(0);
    let filter = warm && cool && neutral;
    println!("Panel {orig} -> {after:?} -> {restored:?}. Menus {menu_ok}, color {filter}");
    if after == Some(orig + 5 * sign)
        && restored == Some(orig)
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
    fn gesture() {
        let mut s = Scroll::default();
        assert_eq!(s.apply(-60, 200, 0, 5), 0);
        assert_eq!(s.apply(-60, 500, 0, 5), 0);
        assert_eq!(s.apply(-59, 699, 0, 5), 0);
        assert_eq!(s.apply(-1, 700, 0, 5), SHOW_POWER_MENU);
        assert_eq!(s.apply(-120, 2500, 0, 5), 0);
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
