//! Simulate failed reads, interrupted cleanup and unrelated desktop filters.
use super::*;

#[derive(Default)]
struct Screen {
    tint: i32,
    reads: u32,
    writes: u32,
    fail_read: u32,
    busy: bool,
    reject: bool,
    ignore: bool,
    foreign: bool,
    block_standard: bool,
    loads: u32,
}

thread_local! {
    static SCREEN: RefCell<Screen> = RefCell::new(Screen::default());
}

struct Fake(Backend);

impl Session for Fake {
    fn load(backend: Backend) -> Option<Self> {
        SCREEN.with_borrow_mut(|s| s.loads += 1);
        Some(Self(backend))
    }

    fn start(&mut self) -> bool {
        self.0 == Backend::User32 || !SCREEN.with_borrow(|s| s.block_standard)
    }

    fn stop(&mut self) -> bool {
        SCREEN.with_borrow_mut(|s| {
            if s.foreign {
                s.tint = -51;
            }
            !s.busy
        })
    }

    fn read(&self) -> Option<Matrix> {
        SCREEN.with_borrow_mut(|s| {
            s.reads += 1;
            (s.reads != s.fail_read).then(|| tint(s.tint))
        })
    }

    fn write(&self, m: &Matrix) -> bool {
        SCREEN.with_borrow_mut(|s| {
            s.writes += 1;
            if self.0 == Backend::User32 && s.reject {
                return false;
            }
            if self.0 == Backend::Magnification || !s.ignore {
                s.tint = (-1000..=1000).find(|&k| tint(k) == *m).unwrap();
            }
            true
        })
    }
}

fn filter() -> Filter<Fake> {
    SCREEN.set(Screen::default());
    Filter::new(Backend::User32)
}

#[test]
fn neutral_minute_reuses_only_an_existing_session() {
    let mut f = filter();
    assert!(f.apply(0, true) && f.session.is_none());
    for k in [8, 8, 0, -33] {
        assert!(f.apply(k, true));
    }
    assert!(f.apply(0, false) && f.session.is_none());
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.writes, s.tint), (1, 4, 0)));
}

#[test]
fn lost_readback_verifies_before_retry() {
    let mut f = filter();
    SCREEN.with_borrow_mut(|s| s.fail_read = 2);
    assert!(f.apply(700, false));
    assert_eq!((f.confirmed, f.pending), (700, 0));
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.writes), (2, 1)));
    assert!(f.apply(0, false) && f.apply(-400, false));
    assert!(f.backend == Backend::Magnification);
}

#[test]
fn failed_start_preserves_pending_tint_for_restoration() {
    let mut f = filter();
    SCREEN.with_borrow_mut(|s| {
        s.fail_read = 2;
        s.block_standard = true;
    });
    assert!(!f.apply(480, false));
    assert_eq!((f.confirmed, f.pending), (0, 480));
    SCREEN.with_borrow_mut(|s| s.block_standard = false);
    assert!(f.apply(0, false));
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.tint), (2, 0)));
}

#[test]
fn rejected_restoration_waits_for_cleanup() {
    let mut f = filter();
    assert!(f.apply(500, false));
    SCREEN.with_borrow_mut(|s| {
        s.busy = true;
        s.reject = true;
    });
    assert!(!f.apply(0, false) && !f.apply(0, false));
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.writes), (1, 2)));
    SCREEN.with_borrow_mut(|s| s.busy = false);
    assert!(f.apply(0, false));
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.tint), (2, 0)));
}

#[test]
fn stale_success_switches_backend() {
    let mut f = filter();
    assert!(f.apply(250, false));
    SCREEN.with_borrow_mut(|s| s.ignore = true);
    assert!(f.apply(-900, false));
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.tint), (2, -900)));
}

#[test]
fn foreign_filter_survives_handoff_retries_and_exit() {
    let mut f = filter();
    SCREEN.with_borrow_mut(|s| {
        s.fail_read = 2;
        s.foreign = true;
    });
    assert!(!f.apply(550, false));
    for _ in 0..100 {
        assert!(!f.apply(-51, false));
    }
    drop(f);
    SCREEN.with_borrow(|s| assert_eq!((s.loads, s.writes, s.tint), (2, 1, -51)));
}
