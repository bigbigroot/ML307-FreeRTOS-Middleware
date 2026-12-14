/** @file Caller-owned, byte-oriented ring buffer with one reserved slot. */
#ifndef RING_BUFFER_H
#define RING_BUFFER_H
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Aligned ring indexes followed by trailing byte storage.
 * Supply the total storage size (including both indexes and the reserved slot)
 * to each operation that takes size. The caller synchronizes shared access.
 */
typedef struct
{
    uint16_t start; /**< Read index. */
    uint16_t end; /**< Write index. */
    uint8_t mem[]; /**< Caller-provided byte storage. */
} RingBuffer_t;

/** Reset the indexes of rb. The content of the storage is unspecified. */
static inline void ringbuffer_init(RingBuffer_t *rb)
{
    rb->start = 0;
    rb->end = 0;
}

/** @return Borrowed read pointer in rb. Use ringbuffer_try_to_read for its span. */
static inline uint8_t *ringbuffer_read_ptr(RingBuffer_t *rb)
{
    return rb->mem + rb->start;
}

/** @return Borrowed write pointer in rb. Use ringbuffer_try_to_write for its span. */
static inline uint8_t *ringbuffer_write_ptr(RingBuffer_t *rb)
{
    return rb->mem + rb->end;
}

/** @return True if rb has no bytes to consume. */
static inline bool ringbuffer_is_empty(RingBuffer_t *rb)
{
    return rb->start == rb->end;
}

/** @return Forward distance from start to end, modulo the byte storage in size. */
static inline uint16_t ringbuffer_pos_distance(uint16_t start, uint16_t end, uint16_t size)
{
    uint32_t slots = size - sizeof(RingBuffer_t);
    return (uint16_t)((slots + end - start) % slots);
}

/** @return Position pos advanced by num, modulo the byte storage in size. */
static inline uint16_t ringbuffer_pos_plus(uint16_t pos, uint16_t num, uint16_t size)
{
    uint32_t slots = size - sizeof(RingBuffer_t);
    return (uint16_t)(((uint32_t)pos + num) % slots);
}

/** @return Bytes available for reading from rb with total size. */
uint16_t ringbuffer_used(RingBuffer_t *rb, uint16_t size);
/** @return Bytes available for writing to rb with total size. */
uint16_t ringbuffer_unused(RingBuffer_t *rb, uint16_t size);

/** @return True if all usable bytes of rb with total size are occupied. */
static inline bool ringbuffer_is_full(RingBuffer_t *rb, uint16_t size)
{
    return ringbuffer_pos_plus(rb->end, 1, size) == rb->start;
}

/** @return Contiguous span up to len bytes writable to rb with total size. */
uint16_t ringbuffer_try_to_write(RingBuffer_t *rb, uint16_t len, uint16_t size);
/** @return Contiguous span up to len bytes readable from rb with total size. */
uint16_t ringbuffer_try_to_read(RingBuffer_t *rb, uint16_t len, uint16_t size);

/** Copy up to len bytes from data to rb with total size. @return Bytes written. */
uint16_t ringbuffer_write(RingBuffer_t *rb, const uint8_t *data, uint16_t len, uint16_t size);
/** Copy up to len bytes from rb with total size to data. @return Bytes read. */
uint16_t ringbuffer_read(RingBuffer_t *rb, uint8_t *data, uint16_t len, uint16_t size);

/** Commit up to num bytes to rb with total size. @return Actual write index advance. */
uint16_t ringbuffer_write_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size);
/** Consume up to num bytes from rb with total size. @return Actual read index advance. */
uint16_t ringbuffer_read_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size);

#ifdef __cplusplus
}
#endif
#endif
