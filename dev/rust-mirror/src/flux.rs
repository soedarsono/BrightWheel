//! Local tint schedule and ownership of the desktop color filter.
use super::*;
type Matrix = [f32; 25];
type Get = unsafe extern "system" fn(*mut Matrix) -> i32;
type Set = unsafe extern "system" fn(*const Matrix) -> i32;
type Switch = unsafe extern "system" fn() -> i32;
pub fn strength(m: i32) -> i32 {
    match m {
        0..270 => 1000,
        270..390 => (390 - m) * 1000 / 120,
        390..420 => -(m - 390) * 1000 / 30,
        420..480 => -1000,
        480..540 => -(540 - m) * 1000 / 60,
        540..1050 => 0,
        1050..1140 => (m - 1050) * 1000 / 90,
        _ => 1000,
    }
}
fn tint(k: i32) -> Matrix {
    let mut m = [0.; 25];
    for i in 0..5 {
        m[i * 6] = 1.
    }
    let k = k as f32 / 1000.;
    if k > 0. {
        m[6] -= 0.17 * k;
        m[12] -= 0.42 * k
    } else {
        m[0] += 0.055 * k;
        m[6] += 0.025 * k
    }
    m
}
pub struct Filter {
    _module: Library,
    start: Switch,
    initialized: bool,
    read: Get,
    set: Set,
    stop: Switch,
    applied: Option<Matrix>,
}
impl Filter {
    unsafe fn open() -> Option<Self> {
        let lib = Library::open(w!("Magnification.dll"))?;
        let start: Switch = lib.get(c"MagInitialize")?;
        let read = lib.get(c"MagGetFullscreenColorEffect")?;
        let set = lib.get(c"MagSetFullscreenColorEffect")?;
        let stop = lib.get(c"MagUninitialize")?;
        Some(Self {
            _module: lib,
            start,
            initialized: false,
            read,
            set,
            stop,
            applied: None,
        })
    }
    unsafe fn apply(&mut self, k: i32) -> bool {
        if !self.initialized {
            if k == 0 {
                return true;
            }
            self.initialized = (self.start)() != 0;
            if !self.initialized {
                return false;
            }
        }
        let mut current = [0.; 25];
        if (self.read)(&mut current) == 0 {
            return false;
        }
        if self.applied != Some(current) {
            self.applied = None;
            if current != tint(0) {
                return k == 0;
            }
        }
        let next = tint(k);
        if current == next {
            return true;
        }
        if (self.set)(&next) == 0 {
            return false;
        }
        self.applied = (k != 0).then_some(next);
        (self.read)(&mut current) != 0 && current == next
    }
}
impl Drop for Filter {
    fn drop(&mut self) {
        unsafe {
            if self.applied.is_some() {
                self.apply(0);
            }
            if self.initialized {
                (self.stop)();
            }
        }
    }
}
pub unsafe fn apply(k: i32) -> bool {
    FILTER.with_borrow_mut(|f| {
        if f.is_none() && k != 0 {
            *f = Filter::open();
        }
        let Some(api) = f.as_mut() else { return k == 0 };
        let success = api.apply(k);
        // Reuse the session while paused. Restarting it on every retry raises resident RAM.
        if success && k == 0 {
            f.take();
        }
        success
    })
}
thread_local! {
    static FILTER: RefCell<Option<Filter>> = const { RefCell::new(None) };
}
pub fn time() -> (i32, u32) {
    let mut t = SYSTEMTIME::default();
    unsafe { GetLocalTime(&mut t) };
    (
        60 * i32::from(t.wHour) + i32::from(t.wMinute),
        u32::from(t.wSecond),
    )
}
pub unsafe fn schedule() {
    let u = ui();
    KillTimer(u.owner, 5);
    if !u.flux {
        edit(|u| u.paused = false);
        if !apply(0) {
            SetTimer(u.owner, 5, 60000, None);
        }
        return;
    }
    let (m, sec) = time();
    let k = strength(m);
    let paused = !apply(k);
    edit(|u| u.paused = paused);
    let delay = (1..30)
        .find(|n| strength((m + n) % 1440) != k)
        .unwrap_or(30);
    SetTimer(
        u.owner,
        5,
        if paused {
            60000
        } else {
            delay as u32 * 60000 - sec * 1000
        },
        None,
    );
}
