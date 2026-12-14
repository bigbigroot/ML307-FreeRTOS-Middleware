/** @file Byte ring copies and direct access operations. */
#include "ring_buffer.h"
#include <string.h>

/** @return The smaller of two byte counts a and b. */
static uint16_t minimum(uint16_t a, uint16_t b)
{
    return a < b ? a : b;
}

uint16_t ringbuffer_used(RingBuffer_t *rb, uint16_t size)
{
    return ringbuffer_pos_distance(rb->start, rb->end, size);
}

uint16_t ringbuffer_unused(RingBuffer_t *rb, uint16_t size)
{
    return (uint16_t)(size - sizeof *rb - 1U - ringbuffer_used(rb, size));
}

uint16_t ringbuffer_try_to_write(RingBuffer_t *rb, uint16_t len, uint16_t size)
{
    uint16_t tail = (uint16_t)(size - sizeof *rb - rb->end);
    return minimum(tail, minimum(len, ringbuffer_unused(rb, size)));
}

uint16_t ringbuffer_try_to_read(RingBuffer_t *rb, uint16_t len, uint16_t size)
{
    uint16_t tail = (uint16_t)(size - sizeof *rb - rb->start);
    return minimum(tail, minimum(len, ringbuffer_used(rb, size)));
}

uint16_t ringbuffer_write_const(RingBuffer_t *rb, const uint8_t *data, uint16_t len, uint16_t size)
{
    uint16_t count = minimum(len, ringbuffer_unused(rb, size));
    if (count)
    {
        uint16_t first = ringbuffer_try_to_write(rb, count, size);
        memcpy(ringbuffer_write_ptr(rb), data, first);
        memcpy(rb->mem, data + first, count - first);
        rb->end = ringbuffer_pos_plus(rb->end, count, size);
    }
    return count;
}

uint16_t ringbuffer_write(RingBuffer_t *rb, uint8_t *data, uint16_t len, uint16_t size)
{
    return ringbuffer_write_const(rb, data, len, size);
}

uint16_t ringbuffer_read(RingBuffer_t *rb, uint8_t *data, uint16_t len, uint16_t size)
{
    uint16_t count = minimum(len, ringbuffer_used(rb, size));
    if (count)
    {
        uint16_t first = ringbuffer_try_to_read(rb, count, size);
        memcpy(data, ringbuffer_read_ptr(rb), first);
        memcpy(data + first, rb->mem, count - first);
        rb->start = ringbuffer_pos_plus(rb->start, count, size);
    }
    return count;
}

uint16_t ringbuffer_write_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size)
{
    num = minimum(num, ringbuffer_unused(rb, size));
    rb->end = ringbuffer_pos_plus(rb->end, num, size);
    return num;
}

uint16_t ringbuffer_read_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size)
{
    num = minimum(num, ringbuffer_used(rb, size));
    rb->start = ringbuffer_pos_plus(rb->start, num, size);
    return num;
}
