// SPDX-License-Identifier: Apache-2.0
// Exercise the actual process boundary. Only the final shell call is simulated.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include <cwchar>

static bool parent, inlineLaunch;
static HINSTANCE WINAPI mockDisplay(HWND, LPCWSTR verb, LPCWSTR uri, LPCWSTR args,
                                 LPCWSTR, int show) {
    if (parent) {
        inlineLaunch = true;
    } else if (verb && !wcscmp(verb, L"open") && uri && !wcscmp(uri, L"ms-settings:display") &&
               !args && show == SW_SHOWNORMAL) {
        wchar_t name[96] = {};
        GetEnvironmentVariableW(L"BRIGHTWHEEL_TEST_READY", name, _countof(name));
        if (HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, name)) {
            SetEvent(ready);
            CloseHandle(ready);
        }
    }
    return reinterpret_cast<HINSTANCE>(33);
}

static BOOL WINAPI displayEx(SHELLEXECUTEINFOW* request) {
    if (!(request->fMask & SEE_MASK_NOASYNC)) return FALSE;
    mockDisplay(request->hwnd, request->lpVerb, request->lpFile, request->lpParameters,
            request->lpDirectory, request->nShow);
    return TRUE;
}

static FARPROC WINAPI lookup(HMODULE lib, LPCSTR name) {
    if (!strcmp(name, "RoInitialize")) return nullptr; // Force the shell fallback in the child.
    if (!strcmp(name, "ShellExecuteExW")) return reinterpret_cast<FARPROC>(displayEx);
    return !strcmp(name, "ShellExecuteW") ? reinterpret_cast<FARPROC>(mockDisplay)
                                          : GetProcAddress(lib, name);
}
static unsigned limited, resumed;
static bool denySpawn;
static HANDLE childExit;
static BOOL WINAPI create(LPCWSTR app, LPWSTR command, LPSECURITY_ATTRIBUTES proc,
                          LPSECURITY_ATTRIBUTES thread, BOOL inherit, DWORD flags, LPVOID env,
                          LPCWSTR cwd, LPSTARTUPINFOW si, LPPROCESS_INFORMATION child) {
    if (denySpawn) return FALSE;
    if (!CreateProcessW(app, command, proc, thread, inherit, flags, env, cwd, si, child)) return FALSE;
    // The tray closes its handles as soon as it resumes the helper. Keep a
    // test-only handle so the runner can wait for the executable to be released.
    childExit = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, child->dwProcessId);
    return TRUE;
}
static BOOL WINAPI limit(HANDLE process, SIZE_T low, SIZE_T high, DWORD flags) {
    if (process != GetCurrentProcess() && high <= 2304 * 1024 &&
        flags == QUOTA_LIMITS_HARDWS_MAX_ENABLE) ++limited;
    return SetProcessWorkingSetSizeEx(process, low, high, flags);
}
static DWORD WINAPI resume(HANDLE thread) {
    DWORD prev = ResumeThread(thread);
    if (prev == 1 && limited == resumed + 1) ++resumed;
    return prev;
}
static bool readable = true;
static unsigned queries;
static SIZE_T resident;
static BOOL WINAPI sampleMemory(HANDLE, PROCESS_MEMORY_COUNTERS* data, DWORD size) {
    ++queries;
    if (!readable || size != sizeof(PROCESS_MEMORY_COUNTERS_EX) + 2 * sizeof(SIZE_T)) return FALSE;
    std::memcpy(reinterpret_cast<BYTE*>(data) + sizeof(PROCESS_MEMORY_COUNTERS_EX),
                &resident, sizeof(resident));
    return TRUE;
}
#define K32GetProcessMemoryInfo sampleMemory
#define CreateProcessW create
#define SetProcessWorkingSetSizeEx limit
#define ResumeThread resume
#define GetProcAddress lookup
#include "../BrightWheel.cpp"
#undef GetProcAddress
#undef CreateProcessW
#undef SetProcessWorkingSetSizeEx
#undef ResumeThread
#undef K32GetProcessMemoryInfo

int main(int argc, char** argv) {
    if (argc > 1) {
        if (argc != 2 || strcmp(argv[1], "--display-settings")) return 2;
        entry();
        return 3;
    }
    using namespace display;
    if (launchResult(Completed, S_OK, TRUE) != Result::opened ||
        launchResult(Completed, S_OK, FALSE) != Result::fallback ||
        launchResult(Error, E_PENDING, FALSE) != Result::fallback ||
        launchResult(Completed, E_FAIL, FALSE) != Result::unknown ||
        launchResult(Canceled, E_PENDING, FALSE) != Result::unknown ||
        waitForLaunch(nullptr) != Result::unknown) return 14;
    puts("PASS: no duplicate launch after an uncertain or canceled result");
    parent = testing = true;
    wchar_t name[96];
    swprintf(name, _countof(name), L"Local\\BrightWheelDisplayTest-%lu", GetCurrentProcessId());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, name);
    if (!ready || !SetEnvironmentVariableW(L"BRIGHTWHEEL_TEST_READY", name)) return 4;
    // The first process launch can lazily initialize Win32 handles.
    DWORD before = 0, after = 0;
    bool launched = false;
    for (int i = 0; i < 4; ++i) {
        ResetEvent(ready);
        executeMenuCommand(MenuId::displaySettings);
        DWORD code = 1;
        launched = childExit && WaitForSingleObject(childExit, 5000) == WAIT_OBJECT_0 &&
                   GetExitCodeProcess(childExit, &code) && code == 0 &&
                   WaitForSingleObject(ready, 0) == WAIT_OBJECT_0;
        if (childExit) CloseHandle(childExit);
        childExit = nullptr;
        if (!launched || inlineLaunch) break;
        if (!GetProcessHandleCount(GetCurrentProcess(), &after)) return 5;
        if (i == 0) before = after;
    }
    CloseHandle(ready);
    if (inlineLaunch) {
        puts("FAIL: Display settings loaded its shell activation in the tray process");
        return 6;
    }
    if (!launched || after > before) {
        printf("FAIL: expected display URI in child, handles %lu -> %lu\n", before, after);
        return 7;
    }
    if (resumed != 4 || limited != 4) {
        puts("FAIL: budget must precede the first instruction in the launcher");
        return 8;
    }
    denySpawn = true;
    executeMenuCommand(MenuId::displaySettings);
    if (!inlineLaunch) return 9;
    puts("PASS: capped Display launcher, URI handoff, launch fallbacks and handle lifetime");
    settled = true;
    active = menuUp = trimRequested = false;
    resident = 96 * 1024;
    handleTimer(display::firstCleanup);
    if (trimRequested || queries != 1) return 10;
    resident += 4096;
    handleTimer(display::lastCleanup);
    if (!trimRequested || queries != 2) return 11;
    trimRequested = false;
    readable = false;
    handleTimer(display::firstCleanup);
    if (trimRequested || queries != 3) return 12;
    readable = true;
    active = true;
    handleTimer(display::lastCleanup);
    active = false;
    menuUp = true;
    handleTimer(display::firstCleanup);
    menuUp = false;
    settled = false;
    handleTimer(display::lastCleanup);
    if (trimRequested || queries != 3) return 13;
    puts("PASS: 96 KiB boundary, both retirement windows, busy inputs and unavailable counters");

    // A timer already in the queue can outlive KillTimer. Re-entering the
    // icon or opening another menu wins over the deferred Display cleanup.
    active = true;
    handleTimer(idleTimer);
    if (trimRequested) return 15;
    active = false;
    menuUp = true;
    handleTimer(idleTimer);
    if (trimRequested) return 16;
    menuUp = false;
    handleTimer(idleTimer);
    if (!trimRequested) return 17;
    puts("PASS: queued idle cleanup yields to a new hover or menu");
}
