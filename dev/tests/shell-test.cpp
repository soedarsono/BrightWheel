// SPDX-License-Identifier: Apache-2.0
// Simulate an expensive first registration and a retained, reusable shell.
// No real icon, window, process setting or registry value changes here.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cassert>
static unsigned opens, closes, depth, calls, rectLookups;
static RECT position{4, 8, 24, 28};
static HRESULT WINAPI query(const NOTIFYICONIDENTIFIER* id, RECT* r) {
    assert(id->uID == 1);
    *r = position;
    return S_OK;
}
static bool failOpen, failLookup, failAdd;
static HMODULE load(const wchar_t* file, HANDLE reserved, DWORD flags) {
    assert(!lstrcmpW(file, L"shell32.dll") && !reserved && flags == LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (failOpen)
        return nullptr;
    ++opens;
    return reinterpret_cast<HMODULE>(static_cast<UINT_PTR>(opens));
}
static BOOL dispose(HMODULE dll) {
    assert(dll && !depth);
    ++closes;
    return TRUE;
}
static BOOL WINAPI icon(DWORD command, NOTIFYICONDATAW* ni) {
    assert(ni && ni->uID == 1);
    ++depth;
    ++calls;
    if (command == NIM_SETVERSION)
        assert(ni->uVersion == NOTIFYICON_VERSION_4);
    --depth;
    return !(failAdd && command == NIM_ADD);
}
static FARPROC lookup(HMODULE dll, const char* name) {
    assert(dll);
    if (!lstrcmpA(name, "Shell_NotifyIconGetRect")) {
        ++rectLookups;
        return failLookup ? nullptr : reinterpret_cast<FARPROC>(query);
    }
    if (!lstrcmpA(name, "Shell_NotifyIconW") && !failLookup)
        return reinterpret_cast<FARPROC>(icon);
    return nullptr;
}
template <class T> T systemProc(HMODULE module, const char* n) {
    return reinterpret_cast<T>(lookup(module, n));
}
#define LoadLibraryExW load
#define FreeLibrary dispose
#include "../tray-shell.h"
#undef LoadLibraryExW
#undef FreeLibrary
int main() {
    NOTIFYICONDATAW ni = {};
    ni.cbSize = sizeof ni;
    ni.uID = 1;
    ni.uVersion = NOTIFYICON_VERSION_4;
    failOpen = true;
    assert(!sendTray(NIM_ADD, ni) && !opens && !closes);
    failOpen = false;
    failLookup = true;
    assert(!sendTray(NIM_ADD, ni));
    failLookup = false;
    failAdd = true;
    assert(!sendTray(NIM_ADD, ni));
    failAdd = false;
    assert(sendTray(NIM_ADD, ni));
    // A successful registration should survive a failed second library load.
    failOpen = true;
    if (!sendTray(NIM_SETVERSION, ni)) {
        puts("FAIL: version negotiation required reloading the shell");
        return 1;
    }
    failLookup = true;
    for (int i = 0; i < 100; ++i)
        assert(sendTray(NIM_MODIFY, ni));
    assert(sendTray(NIM_DELETE, ni) && calls == 104 && opens == closes + 1);
    failOpen = false;
    NOTIFYICONIDENTIFIER id = {sizeof(id)};
    id.uID = 1;
    RECT observed{};
    failLookup = true;
    assert(!shell.area(id, observed));
    failLookup = false;
    assert(shell.area(id, observed) && EqualRect(&observed, &position));
    OffsetRect(&position, 44, 10);
    assert(shell.area(id, observed) && EqualRect(&observed, &position));
    SetRectEmpty(&position);
    assert(!shell.area(id, observed) && rectLookups == 2);
    shell.close();
    shell.close();
    assert(closes == opens && !shell.rectangle);
    failLookup = true;
    assert(!sendTray(NIM_MODIFY, ni)); // Do not call an export after unloading it.
    failLookup = false;
    position = {20, 40, 52, 72};
    assert(shell.area(id, observed) && rectLookups == 3);
    shell.close();
    assert(opens == closes);
    puts("PASS: live tray rectangle, missed lookup, moved icon, empty rectangle, close and reopen");
    puts("PASS: shell load failure, missing API, add retry, version negotiation, cached updates, "
         "balanced close");
}
