#pragma once

#include <stddef.h>
#include <string.h>

/* The caller serializes access; overflow retains the newest bytes. */
typedef struct {
    char *data;
    size_t capacity;
    size_t head;
    size_t tail;
    size_t count;
} byte_ring_t;

static inline void byte_ring_write(byte_ring_t *ring, const char *data, size_t length)
{
    if (length == 0) {
        return;
    }
    if (length > ring->capacity) {
        data += length - ring->capacity;
        length = ring->capacity;
    }
    size_t free_bytes = ring->capacity - ring->count;
    if (length > free_bytes) {
        size_t discard = length - free_bytes;
        ring->tail = (ring->tail + discard) % ring->capacity;
        ring->count -= discard;
    }
    size_t first = ring->capacity - ring->head;
    if (first > length) {
        first = length;
    }
    memcpy(ring->data + ring->head, data, first);
    memcpy(ring->data, data + first, length - first);
    ring->head = (ring->head + length) % ring->capacity;
    ring->count += length;
}

static inline size_t byte_ring_read(byte_ring_t *ring, char *data, size_t length)
{
    if (length > ring->count) {
        length = ring->count;
    }
    if (length == 0) {
        return 0;
    }
    size_t first = ring->capacity - ring->tail;
    if (first > length) {
        first = length;
    }
    memcpy(data, ring->data + ring->tail, first);
    memcpy(data + first, ring->data, length - first);
    ring->tail = (ring->tail + length) % ring->capacity;
    ring->count -= length;
    return length;
}
