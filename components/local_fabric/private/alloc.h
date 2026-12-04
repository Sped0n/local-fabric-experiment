#pragma once

#include "esp_heap_caps.h"

// Bulk, CPU-accessed storage only. Keep stacks, locks, DMA buffers and SDK-owned allocations on their own allocators.
// Don't take the low-priority internal reserve for bulk data if PSRAM is full.
#define FABRIC_EXTERNAL_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define FABRIC_INTERNAL_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT | MALLOC_CAP_8BIT | MALLOC_CAP_SKIP_LOW_PRIO)

static inline void *fabric_malloc(size_t bytes)
{
    return heap_caps_malloc_prefer(bytes, 2, FABRIC_EXTERNAL_CAPS, FABRIC_INTERNAL_CAPS);
}

static inline void *fabric_calloc(size_t count, size_t size)
{
    return heap_caps_calloc_prefer(count, size, 2, FABRIC_EXTERNAL_CAPS, FABRIC_INTERNAL_CAPS);
}

#ifdef __cplusplus
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

// The capability allocator guarantees word alignment, but native model arrays contain max_align_t state and
// reference-counted metadata. Keep the original allocation for free() and run normal element constructors/destructors.
template <class T>
T *fabric_new_array(size_t count)
{
    constexpr size_t alignment = alignof(T) > alignof(void *) ? alignof(T) : alignof(void *);
    constexpr size_t overhead = sizeof(void *) + alignment - 1;
    if (!count || count > (SIZE_MAX - overhead) / sizeof(T)) {
        return nullptr;
    }
    size_t bytes = count * sizeof(T);
    void *base = fabric_malloc(bytes + overhead);
    if (!base) {
        return nullptr;
    }
    void *data = static_cast<char *>(base) + sizeof(void *);
    size_t space = bytes + alignment - 1;
    std::align(alignment, bytes, data, space);
    memcpy(static_cast<char *>(data) - sizeof(base), &base, sizeof(base));
    return new (data) T[count]{};
}

template <class T>
void fabric_delete_array(T *data, size_t count)
{
    if (data) {
        void *base;
        memcpy(&base, reinterpret_cast<const char *>(data) - sizeof(base), sizeof(base));
        while (count) {
            data[--count].~T();
        }
        free(base);
    }
}
#endif
