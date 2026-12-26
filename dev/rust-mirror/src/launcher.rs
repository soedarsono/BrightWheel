//! Display settings runs in a short-lived copy of the executable.
//! The child accepts only this fixed command, never a caller-supplied URL.
use super::*;
use std::os::windows::{
    io::AsRawHandle,
    process::{ChildExt, CommandExt},
};
use windows::{
    core::h,
    Foundation::Uri,
    System::Launcher,
    Win32::System::WinRT::{RoInitialize, RoUninitialize, RO_INIT_MULTITHREADED},
};
use windows_future::AsyncStatus;
use windows_sys::Win32::System::ProcessStatus::{
    K32GetProcessMemoryInfo, PROCESS_MEMORY_COUNTERS_EX2,
};

pub(super) const ARG: &str = "--display-settings";
const PAGE: *const u16 = w!("ms-settings:display");
const LIMIT: usize = 2048 * 1024;

pub(super) unsafe fn open() {
    if !spawn() {
        launch(PAGE, null(), SW_SHOWNORMAL);
        return;
    }
    let owner = ui().owner;
    SetTimer(owner, timer::FIRST_CLEANUP, 31_000, None);
    SetTimer(owner, timer::LAST_CLEANUP, 61_000, None);
}

unsafe fn spawn() -> bool {
    let Ok(exe) = std::env::current_exe() else { return false };
    let Ok(mut child) =
        std::process::Command::new(exe).arg(ARG).creation_flags(CREATE_SUSPENDED).spawn()
    else {
        return false;
    };
    // Apply the budget before loading DLLs. A denied limit still permits launch.
    SetProcessWorkingSetSizeEx(
        child.as_raw_handle(),
        80 * 1024,
        LIMIT,
        QUOTA_LIMITS_HARDWS_MAX_ENABLE,
    );
    if ResumeThread(child.main_thread_handle().as_raw_handle()) == u32::MAX {
        let _ = child.kill();
        return false;
    }
    true
}

#[derive(PartialEq, Debug)]
enum Outcome {
    Opened,
    Retry,
    Unknown,
}

fn finished(status: AsyncStatus, opened: Option<bool>) -> Outcome {
    match (status, opened) {
        (AsyncStatus::Completed, Some(true)) => Outcome::Opened,
        (AsyncStatus::Completed, Some(false)) | (AsyncStatus::Error, _) => Outcome::Retry,
        _ => Outcome::Unknown,
    }
}

// Only the helper waits. Once the request is submitted, an ambiguous result
// must not open a second window by retrying through the shell.
fn request() -> Outcome {
    let Ok(uri) = Uri::CreateUri(h!("ms-settings:display")) else { return Outcome::Retry };
    let Ok(op) = Launcher::LaunchUriAsync(&uri) else { return Outcome::Retry };
    let start = std::time::Instant::now();
    while let Ok(status) = op.Status() {
        if status != AsyncStatus::Started {
            let result = if status == AsyncStatus::Completed { op.GetResults().ok() } else { None };
            return finished(status, result);
        }
        if start.elapsed().as_secs() >= 12 {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(15));
    }
    Outcome::Unknown
}

pub(super) unsafe fn run() -> i32 {
    let outcome = if RoInitialize(RO_INIT_MULTITHREADED).is_ok() {
        let result = request();
        RoUninitialize();
        result
    } else {
        Outcome::Retry
    };
    if outcome == Outcome::Opened {
        return 0;
    }
    if outcome == Outcome::Retry {
        let mut req = SHELLEXECUTEINFOW {
            cbSize: size_of::<SHELLEXECUTEINFOW>() as u32,
            fMask: SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI,
            lpVerb: w!("open"),
            lpFile: PAGE,
            nShow: SW_SHOWNORMAL,
            ..Default::default()
        };
        if ShellExecuteExW(&mut req) != 0 {
            return 0;
        }
    }
    notice(w!("Could not confirm that Windows opened Display settings."));
    1
}

pub(super) unsafe fn over_budget() -> bool {
    let mut m = PROCESS_MEMORY_COUNTERS_EX2::default();
    m.cb = size_of_val(&m) as u32;
    K32GetProcessMemoryInfo(GetCurrentProcess(), (&raw mut m).cast(), m.cb) != 0
        && m.PrivateWorkingSetSize > 96 * 1024
}

#[test]
fn only_retry_definite_failures() {
    use Outcome::*;
    assert_eq!(finished(AsyncStatus::Completed, Some(true)), Opened);
    assert_eq!(finished(AsyncStatus::Completed, Some(false)), Retry);
    assert_eq!(finished(AsyncStatus::Error, None), Retry);
    assert_eq!(finished(AsyncStatus::Canceled, None), Unknown);
    assert_eq!(finished(AsyncStatus::Completed, None), Unknown);
}
