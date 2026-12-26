//! Built-in LCD control, DDC/CI discovery and percent-to-hardware conversion.
use super::display_worker::{Request, Response, Worker, WriteBrightness};
use super::*;
use std::os::windows::io::{AsRawHandle, FromRawHandle, OwnedHandle};
use windows_sys::Win32::Devices::Display::{
    DISPLAYPOLICY_AC, DISPLAYPOLICY_DC, DISPLAY_BRIGHTNESS, IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS,
    IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS, IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS, PHYSICAL_MONITOR,
};
use windows_sys::Win32::{Storage::FileSystem::*, System::IO::DeviceIoControl};
type Count = unsafe extern "system" fn(HMONITOR, *mut u32) -> i32;
type Enumerate = unsafe extern "system" fn(HMONITOR, u32, *mut PHYSICAL_MONITOR) -> i32;
type Read = unsafe extern "system" fn(HANDLE, *mut u32, *mut u32, *mut u32) -> i32;
type Close = unsafe extern "system" fn(HANDLE) -> i32;
struct Api {
    _dll: Library,
    count: Count,
    enumerate: Enumerate,
    read: Read,
    write: WriteBrightness,
    close: Close,
}
impl Api {
    unsafe fn open() -> Option<Self> {
        let lib = Library::open(w!("Dxva2.dll"))?;
        Some(Self {
            count: lib.get(c"GetNumberOfPhysicalMonitorsFromHMONITOR")?,
            enumerate: lib.get(c"GetPhysicalMonitorsFromHMONITOR")?,
            read: lib.get(c"GetMonitorBrightness")?,
            write: lib.get(c"SetMonitorBrightness")?,
            close: lib.get(c"DestroyPhysicalMonitor")?,
            _dll: lib,
        })
    }
}
struct Monitor {
    handle: HANDLE,
    close: Close,
    info: Snapshot,
}
#[derive(Clone)]
pub(super) struct Snapshot {
    pub label: Vec<u16>,
    key: String,
    pub reading: Option<Reading>,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub(super) struct Reading {
    low: u32,
    value: u32,
    high: u32,
}

impl Reading {
    fn level(self) -> Option<i32> {
        percent(self.low, self.value, self.high)
    }

    fn target(self, p: i32) -> Option<u32> {
        let current = self.level()?;
        let mut raw = self.low
            + ((u64::from(self.high - self.low) * p.clamp(0, 100) as u64 + 50) / 100) as u32;
        if raw == self.value {
            if p > current && raw < self.high {
                raw += 1;
            }
            if p < current && raw > self.low {
                raw -= 1;
            }
        }
        Some(raw)
    }
}
impl Drop for Monitor {
    fn drop(&mut self) {
        unsafe {
            (self.close)(self.handle);
        }
    }
}
// Drop all monitor handles before releasing the DLL containing their close function.
#[derive(Default)]
pub(super) struct Inventory {
    monitors: Vec<Monitor>,
    api: Option<Api>,
}
// Only the owner of an Inventory uses its Win32 handles. DDC and loader handles
// are process-wide. The worker transfers exclusive ownership under its mutex.
unsafe impl Send for Inventory {}

// A slow DDC/CI read can span several wheel events. Store the effect of the
// gesture on 0 and 100 as well as the net change. At 100, +5 then -5 must
// produce 95, even though the net change is zero. No event queue is needed.
#[derive(Default)]
pub(super) struct PendingSteps {
    offset: i32,
    floor: i32,
    headroom: i32,
    pub last_step_down: bool,
}
impl PendingSteps {
    fn add(&mut self, change: i32) {
        self.offset = (self.offset + change).clamp(-100, 100);
        self.floor = (self.floor + change).clamp(0, 100);
        self.headroom = (self.headroom - change).clamp(0, 100);
        self.last_step_down = change < 0;
    }
    pub fn apply(&self, actual: i32) -> i32 {
        (actual + self.offset).clamp(self.floor, 100 - self.headroom)
    }
}

#[derive(Default)]
pub(super) struct Displays {
    worker: Worker,
    monitors: Vec<Snapshot>,
    diagnostics: Option<Inventory>,
    lcd: Option<OwnedHandle>,
    steps: Option<u128>,
    pub internal: bool,
    pub selected: Option<usize>,
    preferred: Option<String>,
    pub rescan: bool,
    // Some(empty) means the read is still in flight, even after leaving the icon.
    pending: Option<PendingSteps>,
    pub known: bool,
    pub scanning: bool,
}
pub fn percent(low: u32, v: u32, high: u32) -> Option<i32> {
    if high <= low || v < low || v > high {
        return None;
    }
    let range = u64::from(high - low);
    Some(((u64::from(v - low) * 100 + range / 2) / range) as i32)
}
unsafe fn open_panel() -> Option<OwnedHandle> {
    let h = CreateFileW(
        w!(r"\\.\LCD"),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        null(),
        OPEN_EXISTING,
        0,
        null_mut(),
    );
    (h != INVALID_HANDLE_VALUE).then(|| OwnedHandle::from_raw_handle(h))
}

unsafe fn supported_levels(h: HANDLE) -> u128 {
    let mut values = [0u8; 256];
    let mut n = 0;
    let ok = DeviceIoControl(
        h,
        IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS,
        null(),
        0,
        values.as_mut_ptr().cast(),
        values.len() as u32,
        &mut n,
        null_mut(),
    );
    if ok == 0 || n as usize > values.len() {
        return 0;
    }
    values[..n as usize].iter().filter(|&&v| v <= 100).fold(0u128, |bits, &v| bits | (1u128 << v))
}
// Stay in the requested direction. Break ties by moving farther from the
// current level so a small scroll can still advance a coarse panel.
fn nearest_level(levels: u128, current: i32, target: i32) -> i32 {
    if levels == 0 || target == current || levels & (1u128 << target) != 0 {
        return target;
    }
    (0i32..=100)
        .filter(|&v| {
            levels & (1u128 << v) != 0 && (v - current).signum() == (target - current).signum()
        })
        .min_by_key(|&v| ((v - target).abs(), -(v - current).abs()))
        .unwrap_or(current)
}

unsafe fn panel(h: HANDLE, target: Option<i32>) -> Option<i32> {
    let mut d = DISPLAY_BRIGHTNESS::default();
    let bytes = size_of_val(&d) as u32;
    let mut n = 0;
    let ok = DeviceIoControl(
        h,
        IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS,
        null(),
        0,
        (&mut d as *mut DISPLAY_BRIGHTNESS).cast(),
        bytes,
        &mut n,
        null_mut(),
    ) != 0
        && n >= bytes;
    if !ok {
        return None;
    }
    let ac = match u32::from(d.ucDisplayPolicy) {
        DISPLAYPOLICY_AC => true,
        DISPLAYPOLICY_DC => false,
        _ => {
            let mut s = SYSTEM_POWER_STATUS::default();
            GetSystemPowerStatus(&mut s) != 0 && s.ACLineStatus == 1
        }
    };
    let level = if ac { &mut d.ucACBrightness } else { &mut d.ucDCBrightness };
    let Some(v) = target else {
        return (*level <= 100).then_some(i32::from(*level));
    };
    *level = u8::try_from(v).ok().filter(|v| *v <= 100)?;
    d.ucDisplayPolicy = if ac { DISPLAYPOLICY_AC } else { DISPLAYPOLICY_DC } as u8;
    (DeviceIoControl(
        h,
        IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS,
        (&d as *const DISPLAY_BRIGHTNESS).cast(),
        bytes,
        null_mut(),
        0,
        &mut n,
        null_mut(),
    ) != 0)
        .then_some(v)
}
unsafe extern "system" fn collect(m: HMONITOR, _: HDC, _: *mut RECT, ctx: isize) -> i32 {
    let state = &mut *(ctx as *mut Inventory);
    let api = state.api.as_ref().unwrap();
    let mut info = MONITORINFOEXW::default();
    info.monitorInfo.cbSize = size_of::<MONITORINFOEXW>() as u32;
    let mut count = 0;
    if GetMonitorInfoW(m, &mut info.monitorInfo) == 0
        || (api.count)(m, &mut count) == 0
        || count > 256
        || count == 0
    {
        return 1;
    }
    let mut list = vec![PHYSICAL_MONITOR::default(); count as usize];
    if (api.enumerate)(m, count, list.as_mut_ptr()) == 0 {
        return 1;
    }
    for (i, physical) in list.into_iter().enumerate() {
        let h = physical.hPhysicalMonitor;
        let (mut low, mut value, mut high) = (0, 0, 0);
        if (api.read)(h, &mut low, &mut value, &mut high) == 0
            || percent(low, value, high).is_none()
        {
            (api.close)(h);
            continue;
        }
        let desc = physical.szPhysicalMonitorDescription;
        let label = string(&desc).replace('&', "&&");
        let mut dev =
            DISPLAY_DEVICEW { cb: size_of::<DISPLAY_DEVICEW>() as u32, ..Default::default() };
        EnumDisplayDevicesW(
            info.szDevice.as_ptr(),
            i as u32,
            &mut dev,
            EDD_GET_DEVICE_INTERFACE_NAME,
        );
        let mut key = string(&dev.DeviceID);
        if key.is_empty() {
            key = format!("{}/{}", string(&info.szDevice), i)
        }
        state.monitors.push(Monitor {
            handle: h,
            close: api.close,
            info: Snapshot {
                label: wide(&format!(
                    "{} ({})",
                    if label.is_empty() { "Monitor" } else { &label },
                    state.monitors.len() + 1
                )),
                key,
                reading: Some(Reading { low, value, high }),
            },
        });
    }
    1
}
impl Inventory {
    pub(super) fn discover(&mut self) -> Vec<Snapshot> {
        self.monitors.clear();
        unsafe {
            if self.api.is_none() {
                self.api = Api::open();
            }
            if self.api.is_some() {
                EnumDisplayMonitors(null_mut(), null(), Some(collect), self as *mut _ as isize);
            }
        }
        if self.monitors.is_empty() {
            self.api = None;
            self.monitors.shrink_to_fit();
        }
        self.monitors
            .iter_mut()
            .map(|m| Snapshot {
                key: std::mem::take(&mut m.info.key),
                label: std::mem::take(&mut m.info.label),
                reading: m.info.reading,
            })
            .collect()
    }
    pub(super) fn read(&mut self, index: usize) -> Option<Reading> {
        let m = self.monitors.get_mut(index)?;
        let mut r = Reading { low: 0, value: 0, high: 0 };
        if unsafe { (self.api.as_ref()?.read)(m.handle, &mut r.low, &mut r.value, &mut r.high) }
            == 0
        {
            return None;
        }
        r.level()?;
        m.info.reading = Some(r);
        Some(r)
    }
    pub(super) fn write(&mut self, index: usize, raw: u32) -> Option<Reading> {
        let m = self.monitors.get_mut(index)?;
        let r = m.info.reading.as_mut()?;
        if !(r.low..=r.high).contains(&raw)
            || unsafe { (self.api.as_ref()?.write)(m.handle, raw) } == 0
        {
            return None;
        }
        r.value = raw;
        Some(*r)
    }
}

impl Displays {
    fn replace(&mut self, monitors: Vec<Snapshot>) {
        self.selected = if let Some(key) = &self.preferred {
            monitors.iter().position(|m| &m.key == key)
        } else {
            (!self.internal && !monitors.is_empty()).then_some(0)
        };
        if self.selected.is_some() {
            self.preferred = None;
        }
        self.monitors = monitors;
        self.known = true;
        self.scanning = false;
    }
    pub fn busy(&self) -> bool {
        self.scanning || self.worker.busy()
    }
    pub fn using_panel(&self) -> bool {
        self.internal && self.selected.is_none() && self.preferred.is_none()
    }
    pub fn release_panel(&mut self) {
        self.lcd = None;
        self.steps = None;
    }
    fn panel_handle(&mut self) -> Option<HANDLE> {
        if self.lcd.is_none() {
            self.lcd = unsafe { open_panel() };
        }
        Some(self.lcd.as_ref()?.as_raw_handle())
    }
    unsafe fn access_panel(&mut self, target: Option<i32>) -> Option<i32> {
        let result = panel(self.panel_handle()?, target);
        if result.is_none() {
            // Reopen on the next request. A failed write must never be replayed.
            self.release_panel();
        }
        result
    }
    pub unsafe fn refresh_panel(&mut self) {
        self.release_panel();
        self.internal = self.access_panel(None).is_some();
    }
    pub unsafe fn init(&mut self, diagnostic: bool) -> bool {
        self.refresh_panel();
        if diagnostic {
            let mut devices = Inventory::default();
            self.replace(devices.discover());
            self.diagnostics = Some(devices);
            return true;
        }
        if self.scanning || self.preferred.is_some() || !self.monitors.is_empty() || !self.internal
        {
            return self.discover();
        }
        self.known = false;
        true
    }
    pub fn discover(&mut self) -> bool {
        if self.scanning {
            self.rescan = true;
            return true;
        }
        if !self.worker.submit(Request::Discover) {
            return false;
        }
        // Keep the disconnected monitor's identity across retries. A pending
        // gesture must never be redirected to a different screen.
        if let Some(i) = self.selected.take() {
            self.preferred = Some(std::mem::take(&mut self.monitors[i].key));
        }
        self.pending = None;
        self.monitors = Vec::new();
        self.scanning = true;
        true
    }
    pub fn labels(&self) -> impl Iterator<Item = &[u16]> {
        self.monitors.iter().map(|m| m.label.as_slice())
    }
    pub fn select(&mut self, display: Option<usize>) {
        self.preferred = None;
        if !self.scanning && self.selected != display {
            self.worker.cancel_pending();
            self.pending = None;
            self.selected = display;
            if let Some(i) = display {
                if self.worker.submit(Request::Read(i)) {
                    self.pending = Some(PendingSteps::default());
                } else {
                    self.monitors[i].reading = None;
                }
            }
        }
    }
    pub fn current(&self) -> Option<Reading> {
        self.monitors.get(self.selected?)?.reading
    }
    pub fn poll(&mut self) -> Option<Response> {
        self.worker.poll()
    }
    pub fn apply_result(&mut self, response: Response) -> bool {
        match response {
            Response::Discovered(monitors) => self.replace(monitors),
            Response::Sample { index, reading, .. } => {
                if self.selected != Some(index) || self.scanning {
                    return false;
                }
                self.monitors[index].reading = reading;
            }
        }
        true
    }
    pub fn external_level(&self) -> Option<i32> {
        self.current()?.level()
    }
    pub unsafe fn read(&mut self) -> Option<i32> {
        if let Some(i) = self.selected {
            if let Some(devices) = self.diagnostics.as_mut() {
                self.monitors[i].reading = devices.read(i);
            } else if !self.busy() {
                if !self.worker.submit(Request::Read(i)) {
                    return None;
                }
                self.pending = Some(PendingSteps::default());
            }
            self.external_level()
        } else if self.using_panel() {
            self.access_panel(None)
        } else {
            None
        }
    }
    pub fn read_pending(&self) -> bool {
        self.pending.is_some()
    }
    pub fn defer(&mut self, change: i32) {
        if let Some(steps) = &mut self.pending {
            steps.add(change);
        }
    }
    pub fn cancel_steps(&mut self) {
        if self.read_pending() {
            self.pending = Some(PendingSteps::default());
        }
    }
    pub fn take_steps(&mut self) -> Option<PendingSteps> {
        self.pending.take()
    }
    pub fn rounded_above_min(&self) -> bool {
        self.current().is_some_and(|r| r.value > r.low && r.level() == Some(0))
    }
    pub fn confirm_minimum(&mut self) -> bool {
        self.selected
            .is_some_and(|i| !self.busy() && self.worker.submit(Request::ConfirmMinimum(i)))
    }
    pub fn at_min(&self) -> bool {
        self.current().is_some_and(|r| r.value == r.low)
    }
    fn target(&mut self, current: i32, p: i32) -> Option<u32> {
        if self.selected.is_some() {
            return self.current()?.target(p);
        }
        let h = self.panel_handle()?;
        let levels = *self.steps.get_or_insert_with(|| unsafe { supported_levels(h) });
        Some(nearest_level(levels, current, p) as u32)
    }
    pub unsafe fn write(&mut self, current: i32, p: i32) -> Option<i32> {
        if self.scanning && self.selected.is_some() {
            return self.external_level();
        }
        let raw = self.target(current, p)?;
        if let Some(i) = self.selected {
            if let Some(devices) = self.diagnostics.as_mut() {
                self.monitors[i].reading = Some(devices.write(i, raw)?);
            } else {
                if !self.worker.submit(Request::Write(i, raw)) {
                    return None;
                }
                self.monitors[i].reading.as_mut()?.value = raw;
            }
            self.external_level()
        } else if self.using_panel() {
            if raw as i32 == current {
                Some(current)
            } else {
                self.access_panel(Some(raw as i32))
            }
        } else {
            None
        }
    }
    pub fn diagnostic_target(&mut self, current: i32, delta: i32) -> Option<i32> {
        let raw = self.target(current, (current + delta).clamp(0, 100))?;
        if let Some(r) = self.current() {
            percent(r.low, raw, r.high)
        } else {
            Some(raw as i32)
        }
    }
    pub unsafe fn restore(&mut self, orig: i32, raw: Option<Reading>) -> bool {
        if let (Some(i), Some(devices), Some(raw)) = (self.selected, self.diagnostics.as_mut(), raw)
        {
            if devices.read(i) == Some(raw) {
                return true;
            }
            return devices.write(i, raw.value).is_some() && devices.read(i) == Some(raw);
        }
        self.access_panel(None) == Some(orig)
            || (self.access_panel(Some(orig)).is_some() && self.access_panel(None) == Some(orig))
    }
    pub fn release(&mut self) -> Option<std::thread::JoinHandle<()>> {
        self.release_panel();
        self.worker.shutdown()
    }
    pub fn report(&self) {
        println!(
            "Built-in brightness: {}\nPhysical displays exposing DDC/CI brightness: {}",
            if self.internal { "available" } else { "unavailable" },
            self.monitors.len()
        );
        for (i, m) in self.monitors.iter().enumerate() {
            if let Some(r) = m.reading {
                println!("Display {}: range {}..{}, current {}", i + 1, r.low, r.high, r.value)
            }
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU32, Ordering};
    use std::time::{Duration, Instant};
    static HARDWARE: AtomicU32 = AtomicU32::new(6);
    static WRITES: AtomicU32 = AtomicU32::new(0);
    static FAIL: AtomicU32 = AtomicU32::new(7);
    static HOLD_READ: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
    static HOLD: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(true);
    fn wait_for(mut ready: impl FnMut() -> bool) {
        let deadline = Instant::now() + Duration::from_secs(4);
        while !ready() {
            assert!(Instant::now() < deadline, "worker timed out");
            std::thread::sleep(Duration::from_millis(1));
        }
    }
    static RELEASED: AtomicU32 = AtomicU32::new(0);
    unsafe extern "system" fn count(_: HMONITOR, _: *mut u32) -> i32 {
        0
    }
    unsafe extern "system" fn enumerate(_: HMONITOR, _: u32, _: *mut PHYSICAL_MONITOR) -> i32 {
        0
    }
    unsafe extern "system" fn read(_: HANDLE, low: *mut u32, v: *mut u32, high: *mut u32) -> i32 {
        let deadline = Instant::now() + Duration::from_secs(2);
        while HOLD_READ.load(Ordering::Acquire) && Instant::now() < deadline {
            std::thread::sleep(Duration::from_millis(1));
        }
        *low = 2;
        *v = HARDWARE.load(Ordering::Acquire);
        *high = 10;
        1
    }
    unsafe extern "system" fn write(_: HANDLE, v: u32) -> i32 {
        WRITES.fetch_add(1, Ordering::Release);
        // Hold the first call open until the tray has submitted the burst.
        // A timeout lets teardown complete even if the test fails.
        let deadline = Instant::now() + Duration::from_secs(2);
        while HOLD.load(Ordering::Acquire) && Instant::now() < deadline {
            std::thread::sleep(Duration::from_millis(1));
        }
        std::thread::sleep(Duration::from_millis(50));
        if FAIL.load(Ordering::Relaxed) == v {
            return 0;
        }
        HARDWARE.store(v, Ordering::Release);
        1
    }
    unsafe extern "system" fn close(_: HANDLE) -> i32 {
        RELEASED.fetch_add(1, Ordering::Relaxed);
        1
    }
    #[test]
    fn delayed_external_writes_coalesce_recover_and_release_handle() {
        let api = Api { _dll: Library(null_mut()), count, enumerate, read, write, close };
        let info = Snapshot {
            label: wide("Test"),
            key: "id".into(),
            reading: Some(Reading { low: 2, value: 6, high: 10 }),
        };
        let monitor = Monitor { handle: null_mut(), close, info: info.clone() };
        let mut d = Displays {
            worker: Worker::fake(Inventory { monitors: vec![monitor], api: Some(api) }),
            monitors: vec![info],
            selected: Some(0),
            known: true,
            ..Default::default()
        };
        let harvest = |d: &mut Displays| {
            wait_for(|| d.poll().is_some_and(|result| d.apply_result(result)));
            d.external_level()
        };
        unsafe {
            assert_eq!(d.write(50, 51), Some(63));
            wait_for(|| WRITES.load(Ordering::Acquire) == 1);
            assert_eq!(d.write(63, 80), Some(75));
            assert_eq!(d.write(75, 100), Some(100));
            assert_eq!(d.read(), Some(100));
            assert!(!d.confirm_minimum());
            assert_eq!(HARDWARE.load(Ordering::Acquire), 6);
            HOLD.store(false, Ordering::Release);
            assert_eq!(harvest(&mut d), Some(100));
            assert_eq!(WRITES.load(Ordering::Acquire), 2);
            assert_eq!(HARDWARE.load(Ordering::Acquire), 10);
            FAIL.store(2, Ordering::Relaxed);
            assert_eq!(d.write(100, 0), Some(0));
            assert!(!d.confirm_minimum());
            assert_eq!(harvest(&mut d), Some(100));
            // A failed write can finish before the posted completion is handled.
            // The next wheel event must derive its target from the readback.
            HARDWARE.store(6, Ordering::Release);
            assert_eq!(d.read(), Some(100)); // hover returns immediately
            assert_eq!(harvest(&mut d), Some(50));
            FAIL.store(7, Ordering::Release);
            assert_eq!(d.write(50, 60), Some(63));
            wait_for(|| d.worker.has_response());
            FAIL.store(999, Ordering::Release);
            DISPLAYS.with_borrow_mut(|slot| *slot = d);
            edit(|u| {
                u.test = true;
                u.active = true;
                u.step = 10;
                u.level = 63;
            });
            wheel(120);
            assert_eq!(ui().level, 63); // A stale target would produce 75%.
            d = DISPLAYS.with_borrow_mut(std::mem::take);
            assert_eq!(harvest(&mut d), Some(63));
            // The monitor changed independently while the hover was inactive.
            // Queue one +10 step behind the read of its actual 25% level.
            HARDWARE.store(4, Ordering::Release);
            HOLD_READ.store(true, Ordering::Release);
            assert_eq!(d.read(), Some(63));
            DISPLAYS.with_borrow_mut(|slot| *slot = d);
            wheel(120);
            assert_eq!(ui().level, 73); // immediate preview
            HOLD_READ.store(false, Ordering::Release);
            wait_for(|| DISPLAYS.with_borrow(|d| d.worker.has_response()));
            finish_display();
            d = DISPLAYS.with_borrow_mut(std::mem::take);
            assert_eq!(harvest(&mut d), Some(38));
            assert_eq!(HARDWARE.load(Ordering::Acquire), 5);
            UI.set(Ui::default());
            HOLD.store(true, Ordering::Release);
            assert_eq!(d.write(38, 75), Some(75));
            wait_for(|| WRITES.load(Ordering::Acquire) == 7);
            assert_eq!(d.write(75, 50), Some(50));
            d.select(None);
            let thread = d.release();
            assert_eq!(RELEASED.load(Ordering::Acquire), 0);
            HOLD.store(false, Ordering::Release);
            if let Some(thread) = thread {
                thread.join().unwrap();
            }
            wait_for(|| RELEASED.load(Ordering::Acquire) == 1);
            assert_eq!(HARDWARE.load(Ordering::Acquire), 8);
            assert_eq!(WRITES.load(Ordering::Acquire), 7);
        }
    }

    #[test]
    fn unplug_does_not_redirect_scroll_to_another_screen() {
        let mut d =
            Displays { internal: true, preferred: Some("selected".into()), ..Default::default() };
        let other = Snapshot { key: "other".into(), label: wide("Other"), reading: None };
        d.replace(vec![other.clone()]);
        assert!(!d.using_panel());
        assert_eq!(d.selected, None);
        let selected = Snapshot { key: "selected".into(), label: wide("Selected"), reading: None };
        d.replace(vec![other, selected]);
        assert_eq!(d.selected, Some(1));
        d.select(None);
        assert!(d.using_panel());
    }

    #[test]
    fn failed_query_releases_stale_handle_and_levels() {
        // NUL is an owned Windows handle, but never a brightness device.
        let mut d = Displays {
            internal: true,
            lcd: Some(std::fs::File::open("NUL").unwrap().into()),
            steps: Some(1),
            ..Displays::default()
        };
        let h = d.lcd.as_ref().unwrap().as_raw_handle();
        assert_eq!(d.panel_handle(), Some(h));
        assert!(unsafe { d.read() }.is_none());
        assert!(d.lcd.is_none() && d.steps.is_none());
    }

    #[test]
    fn deferred_steps_match_replaying_each_step() {
        for first in [-100, -5, 5, 100] {
            for second in [-100, -5, 5, 100] {
                let mut steps = PendingSteps::default();
                steps.add(first);
                steps.add(second);
                for level in 0..=100 {
                    let after_first = (level + first).clamp(0, 100);
                    assert_eq!(steps.apply(level), (after_first + second).clamp(0, 100));
                }
            }
        }
    }
    #[test]
    fn coarse_panel_steps_and_raw_zero() {
        let levels = (1u128 << 40) | (1u128 << 50) | (1u128 << 60);
        assert_eq!(nearest_level(levels, 40, 45), 50);
        assert_eq!(nearest_level(levels, 60, 55), 50);
        assert_eq!(nearest_level(levels, 40, 55), 60);
        assert_eq!(nearest_level(levels, 60, 45), 40);
        assert_eq!(nearest_level(levels, 60, 62), 60);
        assert_eq!(nearest_level(0, 40, 45), 45);
        let tick = Reading { low: 0, value: 1, high: 1000 };
        assert_eq!(tick.level(), Some(0));
        assert_eq!(tick.target(0), Some(0));
    }
}
