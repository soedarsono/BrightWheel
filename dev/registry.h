// SPDX-License-Identifier: Apache-2.0
#pragma once

// Prefer the Windows registry API set. The host can already be mapped even
// when loading the full Advapi32 facade would bring in extra dependencies.
class Registry {
    HMODULE module =
        LoadLibraryExW(L"api-ms-win-core-registry-l1-1-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

  public:
    Registry() {
        if (module && GetProcAddress(module, "RegGetValueW") &&
            GetProcAddress(module, "RegSetKeyValueW") && GetProcAddress(module, "RegDeleteKeyValueW"))
            return;
        if (module)
            FreeLibrary(module);
        module = LoadLibraryExW(L"advapi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    ~Registry() {
        if (module)
            FreeLibrary(module);
    }

    LONG read(const wchar_t* path, const wchar_t* key, DWORD flags, void* data, DWORD* size) const {
        auto get = module ? systemProc<decltype(&RegGetValueW)>(module, "RegGetValueW") : nullptr;
        return get ? get(HKEY_CURRENT_USER, path, key, flags, nullptr, data, size) : ERROR_PROC_NOT_FOUND;
    }
    LONG write(const wchar_t* path, const wchar_t* key, DWORD type, const void* data, DWORD size) const {
        auto set = module ? systemProc<decltype(&RegSetKeyValueW)>(module, "RegSetKeyValueW") : nullptr;
        return set ? set(HKEY_CURRENT_USER, path, key, type, data, size) : ERROR_PROC_NOT_FOUND;
    }
    LONG remove(const wchar_t* path, const wchar_t* key) const {
        auto del =
            module ? systemProc<decltype(&RegDeleteKeyValueW)>(module, "RegDeleteKeyValueW") : nullptr;
        return del ? del(HKEY_CURRENT_USER, path, key) : ERROR_PROC_NOT_FOUND;
    }
};
