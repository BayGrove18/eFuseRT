#include "ring_buffer.h"

uint8_t ring_init(RingBuffer *rb, uint8_t *storage, uint32_t capacity_pow2)
{
    if (rb == NULL || storage == NULL || capacity_pow2 < 2UL ||
        (capacity_pow2 & (capacity_pow2 - 1UL)) != 0UL) {
        return 0U;
    }
    rb->buffer = storage;
    rb->capacity = capacity_pow2;
    rb->mask = capacity_pow2 - 1UL;
    rb->head = 0UL;
    rb->tail = 0UL;
    rb->overflow_count = 0UL;
    return 1U;
}

void ring_reset(RingBuffer *rb)
{
    if (rb == NULL) {
        return;
    }
    rb->head = 0UL;
    rb->tail = 0UL;
    rb->overflow_count = 0UL;
}

uint32_t ring_available(const RingBuffer *rb)
{
    if (rb == NULL) {
        return 0UL;
    }
    return rb->head - rb->tail;
}

uint32_t ring_free(const RingBuffer *rb)
{
    if (rb == NULL) {
        return 0UL;
    }
    return rb->capacity - (rb->head - rb->tail);
}

uint8_t ring_push(RingBuffer *rb, uint8_t byte)
{
    uint32_t head;
    uint32_t tail;

    if (rb == NULL || rb->buffer == NULL) {
        return 0U;
    }
    head = rb->head;
    tail = rb->tail;
    if ((head - tail) >= rb->capacity) {
        rb->overflow_count++;
        return 0U;
    }
    rb->buffer[head & rb->mask] = byte;
    rb->head = head + 1UL;
    return 1U;
}

uint32_t ring_push_block(RingBuffer *rb, const uint8_t *data, uint32_t len)
{
    uint32_t pushed = 0UL;
    uint32_t i;

    if (rb == NULL || data == NULL) {
        return 0UL;
    }
    for (i = 0UL; i < len; ++i) {
        if (ring_push(rb, data[i]) == 0U) {
            break;
        }
        ++pushed;
    }
    return pushed;
}

uint8_t ring_pop(RingBuffer *rb, uint8_t *byte)
{
    uint32_t head;
    uint32_t tail;

    if (rb == NULL || rb->buffer == NULL || byte == NULL) {
        return 0U;
    }
    head = rb->head;
    tail = rb->tail;
    if (head == tail) {
        return 0U;
    }
    *byte = rb->buffer[tail & rb->mask];
    rb->tail = tail + 1UL;
    return 1U;
}

uint32_t ring_pop_block(RingBuffer *rb, uint8_t *out, uint32_t max_len)
{
    uint32_t popped = 0UL;

    if (rb == NULL || out == NULL) {
        return 0UL;
    }
    while (popped < max_len) {
        if (ring_pop(rb, &out[popped]) == 0U) {
            break;
        }
        ++popped;
    }
    return popped;
}

uint32_t dma_ring_drain_step(const uint8_t *dma_ring,
                             uint32_t ring_size,
                             uint16_t *read_idx,
                             uint16_t write_idx,
                             RingBuffer *dst_rb)
{
    uint32_t total_pushed = 0UL;
    uint16_t r;

    if (dma_ring == NULL || read_idx == NULL || dst_rb == NULL ||
        ring_size == 0UL || write_idx >= ring_size || *read_idx >= ring_size) {
        return 0UL;
    }

    r = *read_idx;
    if (write_idx > r) {
        uint32_t len = (uint32_t)(write_idx - r);
        total_pushed = ring_push_block(dst_rb, &dma_ring[r], len);
    } else if (write_idx < r) {
        uint32_t first = ring_size - (uint32_t)r;
        uint32_t p1 = ring_push_block(dst_rb, &dma_ring[r], first);
        uint32_t p2 = 0UL;
        if (p1 == first && write_idx > 0U) {
            p2 = ring_push_block(dst_rb, &dma_ring[0], write_idx);
        }
        total_pushed = p1 + p2;
    }

    *read_idx = write_idx;
    return total_pushed;
}
