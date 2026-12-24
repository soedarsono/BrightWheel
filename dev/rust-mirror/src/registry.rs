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
    unsafe fn open() -> Option<Self> {
        [
            w!("api-ms-win-core-registry-l1-1-1.dll"),
            w!("advapi32.dll"),
        ]
        .into_iter()
        .find_map(|name| {
            let module = Library::open(name)?;
            Some(Self {
                read: module.get(c"RegGetValueW")?,
                write: module.get(c"RegSetKeyValueW")?,
                remove: module.get(c"RegDeleteKeyValueW")?,
                _module: module,
            })
        })
    }
}
pub(super) unsafe fn read_pref(key: *const u16, default: u32) -> u32 {
    let Some(api) = Registry::open() else {
        return default;
    };
    let mut n = 4;
    let mut v = 0u32;
    if (api.read)(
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
pub(super) unsafe fn save(key: *const u16, v: u32) -> bool {
    let Some(api) = Registry::open() else {
        return false;
    };
    (api.write)(
        HKEY_CURRENT_USER,
        PREF,
        key,
        REG_DWORD,
        (&v as *const u32).cast(),
        4,
    ) == 0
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
    let mut bytes = size_of_val(&registered) as u32;
    if (api.read)(
        HKEY_CURRENT_USER,
        RUN,
        NAME,
        RRF_RT_REG_SZ,
        null_mut(),
        registered.as_mut_ptr().cast(),
        &mut bytes,
    ) != 0
    {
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
        MessageBoxW(
            ui().owner,
            w!("Could not access startup settings."),
            NAME,
            MB_OK,
        );
        return;
    };
    let err = if matches_startup(&api) {
        (api.remove)(HKEY_CURRENT_USER, RUN, NAME)
    } else if let Some((cmd, n)) = startup_command() {
        (api.write)(
            HKEY_CURRENT_USER,
            RUN,
            NAME,
            REG_SZ,
            cmd.as_ptr().cast(),
            (n * 2) as u32,
        )
    } else {
        ERROR_BAD_PATHNAME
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

#[cfg(test)]
#[test]
fn registry_api_available() {
    assert!(unsafe { Registry::open() }.is_some());
}
