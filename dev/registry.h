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

    // Reuse a live Run key for the optional change notification. Close it before the
    // shared registry module is released. No Run key is created here.
    struct Reader {
        HKEY key;
        decltype(&RegGetValueW) get;
        decltype(&RegCloseKey) close;
        decltype(&RegNotifyChangeKeyValue) notify;
        HANDLE changed;
        bool cached, watching;

        // The event is auto-reset. Only arm the next notification after this
        // one has fired. Without notification support, read on every menu open.
        bool current() {
            if (!watching) return false;
            DWORD status = WaitForSingleObject(changed, 0);
            if (status == WAIT_TIMEOUT) return true;
            watching = false;
            if (status != WAIT_OBJECT_0) reset();
            return false;
        }
        void arm() {
            if (changed && key && notify && !watching)
                watching = notify(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, changed, TRUE) == ERROR_SUCCESS;
        }

        void reset() {
            if (key) close(key);
            key = nullptr;
            if (changed) CloseHandle(changed);
            changed = nullptr;
            watching = false;
        }
        LONG read(const wchar_t* path, const wchar_t* valueName, void* data, DWORD* size) {
            if (!get) return Registry().read(path, valueName, RRF_RT_REG_SZ, data, size);
            if (key) {
                DWORD bytes = *size;
                LONG err = get(key, nullptr, valueName, RRF_RT_REG_SZ, nullptr, data, &bytes);
                if (err == ERROR_SUCCESS || err == ERROR_FILE_NOT_FOUND) {
                    *size = bytes;
                    return err;
                }
                // Recover if Windows or another tool replaced the key.
                reset();
            }
            return get(HKEY_CURRENT_USER, path, valueName, RRF_RT_REG_SZ, nullptr, data, size);
        }
    };
    void openReader(Reader& reader, const wchar_t* path) const {
        if (!module) return;
        reader.get = systemProc<decltype(&RegGetValueW)>(module, "RegGetValueW");
        reader.close = systemProc<decltype(&RegCloseKey)>(module, "RegCloseKey");
        const auto open = systemProc<decltype(&RegOpenKeyExW)>(module, "RegOpenKeyExW");
        HKEY key;
        if (!open || !reader.get || !reader.close) return;
        reader.notify = systemProc<decltype(reader.notify)>(module, "RegNotifyChangeKeyValue");
        if (reader.notify &&
            open(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE | KEY_NOTIFY, &key) == ERROR_SUCCESS) {
            reader.key = key;
            reader.changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        } else if (open(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
            reader.key = key;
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
