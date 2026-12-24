//! Built-in LCD control, DDC/CI discovery and percent-to-hardware conversion.
use super::display_worker::{Worker, WriteBrightness};
use super::*;
use windows_sys::Win32::Devices::Display::{
    DISPLAYPOLICY_AC, DISPLAYPOLICY_DC, DISPLAY_BRIGHTNESS, IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS,
    IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS, PHYSICAL_MONITOR,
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
    label: String,
    key: String,
    low: u32,
    value: u32,
    high: u32,
}
impl Drop for Monitor {
    fn drop(&mut self) {
        unsafe {
            (self.close)(self.handle);
        }
    }
}
#[derive(Default)]
pub struct Displays {
    worker: Option<Worker>,
    monitors: Vec<Monitor>,
    api: Option<Api>,
    pub internal: bool,
    pub selected: Option<usize>,
    pub known: bool,
}
impl Drop for Displays {
    fn drop(&mut self) {
        self.finish_worker(true);
    }
}
pub fn percent(low: u32, v: u32, high: u32) -> Option<i32> {
    if high <= low || v < low || v > high {
        return None;
    }
    let range = u64::from(high - low);
    Some(((u64::from(v - low) * 100 + range / 2) / range) as i32)
}
unsafe fn panel(target: Option<i32>) -> Option<i32> {
    let h = CreateFileW(
        w!(r"\\.\LCD"),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        null(),
        OPEN_EXISTING,
        0,
        null_mut(),
    );
    if h == INVALID_HANDLE_VALUE {
        return None;
    }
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
    let result = if ok {
        let ac = match u32::from(d.ucDisplayPolicy) {
            DISPLAYPOLICY_AC => true,
            DISPLAYPOLICY_DC => false,
            _ => {
                let mut s = SYSTEM_POWER_STATUS::default();
                GetSystemPowerStatus(&mut s) != 0 && s.ACLineStatus == 1
            }
        };
        if let Some(v) = target {
            d.ucDisplayPolicy = if ac {
                DISPLAYPOLICY_AC
            } else {
                DISPLAYPOLICY_DC
            } as u8;
            if ac {
                d.ucACBrightness = v as u8;
            } else {
                d.ucDCBrightness = v as u8;
            }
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
        } else {
            let level = if ac {
                d.ucACBrightness
            } else {
                d.ucDCBrightness
            };
            (level <= 100).then_some(i32::from(level))
        }
    } else {
        None
    };
    CloseHandle(h);
    result
}
unsafe extern "system" fn collect(m: HMONITOR, _: HDC, _: *mut RECT, ctx: isize) -> i32 {
    let state = &mut *(ctx as *mut Displays);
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
        let mut dev = DISPLAY_DEVICEW::default();
        dev.cb = size_of::<DISPLAY_DEVICEW>() as u32;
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
            label: format!(
                "{} ({})",
                if label.is_empty() { "Monitor" } else { &label },
                state.monitors.len() + 1
            ),
            key,
            low,
            value,
            high,
        });
    }
    1
}
impl Displays {
    fn finish_worker(&mut self, cancel_pending: bool) -> Option<(Option<i32>, bool)> {
        let (confirmed, failed) = self.worker.take()?.finish(cancel_pending);
        let m = self.monitors.get_mut(self.selected?)?;
        m.value = confirmed;
        Some((percent(m.low, confirmed, m.high), failed))
    }

    pub fn harvest(&mut self) -> Option<(Option<i32>, bool)> {
        if self.worker.as_ref().is_some_and(Worker::done) {
            return self.finish_worker(true);
        }
        None
    }

    pub fn select(&mut self, display: Option<usize>) {
        if self.selected != display {
            self.finish_worker(true);
            self.selected = display;
        }
    }
    pub unsafe fn init(&mut self) {
        self.internal = panel(None).is_some();
        if !self.internal {
            self.discover()
        }
    }
    pub unsafe fn discover(&mut self) {
        self.finish_worker(true);
        let key = self
            .selected
            .and_then(|i| self.monitors.get(i))
            .map(|m| m.key.clone());
        self.monitors.clear();
        self.internal = panel(None).is_some();
        if self.api.is_none() {
            self.api = Api::open()
        }
        if self.api.is_some() {
            EnumDisplayMonitors(null_mut(), null(), Some(collect), self as *mut _ as isize);
        }
        self.selected = self
            .monitors
            .iter()
            .position(|m| Some(&m.key) == key.as_ref())
            .or_else(|| (!self.internal && !self.monitors.is_empty()).then_some(0));
        if self.monitors.is_empty() {
            self.api = None;
            self.monitors.shrink_to_fit()
        }
        self.known = true;
    }
    pub fn labels(&self) -> impl Iterator<Item = &str> {
        self.monitors.iter().map(|m| m.label.as_str())
    }
    pub unsafe fn read(&mut self) -> Option<i32> {
        if self.worker.as_ref().is_some_and(|w| !w.done()) {
            let m = self.monitors.get(self.selected?)?;
            return percent(m.low, m.value, m.high);
        }
        self.confirmed_read()
    }
    // Hardware diagnostics must observe the physical result, including the
    // restoration write, even on a slow monitor.
    pub unsafe fn diagnostic_read(&mut self) -> Option<i32> {
        self.finish_worker(false);
        self.confirmed_read()
    }

    pub unsafe fn confirmed_read(&mut self) -> Option<i32> {
        self.harvest();
        if self.worker.is_some() {
            return None;
        }
        if let Some(i) = self.selected {
            let m = self.monitors.get_mut(i)?;
            let (mut low, mut value, mut high) = (0, 0, 0);
            if (self.api.as_ref()?.read)(m.handle, &mut low, &mut value, &mut high) == 0 {
                return None;
            }
            let p = percent(low, value, high)?;
            (m.low, m.value, m.high) = (low, value, high);
            Some(p)
        } else if self.internal {
            panel(None)
        } else {
            None
        }
    }
    pub unsafe fn write(&mut self, p: i32) -> Option<i32> {
        if let Some(i) = self.selected {
            if self.harvest().is_some_and(|(_, failed)| failed) {
                self.confirmed_read()?;
            }
            let m = self.monitors.get_mut(i)?;
            let current = percent(m.low, m.value, m.high)?;
            let mut raw =
                m.low + ((u64::from(m.high - m.low) * p.clamp(0, 100) as u64 + 50) / 100) as u32;
            if raw == m.value {
                if p > current && raw < m.high {
                    raw += 1
                }
                if p < current && raw > m.low {
                    raw -= 1
                }
            }
            if let Some(worker) = &self.worker {
                if worker.replace_pending(raw) {
                    m.value = raw;
                    return percent(m.low, raw, m.high);
                }
                // The worker finished between harvest and enqueue. Recompute
                // against its confirmed value before starting another burst.
                if self.finish_worker(true)?.1 {
                    self.confirmed_read()?;
                }
                return self.write(p);
            }
            self.worker = Some(Worker::start(
                m.handle,
                self.api.as_ref()?.write,
                ui().owner,
                m.value,
                raw,
            )?);
            m.value = raw;
            percent(m.low, raw, m.high)
        } else if self.internal {
            panel(Some(p))
        } else {
            None
        }
    }
    pub fn report(&self) {
        println!(
            "Built-in brightness: {}\nPhysical displays exposing DDC/CI brightness: {}",
            if self.internal {
                "available"
            } else {
                "unavailable"
            },
            self.monitors.len()
        );
        for (i, m) in self.monitors.iter().enumerate() {
            println!(
                "Display {}: range {}..{}, current {}",
                i + 1,
                m.low,
                m.high,
                m.value
            )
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
        let api = Api {
            _dll: Library(null_mut()),
            count,
            enumerate,
            read,
            write,
            close,
        };
        let monitor = Monitor {
            handle: null_mut(),
            close,
            label: "Test".into(),
            key: "id".into(),
            low: 0,
            value: 0,
            high: 0,
        };
        let mut d = Displays {
            worker: None,
            monitors: vec![monitor],
            api: Some(api),
            selected: Some(0),
            internal: false,
            known: true,
        };
        unsafe {
            assert_eq!(d.read(), Some(50));
            assert_eq!(d.write(51), Some(63)); // one hardware tick on a coarse display
            wait_for(|| WRITES.load(Ordering::Acquire) == 1);
            assert_eq!(d.write(80), Some(75));
            assert_eq!(d.write(100), Some(100));
            assert_eq!(d.read(), Some(100)); // optimistic while the first write is blocked
            assert_eq!(d.confirmed_read(), None);
            assert_eq!(HARDWARE.load(Ordering::Acquire), 6);
            HOLD.store(false, Ordering::Release);
            wait_for(|| d.worker.as_ref().unwrap().done());
            assert_eq!(d.harvest(), Some((Some(100), false)));
            assert_eq!(WRITES.load(Ordering::Acquire), 2); // intermediate failure, latest succeeds
            assert_eq!(HARDWARE.load(Ordering::Acquire), 10);

            FAIL.store(2, Ordering::Relaxed);
            assert_eq!(d.write(0), Some(0));
            assert_eq!(d.confirmed_read(), None);
            wait_for(|| d.worker.as_ref().unwrap().done());
            assert_eq!(d.harvest(), Some((Some(100), true)));
            assert_eq!(d.confirmed_read(), Some(100));

            assert_eq!(d.write(75), Some(75));
            wait_for(|| WRITES.load(Ordering::Acquire) == 4);
            assert_eq!(d.write(50), Some(50));
            d.select(None); // finish active write, discard pending write
            assert_eq!(HARDWARE.load(Ordering::Acquire), 8);
            assert_eq!(WRITES.load(Ordering::Acquire), 4);
            assert_eq!(RELEASED.load(Ordering::Relaxed), 0);
        }
        drop(d);
        assert_eq!(RELEASED.load(Ordering::Relaxed), 1);
    }
}
