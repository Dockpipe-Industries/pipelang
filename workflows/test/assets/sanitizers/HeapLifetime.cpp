// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Exercise an isolated native heap without allocator interposition.
#include <cstdio>
#include <optional>
#include <string_view>

#ifdef _WIN32
#include <windows.h>

class PrivateHeap {
    HANDLE handle = HeapCreate(0, 0, 0);

public:
    ~PrivateHeap() {
        if (handle)
            HeapDestroy(handle);
    }

    void* allocate() {
        return handle ? HeapAlloc(handle, 0, 32) : nullptr;
    }

    bool release(void* allocation) {
        return HeapFree(handle, 0, allocation) != FALSE;
    }

    std::optional<size_t> outstanding() const {
        // Only the main thread has access to this heap.
        PROCESS_HEAP_ENTRY entry{};
        size_t count = 0;
        while (HeapWalk(handle, &entry)) {
            if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                ++count;
        }
        if (GetLastError() != ERROR_NO_MORE_ITEMS)
            return std::nullopt;
        return count;
    }
};
#elif defined(__APPLE__)
#include <malloc/malloc.h>

class PrivateHeap {
    malloc_zone_t* zone = malloc_create_zone(0, 0);

public:
    ~PrivateHeap() {
        if (zone)
            malloc_destroy_zone(zone);
    }

    void* allocate() {
        // Intel macOS can retain a freed tiny block in its magazine and
        // still count it in blocks_in_use. Use one large, untouched mapping
        // so zone statistics account for the free immediately.
        constexpr size_t allocationBytes = 16 * 1024 * 1024;
        return zone ? malloc_zone_malloc(zone, allocationBytes) : nullptr;
    }

    bool release(void* allocation) {
        malloc_zone_free(zone, allocation);
        return true;
    }

    std::optional<size_t> outstanding() const {
        malloc_statistics_t statistics{};
        malloc_zone_statistics(zone, &statistics);
        return statistics.blocks_in_use;
    }
};
#else
#error This fixture needs a private Windows heap or macOS allocation zone
#endif

int main(int argc, char** argv) {
    if (argc != 2)
        return 2;
    const std::string_view mode(argv[1]);
    if (mode != "clean" && mode != "leak")
        return 2;

    PrivateHeap heap;
    void* allocation = heap.allocate();
    if (!allocation || heap.outstanding() != 1)
        return 3;
    if (mode == "clean" && !heap.release(allocation))
        return 4;

    const auto remaining = heap.outstanding();
    if (!remaining)
        return 5;
    if (*remaining != 0) {
        std::fprintf(stderr, "Native heap: %zu outstanding allocation(s)\n", *remaining);
        return 6;
    }
    return 0;
}
