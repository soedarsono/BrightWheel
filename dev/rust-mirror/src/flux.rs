//! Local tint schedule and ownership of the desktop color filter.
use super::*;

mod desktop_color;
#[cfg(test)]
mod tests;

type Matrix = [f32; 25];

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
    let k = k as f32;
    if k > 0. {
        m[6] -= 0.17 * k / 1000.;
        m[12] -= 0.42 * k / 1000.
    } else {
        m[0] += 0.055 * k / 1000.;
        m[6] += 0.025 * k / 1000.
    }
    m
}

// Keep the Win32 ABI separate so failure tests never modify the desktop.
trait Session: Sized {
    fn load(backend: Backend) -> Option<Self>;
    fn start(&mut self) -> bool;
    fn stop(&mut self) -> bool;
    fn read(&self) -> Option<Matrix>;
    fn write(&self, matrix: &Matrix) -> bool;
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Backend {
    User32,
    Magnification,
}

enum Failure {
    Occupied,
    Unverified,
}

struct Filter<S: Session> {
    session: Option<S>,
    backend: Backend,
    close_pending: bool,
    // Rebuild matrices from their strengths instead of storing two 100-byte copies.
    confirmed: i32,
    pending: i32,
}

impl<S: Session> Filter<S> {
    const fn new(backend: Backend) -> Self {
        Self {
            session: None,
            backend,
            close_pending: false,
            confirmed: 0,
            pending: 0,
        }
    }

    fn release(&mut self) -> bool {
        if self.session.as_mut().is_some_and(|s| !s.stop()) {
            self.backend = Backend::Magnification;
            self.close_pending = true;
            return false;
        }
        self.close_pending = false;
        self.session = None;
        true
    }

    // Accept an unconfirmed write only if the next read sees exactly that tint.
    // Another program may have changed the desktop during the handoff.
    fn reconcile(&mut self) -> Result<(), Failure> {
        let current = self
            .session
            .as_ref()
            .and_then(S::read)
            .ok_or(Failure::Unverified)?;
        let pending = std::mem::take(&mut self.pending);
        if current == tint(0) {
            self.confirmed = 0;
        } else if pending != 0 && current == tint(pending) {
            self.confirmed = pending;
        } else if self.confirmed == 0 || current != tint(self.confirmed) {
            self.confirmed = 0;
            return Err(Failure::Occupied);
        }
        Ok(())
    }

    fn update(&mut self, k: i32) -> Result<(), Failure> {
        if self.session.is_none() {
            self.session = S::load(self.backend);
        }
        if !self.session.as_mut().is_some_and(S::start) {
            return Err(Failure::Unverified);
        }
        self.reconcile()?;
        if self.confirmed == k {
            return Ok(());
        }
        if !self.session.as_ref().is_some_and(|s| s.write(&tint(k))) {
            return Err(Failure::Unverified);
        }
        self.pending = k;
        self.reconcile()?;
        if self.confirmed != k {
            return Err(Failure::Unverified);
        }
        Ok(())
    }

    fn apply(&mut self, k: i32, retain: bool) -> bool {
        if self.close_pending && !self.release() {
            return false;
        }
        if k != 0 || self.confirmed != 0 || self.pending != 0 {
            loop {
                match self.update(k) {
                    Ok(()) => break,
                    Err(Failure::Occupied) if k == 0 => break,
                    Err(Failure::Unverified) if self.backend == Backend::User32 => {
                        // Switch only once. Never start a second session before cleanup.
                        self.backend = Backend::Magnification;
                        if !self.release() {
                            return false;
                        }
                    }
                    Err(_) => return false,
                }
            }
        }
        k != 0 || retain || self.release()
    }
}

impl<S: Session> Drop for Filter<S> {
    fn drop(&mut self) {
        if !self.apply(0, false) {
            self.release();
        }
    }
}

thread_local! {
    static FILTER: RefCell<Filter<desktop_color::Native>> = const {
        RefCell::new(Filter::new(Backend::User32))
    };
}

pub fn apply(k: i32) -> bool {
    FILTER.with_borrow_mut(|f| f.apply(k, false))
}

pub fn time() -> (i32, u32) {
    let mut t = SYSTEMTIME::default();
    unsafe { GetLocalTime(&mut t) };
    (
        60 * i32::from(t.wHour) + i32::from(t.wMinute),
        u32::from(t.wSecond) * 1000 + u32::from(t.wMilliseconds),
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
    let (m, elapsed_ms) = time();
    let k = strength(m);
    // Keep an existing session through the single neutral minute at 06:30.
    let paused = !FILTER.with_borrow_mut(|f| f.apply(k, m == 390));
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
            delay as u32 * 60000 - elapsed_ms
        },
        None,
    );
}
