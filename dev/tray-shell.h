// SPDX-License-Identifier: Apache-2.0
#pragma once

// Only the UI thread calls these helpers. Zero initialization works with
// the no-CRT entry point. Never keep a function pointer across close().
struct ShellModule {
    HMODULE dll;
    decltype(&Shell_NotifyIconGetRect) rectangle;
    template <class Fn> Fn get(const char* name) {
        if (!dll)
            dll = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? systemProc<Fn>(dll, name) : nullptr;
    }
    // Cache only the entry point. Each hover still checks Explorer's live position.
    bool area(const NOTIFYICONIDENTIFIER& id, RECT& r) {
        if (!rectangle) rectangle = get<decltype(rectangle)>("Shell_NotifyIconGetRect");
        return rectangle && SUCCEEDED(rectangle(&id, &r)) && !IsRectEmpty(&r);
    }
    void close() {
        auto old = dll;
        dll = nullptr;
        rectangle = nullptr;
        if (old)
            FreeLibrary(old);
    }
};
ShellModule shell = {};

bool sendTray(DWORD command, NOTIFYICONDATAW& data) {
    // NIM_ADD can bring in extra shell dependencies that normal tray calls
    // never use. Give it a short-lived reference. Keep the module obtained
    // by NIM_SETVERSION for subsequent rectangle queries and icon changes.
    // A reentrant callback cannot release the reference held by its caller.
    ShellModule registration = {};
    auto& api = command == NIM_ADD ? registration : shell;
    auto fn = api.get<decltype(&Shell_NotifyIconW)>("Shell_NotifyIconW");
    bool ok = fn && fn(command, &data) != FALSE;
    registration.close();
    return ok;
}

void launchItem(HWND parent, const wchar_t* target, const wchar_t* args, int show) {
    auto fn = shell.get<decltype(&ShellExecuteW)>("ShellExecuteW");
    if (!fn || INT_PTR(fn(nullptr, L"open", target, args, nullptr, show)) <= 32)
        MessageBoxW(parent, L"Windows could not open the requested item.", L"BrightWheel",
                    MB_OK | MB_ICONWARNING);
}
