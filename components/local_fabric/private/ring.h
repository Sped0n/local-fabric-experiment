#pragma once
#include <stdint.h>
// Call under the record owner's lock. Capacity is the number of entries in its array.
typedef struct {
    uint32_t next, count;
} ring_index_t;
static inline uint32_t ring_append_index(ring_index_t *r, uint32_t capacity)
{
    uint32_t index = r->next;
    r->next = (index + 1) % capacity;
    if (r->count < capacity) {
        ++r->count;
    }
    return index;
}
static inline uint32_t ring_newest_index(const ring_index_t *r, uint32_t capacity, uint32_t offset)
{
    return (r->next + capacity - 1 - offset) % capacity;
}
