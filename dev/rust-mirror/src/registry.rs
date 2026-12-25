//! Resolve the Windows registry API set on demand. Older hosts can fall back
//! to Advapi32. Each call owns the loaded library until its last operation.
use super::*;
use std::ffi::c_void;
use windows_sys::core::PCWSTR;

struct Registry {
    _module: Library,
    read: unsafe extern "system" fn(
        HKEY,
        PCWSTR,
        PCWSTR,
        REG_ROUTINE_FLAGS,
        *mut REG_VALUE_TYPE,
        *mut c_void,
        *mut u32,
    ) -> WIN32_ERROR,
    write: unsafe extern "system" fn(HKEY, PCWSTR, PCWSTR, u32, *const c_void, u32) -> WIN32_ERROR,
    remove: unsafe extern "system" fn(HKEY, PCWSTR, PCWSTR) -> WIN32_ERROR,
}
impl Registry {
    unsafe fn read_value<T>(&self, path: PCWSTR, key: PCWSTR, kind: u32, value: &mut T) -> bool {
        let mut bytes = size_of::<T>() as u32;
        let data = std::ptr::from_mut(value).cast();
        (self.read)(HKEY_CURRENT_USER, path, key, kind, null_mut(), data, &mut bytes) == 0
    }
    unsafe fn write_value<T>(&self, path: PCWSTR, key: PCWSTR, kind: u32, value: &[T]) -> bool {
        let bytes = size_of_val(value) as u32;
        (self.write)(HKEY_CURRENT_USER, path, key, kind, value.as_ptr().cast(), bytes) == 0
    }

    unsafe fn open() -> Option<Self> {
        [w!("api-ms-win-core-registry-l1-1-1.dll"), w!("advapi32.dll")].into_iter().find_map(
            |name| {
                let module = Library::open(name)?;
                Some(Self {
                    read: module.get(c"RegGetValueW")?,
                    write: module.get(c"RegSetKeyValueW")?,
                    remove: module.get(c"RegDeleteKeyValueW")?,
                    _module: module,
                })
            },
        )
    }
}
pub(super) unsafe fn read_pref(key: *const u16, default: u32) -> u32 {
    let mut value = 0u32;
    if Registry::open().is_some_and(|api| api.read_value(PREF, key, RRF_RT_REG_DWORD, &mut value)) {
        value
    } else {
        default
    }
}
pub(super) unsafe fn save(key: PCWSTR, v: u32) -> bool {
    Registry::open().is_some_and(|api| api.write_value(PREF, key, REG_DWORD, &[v]))
}
unsafe fn startup_command() -> Option<([u16; 263], usize)> {
    let mut cmd = [0u16; 263];
    let n = GetModuleFileNameW(null_mut(), cmd[1..].as_mut_ptr(), 260) as usize;
    if n == 0 || n >= 260 {
        return None;
    }
    cmd[0] = 34;
    cmd[n + 1] = 34;
    Some((cmd, n + 3))
}
pub(super) unsafe fn startup() -> bool {
    Registry::open().is_some_and(|api| matches_startup(&api))
}
unsafe fn matches_startup(api: &Registry) -> bool {
    use windows_sys::Win32::Globalization::{CompareStringOrdinal, CSTR_EQUAL};
    let Some((mut cmd, n)) = startup_command() else {
        return false;
    };
    let mut registered = [0u16; 263];
    if !api.read_value(RUN, NAME, RRF_RT_REG_SZ, &mut registered) {
        return false;
    }
    let command = if registered[0] == 34 {
        cmd.as_ptr()
    } else {
        cmd[n - 2] = 0;
        cmd[1..].as_ptr()
    };
    CompareStringOrdinal(command, -1, registered.as_ptr(), -1, 1) == CSTR_EQUAL
}
pub(super) unsafe fn toggle_start() {
    let Some(api) = Registry::open() else {
        return notice(w!("Could not access startup settings."));
    };
    let ok = if matches_startup(&api) {
        (api.remove)(HKEY_CURRENT_USER, RUN, NAME) == 0
    } else {
        startup_command().is_some_and(|(cmd, n)| api.write_value(RUN, NAME, REG_SZ, &cmd[..n]))
    };
    if !ok {
        notice(w!("Could not change startup settings."));
    }
}

#[cfg(test)]
#[test]
fn registry_api_available() {
    assert!(unsafe { Registry::open() }.is_some());
}
