#pragma once
// Call under the record owner's lock. Capacity is the number of entries in its array.
typedef struct {
    unsigned next, count;
} ring_index_t;
static inline unsigned ring_append_index(ring_index_t *r, unsigned capacity)
{
    unsigned index = r->next;
    r->next = (index + 1) % capacity;
    if (r->count < capacity)
        ++r->count;
    return index;
}
static inline unsigned ring_newest_index(const ring_index_t *r, unsigned capacity, unsigned offset)
{
    return (r->next + capacity - 1 - offset) % capacity;
}
