// SPDX-License-Identifier: Apache-2.0
// The real Run key is never modified. Simulate a changing value, deletion
// and replacement, then check the read-only API against current Windows.
#include "../BrightWheel.cpp"
#include <cassert>
#include <cstdio>

static const HKEY sample = reinterpret_cast<HKEY>(UINT_PTR(7));
static int closed;
static LONG reply;
static DWORD setting;
static LONG WINAPI mockClose(HKEY key) {
    assert(key == sample);
    ++closed;
    return ERROR_SUCCESS;
}
static LONG WINAPI mockRead(HKEY key, LPCWSTR path, LPCWSTR value, DWORD flags,
                            LPDWORD, PVOID data, LPDWORD bytes) {
    assert(flags == RRF_RT_REG_SZ && *bytes == sizeof(DWORD));
    assert(sameText(value, name));
    if (key == sample) {
        assert(path == nullptr);
        if (reply) {
            *bytes = 123;
            return reply;
        }
    } else {
        assert(key == HKEY_CURRENT_USER && sameText(path, run));
    }
    *static_cast<DWORD*>(data) = setting;
    return ERROR_SUCCESS;
}
// Exercise the notification path using a real event and a simulated key.
// The tests never modify an actual startup value.
static unsigned arms, queries;
static bool enabled, pending, deny;
static LONG WINAPI mockNotify(HKEY key, BOOL subtree, DWORD filter, HANDLE changed, BOOL async) {
    assert(key == sample && !subtree && filter == REG_NOTIFY_CHANGE_LAST_SET && changed && async);
    assert(!pending);
    ++arms;
    pending = !deny;
    return deny ? ERROR_ACCESS_DENIED : ERROR_SUCCESS;
}
static LONG WINAPI mockStartup(HKEY key, LPCWSTR path, LPCWSTR value, DWORD flags,
                               LPDWORD, PVOID data, LPDWORD bytes) {
    assert(key == sample && !path && sameText(name, value) && flags == RRF_RT_REG_SZ);
    ++queries;
    if (!enabled) return ERROR_FILE_NOT_FOUND;
    DWORD n = GetModuleFileNameW(nullptr, static_cast<wchar_t*>(data), *bytes / sizeof(wchar_t));
    assert(n > 0 && n < MAX_PATH);
    *bytes = (n + 1) * sizeof(wchar_t);
    return ERROR_SUCCESS;
}
static void verifyNotifications() {
    auto& key = startupSetting;
    key = {sample, mockStartup, mockClose, mockNotify, CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    assert(key.changed);
    assert(!starts() && arms == 1 && queries == 1);
    for (int i = 0; i < 10; ++i) assert(!starts());
    assert(arms == 1 && queries == 1);
    enabled = true;
    pending = false;
    assert(SetEvent(key.changed));
    assert(starts() && starts() && arms == 2 && queries == 2);
    pending = false;
    deny = true;
    assert(SetEvent(key.changed));
    assert(starts() && !key.watching);
    enabled = false;
    assert(!starts() && queries == 4);
    key.reset();
    assert(!key.key && !key.changed && !key.watching);
    key = {};
    puts("PASS: cached startup status, change event, single re-arm, access failure and fallback reads");
}
int main() {
    Registry::Reader reader = {sample, mockRead, mockClose};
    DWORD result, bytes;
    auto read = [&]() {
        bytes = sizeof(result);
        return reader.read(run, name, &result, &bytes);
    };
    setting = 1;
    assert(read() == ERROR_SUCCESS && result == 1);
    setting = 2;
    assert(read() == ERROR_SUCCESS && result == 2);
    reply = ERROR_FILE_NOT_FOUND;
    assert(read() == ERROR_FILE_NOT_FOUND && !closed);
    reply = ERROR_KEY_DELETED;
    setting = 3;
    assert(read() == ERROR_SUCCESS && result == 3 && closed == 1);
    reader.reset();
    assert(closed == 1 && !reader.key);
    Registry registry;
    Registry::Reader live = {};
    registry.openReader(live, run);
    wchar_t actual[512] = {}, expected[512] = {};
    DWORD n = sizeof(actual), m = sizeof(expected);
    auto a = live.read(run, name, actual, &n);
    auto b = registry.read(run, name, RRF_RT_REG_SZ, expected, &m);
    assert(a == b && (a || (m == n && sameText(actual, expected))));
    printf("PASS: changed value, missing value, deleted key, fallback and read-only comparison (handle %s)\n",
           live.key ? "available" : "unavailable");
    live.reset();
    live.reset();
    verifyNotifications();
}
