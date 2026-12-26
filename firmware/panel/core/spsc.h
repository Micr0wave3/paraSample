#ifndef PS_SPSC_H
#define PS_SPSC_H

/* A lock-free queue from one core to the other: one writer, one reader, a
 * fixed item size and a power-of-two length.
 *
 * Portable C11. The writer alone changes `head`, the reader alone changes
 * `tail`. An item is copied in before the new head is published (release) and
 * read after the head was seen (acquire), so the reader never sees half of
 * one. Neither side ever waits. */

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t *store; /* length * size bytes */
    uint32_t length, size;
    _Atomic uint32_t head, tail; /* items written and read, both roll over */
} spsc;

/* Before either side uses it. */
static inline void spsc_init(spsc *q, void *store, uint32_t length,
                             uint32_t size)
{
    q->store = store;
    q->length = length;
    q->size = size;
    atomic_init(&q->head, 0);
    atomic_init(&q->tail, 0);
}

/* Writer: false if the queue is full, and nothing is written. */
static inline bool spsc_put(spsc *q, const void *item)
{
    uint32_t head = atomic_load_explicit(&q->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&q->tail, memory_order_acquire);
    if (head - tail >= q->length) {
        return false;
    }
    memcpy(q->store + (head & (q->length - 1)) * q->size, item, q->size);
    atomic_store_explicit(&q->head, head + 1, memory_order_release);
    return true;
}

/* Reader: false if the queue is empty. */
static inline bool spsc_take(spsc *q, void *item)
{
    uint32_t tail = atomic_load_explicit(&q->tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&q->head, memory_order_acquire);
    if (head == tail) {
        return false;
    }
    memcpy(item, q->store + (tail & (q->length - 1)) * q->size, q->size);
    atomic_store_explicit(&q->tail, tail + 1, memory_order_release);
    return true;
}

#endif
