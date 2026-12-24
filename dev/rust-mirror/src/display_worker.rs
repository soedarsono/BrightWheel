//! Serializes external brightness writes. New input replaces the next pending write.
use super::*;
use std::{
    sync::{Arc, Mutex},
    thread::{self, JoinHandle},
};

pub(super) type WriteBrightness = unsafe extern "system" fn(HANDLE, u32) -> i32;

struct Burst {
    pending: Option<u32>,
    confirmed: u32,
    failed: bool,
    done: bool,
}

pub(super) struct Worker {
    state: Arc<Mutex<Burst>>,
    thread: JoinHandle<()>,
}

impl Worker {
    // The owner must join this thread before releasing either the physical
    // monitor handle or the library that supplies the write function.
    pub(super) unsafe fn start(
        handle: HANDLE,
        write: WriteBrightness,
        owner: HWND,
        confirmed: u32,
        target: u32,
    ) -> Option<Self> {
        let state = Arc::new(Mutex::new(Burst {
            pending: Some(target),
            confirmed,
            failed: false,
            done: false,
        }));
        let shared = Arc::clone(&state);
        let handle = handle as usize;
        let owner = owner as usize;
        let thread = thread::Builder::new()
            .name("brightness-ddc".into())
            .spawn(move || {
                let mut burst = shared.lock().unwrap();
                while let Some(raw) = burst.pending.take() {
                    if raw == burst.confirmed && !burst.failed {
                        continue;
                    }
                    drop(burst);
                    let ok = write(handle as HANDLE, raw) != 0;
                    burst = shared.lock().unwrap();
                    burst.failed = !ok;
                    if ok {
                        burst.confirmed = raw;
                    }
                }
                burst.done = true;
                drop(burst);
                if owner != 0 {
                    PostMessageW(owner as HWND, DISPLAY_WRITE_DONE, 0, 0);
                }
            })
            .ok()?;
        Some(Self { state, thread })
    }

    pub(super) fn replace_pending(&self, target: u32) -> bool {
        let mut state = self.state.lock().unwrap();
        if state.done {
            return false;
        }
        state.pending = Some(target);
        true
    }

    pub(super) fn done(&self) -> bool {
        self.state.lock().unwrap().done
    }

    pub(super) fn finish(self, cancel_pending: bool) -> (u32, bool) {
        // During a selection change or teardown only an in-flight call may finish.
        if cancel_pending {
            self.state.lock().unwrap().pending = None;
        }
        self.thread.join().expect("DDC worker panicked");
        let state = self.state.lock().unwrap();
        (state.confirmed, state.failed)
    }
}
