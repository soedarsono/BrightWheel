// SPDX-License-Identifier: Apache-2.0
#pragma once

// Experimental, x64 Windows only. The public Magnification API is the default.
// Only this build of User32 has been tested. No library reference is acquired.
namespace LocalColor {
using Session = BOOL(WINAPI*)(UINT, void*);
using Lens = BOOL(WINAPI*)(HWND, UINT, UINT, void*);
static Session session;
static Lens lens;
static bool ready;
static bool supported(HMODULE module) {
#ifdef _WIN64
    auto resource = FindResourceW(module, MAKEINTRESOURCEW(1), RT_VERSION);
    if (!resource || SizeofResource(module, resource) < 40 + sizeof(VS_FIXEDFILEINFO))
        return false;
    auto data = static_cast<const WORD*>(LockResource(LoadResource(module, resource)));
    if (!data || data[1] < sizeof(VS_FIXEDFILEINFO) || data[2] != 0)
        return false;
    // VS_VERSION_INFO has a 6-byte header, UTF-16 key including NUL, then padding.
    static constexpr wchar_t key[] = L"VS_VERSION_INFO";
    for (unsigned i = 0; i < _countof(key); ++i)
        if (data[3 + i] != key[i])
            return false;
    auto info = reinterpret_cast<const VS_FIXEDFILEINFO*>(data + 20);
    return info->dwSignature == VS_FFI_SIGNATURE && info->dwFileVersionMS == MAKELONG(0, 10) &&
           info->dwFileVersionLS == MAKELONG(10248, 26100);
#else
    (void)module;
    return false;
#endif
}
static BOOL WINAPI close() {
    if (ready) {
        if (!lens(HWND_MESSAGE, 1, 0, nullptr))
            return FALSE;
        ready = false;
    }
    return session(1, nullptr);
}
static bool open(ColorApi& api) {
    auto ui = GetModuleHandleW(L"user32.dll");
    if (!ui || !supported(ui))
        return false;
    session = systemProc<Session>(ui, "ControlMagnification");
    lens = systemProc<Lens>(ui, "SetMagnificationLensCtxInformation");
    auto read = systemProc<decltype(api.read)>(ui, "GetMagnificationDesktopColorEffect");
    auto write = systemProc<decltype(api.write)>(ui, "SetMagnificationDesktopColorEffect");
    if (!session || !lens || !read || !write || !session(0, nullptr))
        return false;
    ready = lens(HWND_MESSAGE, 0, 0, nullptr) != FALSE;
    MAGCOLOREFFECT current = {};
    if (!ready || !read(&current)) {
        close();
        return false;
    }
    api = {nullptr, nullptr, close, read, write};
    return true;
}
} // namespace LocalColor
