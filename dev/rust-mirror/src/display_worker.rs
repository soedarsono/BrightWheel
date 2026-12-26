//! One on-demand thread owns the physical monitors during blocking DDC calls.
use super::display::{Inventory, Reading, Snapshot};
use super::*;
use std::sync::{Arc, Mutex};

pub(super) type WriteBrightness = unsafe extern "system" fn(HANDLE, u32) -> i32;

pub(super) enum Request {
    Discover,
    Read(usize),
    ConfirmMinimum(usize),
    Write(usize, u32),
}

pub(super) enum Response {
    Discovered(Vec<Snapshot>),
    Sample { index: usize, reading: Option<Reading>, check_minimum: bool },
}

impl Request {
    fn execute(self, devices: &mut Inventory) -> Response {
        let index = match self {
            Self::Discover => return Response::Discovered(devices.discover()),
            Self::Write(index, _) | Self::Read(index) | Self::ConfirmMinimum(index) => index,
        };
        let reading = match self {
            Self::Write(_, raw) => devices.write(index, raw).or_else(|| devices.read(index)),
            _ => devices.read(index),
        };
        Response::Sample { index, reading, check_minimum: matches!(self, Self::ConfirmMinimum(_)) }
    }
}

#[derive(Default)]
struct State {
    devices: Inventory,
    pending: Option<Request>,
    response: Option<Response>,
    running: bool,
    publish: bool,
}

#[derive(Default)]
pub(super) struct Worker {
    // Allocate only on the first external query. The UI never holds this lock
    // across a monitor command, even when a disconnected device stops replying.
    state: Option<Arc<Mutex<State>>>,
    thread: Option<std::thread::JoinHandle<()>>,
}

impl Worker {
    pub(super) fn submit(&mut self, request: Request) -> bool {
        let shared = self.state.get_or_insert_with(Default::default);
        let mut state = shared.lock().unwrap();
        state.pending = Some(request);
        state.response = None;
        state.publish = true;
        if state.running {
            return true;
        }
        let owner = ui().owner as usize;
        let shared = Arc::clone(shared);
        let launched = std::thread::Builder::new().spawn(move || {
            let mut state = shared.lock().unwrap();
            let mut devices = std::mem::take(&mut state.devices);
            while let Some(request) = state.pending.take() {
                // Keep the handles, release the lock. The UI can now replace the
                // pending target even if this driver call takes hundreds of ms.
                drop(state);
                let result = request.execute(&mut devices);
                state = shared.lock().unwrap();
                // A newer target supersedes this result. A display switch cancels it.
                if state.pending.is_none() && state.publish {
                    state.response = Some(result);
                }
            }
            state.devices = devices;
            state.running = false;
            if owner != 0 && state.response.is_some() {
                unsafe {
                    if PostMessageW(owner as HWND, DISPLAY_DONE, 0, 0) == 0 {
                        // Match the native worker if the posted-message queue is full.
                        SendNotifyMessageW(owner as HWND, DISPLAY_DONE, 0, 0);
                    }
                }
            }
        });
        self.thread = launched.ok();
        state.running = self.thread.is_some();
        if !state.running {
            state.pending = None;
        }
        state.running
    }

    pub(super) fn busy(&self) -> bool {
        self.state.as_ref().is_some_and(|s| {
            let state = s.lock().unwrap();
            state.running || state.response.is_some()
        })
    }

    pub(super) fn poll(&mut self) -> Option<Response> {
        let response = self.state.as_ref()?.lock().unwrap().response.take()?;
        self.thread.take();
        Some(response)
    }

    pub(super) fn cancel_pending(&self) {
        if let Some(shared) = &self.state {
            let mut state = shared.lock().unwrap();
            state.pending = None;
            state.response = None;
            state.publish = false;
        }
    }

    pub(super) fn shutdown(&mut self) -> Option<std::thread::JoinHandle<()>> {
        self.cancel_pending();
        self.state.take();
        self.thread.take()
    }

    #[cfg(test)]
    pub(super) fn has_response(&self) -> bool {
        self.state.as_ref().is_some_and(|state| state.lock().unwrap().response.is_some())
    }

    #[cfg(test)]
    pub(super) fn fake(devices: Inventory) -> Self {
        let state = State { devices, ..Default::default() };
        Self { state: Some(Arc::new(Mutex::new(state))), thread: None }
    }
}
