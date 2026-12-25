// SPDX-License-Identifier: Apache-2.0
#pragma once

// Fixed-size UTF-16 output. Capacity includes the terminator. Callers provide
// buffers sized for the longest supported value; excess text is truncated.
class Text {
    wchar_t* next;
    size_t room;

  public:
    Text(wchar_t* out, size_t capacity) : next(out), room(capacity) {
        if (room)
            *next = 0;
    }
    template <size_t N> explicit Text(wchar_t (&out)[N]) : Text(out, N) {}

    void character(wchar_t ch) {
        if (room > 1) {
            *next++ = ch;
            *next = 0;
            --room;
        }
    }
    void append(const wchar_t* value) {
        while (*value && room > 1)
            character(*value++);
    }
    // Screen coordinates are signed. Monitor levels can span the full DWORD range.
    void append(long long value) {
        if (value < 0)
            character(L'-');
        auto n = value < 0 ? 0ull - value : static_cast<unsigned long long>(value);
        wchar_t digits[20];
        unsigned count = 0;
        do {
            digits[count++] = wchar_t(L'0' + n % 10);
            n /= 10;
        } while (n);
        while (count)
            character(digits[--count]);
    }
    template <typename... Args> void write(Args... parts) { (append(parts), ...); }
};

// Diagnostic strings use ASCII only. WriteFile works with redirected stdout
// from a GUI process and needs no console allocation or stdio startup.
static void printLine(const wchar_t* line) {
    char bytes[256];
    size_t used = 0;
    while (*line && used + 2 < sizeof bytes)
        bytes[used++] = char(*line++);
    bytes[used++] = '\r';
    bytes[used++] = '\n';
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), bytes, DWORD(used), &written, nullptr);
}
static bool sameText(const wchar_t* left, const wchar_t* right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}
static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}
