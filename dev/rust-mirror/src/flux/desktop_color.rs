//! Win32 desktop color calls. User32 remains loaded for the life of the tray.
use super::*;
use std::{ffi::c_void, mem::ManuallyDrop};
use windows_sys::Win32::Storage::FileSystem::{VS_FFI_SIGNATURE, VS_FIXEDFILEINFO};

type Control = unsafe extern "system" fn(u32, *mut c_void) -> i32;
type Lens = unsafe extern "system" fn(HWND, u32, u32, *mut c_void) -> i32;
type Switch = unsafe extern "system" fn() -> i32;

enum Calls {
    User32 {
        control: Control,
        lens: Lens,
        attached: bool,
    },
    Magnification {
        _module: Library,
        start: Switch,
        stop: Switch,
    },
}

pub(super) struct Native {
    calls: Calls,
    started: bool,
    read: unsafe extern "system" fn(*mut Matrix) -> i32,
    write: unsafe extern "system" fn(*const Matrix) -> i32,
}

// The fixed version follows the six-byte header, UTF-16 key and DWORD padding.
// Read directly from the loaded module to avoid adding a version.dll dependency.
fn supported(data: &[u8]) -> bool {
    let Some(header) = data.get(..40 + size_of::<VS_FIXEDFILEINFO>()) else {
        return false;
    };
    let size = u16::from_le_bytes([header[2], header[3]]) as usize;
    if size < size_of::<VS_FIXEDFILEINFO>() || header[4..6] != [0; 2] {
        return false;
    }
    for (word, &byte) in header[6..38].chunks_exact(2).zip(b"VS_VERSION_INFO\0") {
        if word != [byte, 0] {
            return false;
        }
    }
    // The length check covers all fields. The file info contains only integers.
    let info = unsafe {
        header[40..]
            .as_ptr()
            .cast::<VS_FIXEDFILEINFO>()
            .read_unaligned()
    };
    info.dwSignature == VS_FFI_SIGNATURE as u32
        && info.dwFileVersionMS == 10 << 16
        && info.dwFileVersionLS == (26100 << 16) | 10248
}

impl Native {
    unsafe fn user32() -> Option<Self> {
        // Only this exact x64 build has been tested with the undocumented ABI.
        if !cfg!(target_arch = "x86_64") || cfg!(feature = "standard-color") {
            return None;
        }
        let module = GetModuleHandleW(w!("user32.dll"));
        if module.is_null() {
            return None;
        }
        let resource = FindResourceW(module, std::ptr::without_provenance(1), RT_VERSION);
        if resource.is_null() {
            return None;
        }
        let len = SizeofResource(module, resource) as usize;
        let loaded = LoadResource(module, resource);
        if loaded.is_null() {
            return None;
        }
        let pointer = LockResource(loaded).cast::<u8>();
        if pointer.is_null() || !supported(std::slice::from_raw_parts(pointer, len)) {
            return None;
        }
        // GetModuleHandleW borrows the handle, so do not call FreeLibrary.
        let lib = ManuallyDrop::new(Library(module));
        Some(Self {
            calls: Calls::User32 {
                control: lib.get(c"ControlMagnification")?,
                lens: lib.get(c"SetMagnificationLensCtxInformation")?,
                attached: false,
            },
            started: false,
            read: lib.get(c"GetMagnificationDesktopColorEffect")?,
            write: lib.get(c"SetMagnificationDesktopColorEffect")?,
        })
    }

    unsafe fn magnification() -> Option<Self> {
        let lib = Library::open(w!("Magnification.dll"))?;
        Some(Self {
            read: lib.get(c"MagGetFullscreenColorEffect")?,
            write: lib.get(c"MagSetFullscreenColorEffect")?,
            calls: Calls::Magnification {
                start: lib.get(c"MagInitialize")?,
                stop: lib.get(c"MagUninitialize")?,
                _module: lib,
            },
            started: false,
        })
    }
}

impl Session for Native {
    fn load(backend: Backend) -> Option<Self> {
        unsafe {
            match backend {
                Backend::User32 => Self::user32(),
                Backend::Magnification => Self::magnification(),
            }
        }
    }

    fn start(&mut self) -> bool {
        if self.started {
            return !matches!(
                self.calls,
                Calls::User32 {
                    attached: false,
                    ..
                }
            );
        }
        unsafe {
            match &mut self.calls {
                Calls::User32 {
                    control,
                    lens,
                    attached,
                } => {
                    self.started = control(0, null_mut()) != 0;
                    *attached = self.started && lens(HWND_MESSAGE, 0, 0, null_mut()) != 0;
                    *attached
                }
                Calls::Magnification { start, .. } => {
                    self.started = start() != 0;
                    self.started
                }
            }
        }
    }

    fn stop(&mut self) -> bool {
        if !self.started {
            return true;
        }
        // If either teardown step fails, retry only the unfinished work.
        unsafe {
            self.started = match &mut self.calls {
                Calls::User32 {
                    control,
                    lens,
                    attached,
                } => {
                    if *attached && lens(HWND_MESSAGE, 1, 0, null_mut()) == 0 {
                        return false;
                    }
                    *attached = false;
                    control(1, null_mut()) == 0
                }
                Calls::Magnification { stop, .. } => stop() == 0,
            };
        }
        !self.started
    }

    fn read(&self) -> Option<Matrix> {
        let mut matrix = [0.; 25];
        (unsafe { (self.read)(&mut matrix) } != 0).then_some(matrix)
    }

    fn write(&self, matrix: &Matrix) -> bool {
        unsafe { (self.write)(matrix) != 0 }
    }
}

#[test]
fn exact_version_only() {
    let mut data = [0u8; 40 + size_of::<VS_FIXEDFILEINFO>()];
    data[2] = size_of::<VS_FIXEDFILEINFO>() as u8;
    for (word, byte) in data[6..38].chunks_exact_mut(2).zip(b"VS_VERSION_INFO\0") {
        word[0] = *byte;
    }
    data[40..44].copy_from_slice(&VS_FFI_SIGNATURE.to_le_bytes());
    data[44..48].copy_from_slice(&0x00010000u32.to_le_bytes()); // dwStrucVersion
    data[48..52].copy_from_slice(&(10u32 << 16).to_le_bytes());
    data[52..56].copy_from_slice(&((26100u32 << 16) | 10248).to_le_bytes());
    assert!(supported(&data));
    assert!(!supported(&data[..51]));
    for index in [2, 4, 6, 40, 48, 50, 52, 54] {
        let mut altered = data;
        altered[index] ^= 16;
        assert!(!supported(&altered));
    }
}

#[test]
fn report_user32_availability_without_starting_a_session() {
    let available = Native::load(Backend::User32).is_some();
    if cfg!(feature = "standard-color") {
        assert!(!available);
    }
    println!("User32 desktop color exports available on this build: {available}");
}
