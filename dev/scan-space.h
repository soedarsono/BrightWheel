// SPDX-License-Identifier: Apache-2.0
#pragma once
// The synchronous scan and asynchronous worker never enumerate concurrently.
// The old inventory is retired before a new scan. Two output records and two
// pieces of scratch space fit alongside the menu in the existing data page.
Arena<PHYSICAL_MONITOR, 2> scanScratch;
constexpr size_t inlineDisplays = 2;
Arena<ExternalDisplay, inlineDisplays> displayArena;
struct ScanBatch {
    PHYSICAL_MONITOR* items;
    explicit ScanBatch(DWORD n) : items(scanScratch.take(n)) {
        if (!items)
            items = static_cast<PHYSICAL_MONITOR*>(
                HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n * sizeof(PHYSICAL_MONITOR)));
        else
            for (DWORD i = 0; i < n; i++)
                items[i] = {};
    }
    ScanBatch(const ScanBatch&) = delete;
    ScanBatch& operator=(const ScanBatch&) = delete;
    ~ScanBatch() {
        if (items && items != scanScratch.slots)
            HeapFree(GetProcessHeap(), 0, items);
        if (items == scanScratch.slots)
            scanScratch.reset();
    }
};
