// SPDX-License-Identifier: Apache-2.0
#pragma once
// Typed arenas for trivially destructible, fixed-size records. No shared bump
// cursor between the UI and the scan worker. A reset releases the entire group.
template <class T, size_t N> struct Arena {
    static_assert(__is_trivially_copyable(T));
    T slots[N];
    size_t used = 0;
    T* take(size_t count = 1) {
        if (!count || count > N - used)
            return nullptr;
        T* result = slots + used;
        used += count;
        return result;
    }
    void reset() { used = 0; }
};
