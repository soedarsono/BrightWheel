// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <roapi.h>
#include <windows.foundation.h>
#include <winstring.h>
#include <wrl/client.h>

// This path runs in a short-lived copy of BrightWheel. It never creates a tray
// icon, touches the panel or loads the color filter. The URI is fixed.
namespace display {
constexpr wchar_t uri[] = L"ms-settings:display";
constexpr wchar_t command[] = L"BrightWheel.exe --display-settings";
constexpr SIZE_T budgetKiB = 2048;
constexpr UINT firstCleanup = 13, lastCleanup = 14;

namespace foundation = ABI::Windows::Foundation;
using Operation = foundation::IAsyncOperation<boolean>;

// MinGW-w64 supplies the Foundation interfaces but omits ILauncherStatics.
// Preserve its two file-launch slots before LaunchUriAsync (Windows metadata).
struct LauncherStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE LaunchFileAsync(IInspectable*, Operation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE LaunchFileWithOptionsAsync(IInspectable*, IInspectable*, Operation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE LaunchUriAsync(foundation::IUriRuntimeClass*, Operation**) = 0;
};
constexpr GUID launcherId = {0x277151c3, 0x9e3e, 0x42f6, {0x91,0xa4,0x5d,0xfd,0xeb,0x23,0x24,0x51}};

using Microsoft::WRL::ComPtr;
enum class Result { opened, fallback, unknown };

// Only an explicit failure permits another launch. An unreadable result
// may mean Windows has already opened the requested page.
Result launchResult(AsyncStatus status, HRESULT result, boolean opened) {
    if (status == Error) return Result::fallback;
    if (status != Completed || FAILED(result)) return Result::unknown;
    return opened ? Result::opened : Result::fallback;
}

Result waitForLaunch(Operation* op) {
    ComPtr<IAsyncInfo> info;
    if (!op || FAILED(op->QueryInterface(__uuidof(IAsyncInfo), &info))) return Result::unknown;
    const auto deadline = GetTickCount64() + 12000;
    AsyncStatus status = Started;
    for (;;) {
        if (FAILED(info->get_Status(&status))) return Result::unknown;
        if (status != Started) break;
        if (GetTickCount64() >= deadline) return Result::unknown;
        Sleep(15);
    }
    boolean opened = false;
    const HRESULT result = status == Completed ? op->GetResults(&opened) : E_PENDING;
    return launchResult(status, result, opened);
}

// Keep the string headers and COM references alive until the result is read.
// Only this helper waits. No callback, thread or periodic wakeup in the tray.
Result launchUri(decltype(&RoGetActivationFactory) factory,
                 decltype(&WindowsCreateStringReference) stringRef) {
    constexpr wchar_t uriClass[] = L"Windows.Foundation.Uri";
    constexpr wchar_t launcherClass[] = L"Windows.System.Launcher";
    HSTRING_HEADER uriHeader{}, launcherHeader{}, pageHeader{};
    HSTRING uriName{}, launcherName{}, page{};
    ComPtr<foundation::IUriRuntimeClassFactory> builder;
    ComPtr<foundation::IUriRuntimeClass> target;
    ComPtr<LauncherStatics> launcher;
    ComPtr<Operation> op;
    if (FAILED(stringRef(uriClass, _countof(uriClass) - 1, &uriHeader, &uriName)) ||
        FAILED(stringRef(launcherClass, _countof(launcherClass) - 1, &launcherHeader, &launcherName)) ||
        FAILED(stringRef(uri, _countof(uri) - 1, &pageHeader, &page)) ||
        FAILED(factory(uriName, __uuidof(foundation::IUriRuntimeClassFactory), &builder)) ||
        FAILED(builder->CreateUri(page, &target)) ||
        FAILED(factory(launcherName, launcherId, &launcher)) ||
        FAILED(launcher->LaunchUriAsync(target.Get(), &op)))
        return Result::fallback;

    return waitForLaunch(op.Get());
}

Result directLaunch() {
    auto lib = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return Result::fallback;
    auto init = systemProc<decltype(&RoInitialize)>(lib, "RoInitialize");
    auto done = systemProc<decltype(&RoUninitialize)>(lib, "RoUninitialize");
    auto factory = systemProc<decltype(&RoGetActivationFactory)>(lib, "RoGetActivationFactory");
    auto stringRef = systemProc<decltype(&WindowsCreateStringReference)>(lib, "WindowsCreateStringReference");
    Result result = Result::fallback;
    if (init && done && factory && stringRef && SUCCEEDED(init(RO_INIT_MULTITHREADED))) {
        result = launchUri(factory, stringRef);
        done();
    }
    FreeLibrary(lib);
    return result;
}

int launch() {
    const auto result = directLaunch();
    if (result == Result::opened) return 0;
    if (result == Result::fallback) {
        auto execute = shell.get<decltype(&ShellExecuteExW)>("ShellExecuteExW");
        SHELLEXECUTEINFOW request = {sizeof(request)};
        request.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        request.lpVerb = L"open";
        request.lpFile = uri;
        request.nShow = SW_SHOWNORMAL;
        if (execute && execute(&request)) return 0;
    }
    MessageBoxW(nullptr, L"Could not confirm that Windows opened Display settings.", name,
                MB_OK | MB_ICONWARNING);
    return 1;
}

bool start() {
    wchar_t file[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, file, _countof(file));
    if (!n || n >= _countof(file)) return false;
    wchar_t args[_countof(command)];
    for (unsigned i = 0; i < _countof(args); ++i) args[i] = command[i];
    STARTUPINFOW startup = {sizeof(startup)};
    PROCESS_INFORMATION child = {};
    // The Windows loader can reach its peak before entry(). Apply the limit
    // to our own newly created helper before it begins loading its DLLs.
    if (!CreateProcessW(file, args, nullptr, nullptr, FALSE, CREATE_SUSPENDED,
                        nullptr, nullptr, &startup, &child)) return false;
    // A denied quota request must not prevent access to Display settings.
    SetProcessWorkingSetSizeEx(child.hProcess, 80 * 1024, budgetKiB * 1024,
                              QUOTA_LIMITS_HARDWS_MAX_ENABLE);
    const bool started = ResumeThread(child.hThread) != DWORD(-1);
    if (!started) TerminateProcess(child.hProcess, 1);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return started;
}

// Process creation can leave worker bookkeeping resident after the ordinary
// idle trim. Inspect the private working set only at the two observed
// retirement times. MinGW lacks the EX2 counter declaration.
bool aboveIdleBudget() {
    struct Counters {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T privateWorkingSet;
        ULONG64 sharedCommit;
    } counters{};
    counters.base.cb = sizeof(counters);
    return K32GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) &&
        counters.privateWorkingSet > 96 * 1024;
}
} // namespace display

void openDisplaySettings() {
    if (!display::start()) {
        launchItem(owner, display::uri, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (!owner || testing) return;
    SetTimer(owner, display::firstCleanup, 31000, nullptr);
    SetTimer(owner, display::lastCleanup, 61000, nullptr);
}
