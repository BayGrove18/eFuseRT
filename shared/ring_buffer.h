#ifndef EFUSE_RING_BUFFER_H
#define EFUSE_RING_BUFFER_H

#include <stddef.h>
#include <stdint.h>

/*
 * Lock-free Single-Producer / Single-Consumer (SPSC) byte ring buffer.
 * Capacity MUST be a power of two.
 */
typedef struct {
    uint8_t *buffer;
    uint32_t capacity;
    uint32_t mask;
    volatile uint32_t head; /* Written only by producer */
    volatile uint32_t tail; /* Written only by consumer */
    volatile uint32_t overflow_count;
} RingBuffer;

uint8_t ring_init(RingBuffer *rb, uint8_t *storage, uint32_t capacity_pow2);
void ring_reset(RingBuffer *rb);

uint32_t ring_available(const RingBuffer *rb);
uint32_t ring_free(const RingBuffer *rb);

uint8_t ring_push(RingBuffer *rb, uint8_t byte);
uint32_t ring_push_block(RingBuffer *rb, const uint8_t *data, uint32_t len);
uint8_t ring_pop(RingBuffer *rb, uint8_t *byte);
uint32_t ring_pop_block(RingBuffer *rb, uint8_t *out, uint32_t max_len);

/*
 * Pure DMA circular ring drain helper.
 * Unified HT / TC / IDLE handler: computes newly received bytes strictly from
 * live DMA write_idx rather than hardcoding half/full indices, avoiding stale
 * wrap-around data injection when IDLE races with HT/TC.
 */
uint32_t dma_ring_drain_step(const uint8_t *dma_ring,
                             uint32_t ring_size,
                             uint16_t *read_idx,
                             uint16_t write_idx,
                             RingBuffer *dst_rb);

#endif /* EFUSE_RING_BUFFER_H */
