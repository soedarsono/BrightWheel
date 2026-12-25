// SPDX-License-Identifier: Apache-2.0
// Simulate an expensive first registration and a retained, reusable shell.
// No real icon, window, process setting or registry value changes here.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cassert>
static unsigned opens, closes, depth, calls;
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
    assert(!sendTray(NIM_ADD, ni) && opens == 1 && closes == 1);
    failLookup = false;
    failAdd = true;
    assert(!sendTray(NIM_ADD, ni) && opens == 2 && closes == 2);
    failAdd = false;
    assert(sendTray(NIM_ADD, ni) && opens == 3 && closes == 3);
    assert(sendTray(NIM_SETVERSION, ni) && opens == 4 && closes == 3);
    for (int i = 0; i < 100; ++i)
        assert(sendTray(NIM_MODIFY, ni));
    assert(sendTray(NIM_DELETE, ni) && opens == 4 && closes == 3 && calls == 104);
    shell.close();
    shell.close();
    assert(closes == 4);
    puts("PASS: shell load failure, missing API, add retry, single startup release, cached updates, "
         "balanced close");
}
