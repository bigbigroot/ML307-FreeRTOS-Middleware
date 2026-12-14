/** @file Standalone tests of the ring's public copy and direct access operations. */
#include "ring_buffer.h"
#include <assert.h>
#include <string.h>

enum
{
    CAPACITY = 13, STORAGE_SIZE = sizeof(RingBuffer_t) + CAPACITY + 1
};

/** Aligned storage of exactly STORAGE_SIZE bytes, excluding outer struct padding. */
static union
{
    RingBuffer_t ring;
    uint8_t bytes[STORAGE_SIZE];
} storage;

/** @return A reproducible pseudorandom value while advancing seed. */
static uint32_t next(uint32_t *seed)
{
    *seed = *seed * 1664525U + 1013904223U;
    return *seed;
}

/** Test wrap and full/empty headroom, including partial index shifts. */
static void direct_access(void)
{
    RingBuffer_t *ring = &storage.ring;
    ringbuffer_init(ring);
    assert(ringbuffer_read(ring, NULL, 0, STORAGE_SIZE) == 0);
    uint16_t (*write_bytes)(RingBuffer_t *, uint8_t *, uint16_t, uint16_t) = ringbuffer_write;
    assert(write_bytes(ring, NULL, 0, STORAGE_SIZE) == 0);
    assert(ringbuffer_is_empty(ring));
    assert(ringbuffer_try_to_write(ring, UINT16_MAX, STORAGE_SIZE) == CAPACITY);

    memcpy(ringbuffer_write_ptr(ring), "abcdefghijklm", CAPACITY);
    assert(ringbuffer_write_index_shift(ring, UINT16_MAX, STORAGE_SIZE) == CAPACITY);
    assert(ringbuffer_is_full(ring, STORAGE_SIZE));
    assert(ringbuffer_try_to_write(ring, 1, STORAGE_SIZE) == 0);
    assert(ringbuffer_try_to_read(ring, 9, STORAGE_SIZE) == 9);
    assert(!memcmp(ringbuffer_read_ptr(ring), "abcdefghi", 9));
    assert(ringbuffer_read_index_shift(ring, 9, STORAGE_SIZE) == 9);

    assert(ringbuffer_try_to_write(ring, 9, STORAGE_SIZE) == 1);
    *ringbuffer_write_ptr(ring) = 'n';
    assert(ringbuffer_write_index_shift(ring, 1, STORAGE_SIZE) == 1);
    static const uint8_t incoming[] = "opqrstuvwx";
    assert(ringbuffer_write_const(ring, incoming, sizeof incoming - 1, STORAGE_SIZE) == 8);
    uint8_t result[CAPACITY];
    assert(ringbuffer_read(ring, result, sizeof result, STORAGE_SIZE) == CAPACITY);
    assert(!memcmp(result, "jklmnopqrstuv", CAPACITY));
    assert(ringbuffer_read_index_shift(ring, 1, STORAGE_SIZE) == 0);
    assert(ringbuffer_is_empty(ring));
}

/** Verify that a wrapped short write preserves existing bytes and the accepted prefix. */
static void short_write(void)
{
    enum { RX_CAPACITY = 1024, RX_STORAGE_SIZE = sizeof(RingBuffer_t) + RX_CAPACITY + 1 };
    union
    {
        RingBuffer_t ring;
        uint8_t bytes[RX_STORAGE_SIZE];
    } backing;
    RingBuffer_t *ring = &backing.ring;
    uint8_t queued[1000], incoming[50], output[RX_CAPACITY];
    memset(queued, 0x7F, sizeof queued);
    for (size_t i = 0; i < sizeof incoming; ++i)
    {
        incoming[i] = (uint8_t)(23U ^ i);
    }

    ringbuffer_init(ring);
    assert(ringbuffer_write(ring, queued, 32, RX_STORAGE_SIZE) == 32);
    assert(ringbuffer_read_index_shift(ring, 32, RX_STORAGE_SIZE) == 32);
    assert(ringbuffer_write(ring, queued, sizeof queued, RX_STORAGE_SIZE) == sizeof queued);
    assert(ringbuffer_write_const(ring, incoming, sizeof incoming, RX_STORAGE_SIZE) == 24);
    assert(ringbuffer_write(ring, incoming, 1, RX_STORAGE_SIZE) == 0);
    assert(ringbuffer_read(ring, output, sizeof output, RX_STORAGE_SIZE) == sizeof output);
    assert(!memcmp(output, queued, sizeof queued));
    assert(!memcmp(output + sizeof queued, incoming, 24));
    assert(output[sizeof output - 1] == 0 && ringbuffer_is_empty(ring));
}

/** Compare public ring operations with a linear reference FIFO. */
static void compare_fifo(void)
{
    RingBuffer_t *ring = &storage.ring;
    uint8_t fifo[CAPACITY], transfer[2 * CAPACITY];
    uint16_t used = 0;
    uint32_t seed = 42;
    ringbuffer_init(ring);
    for (unsigned step = 0; step < 1000; ++step)
    {
        uint32_t decision = next(&seed);
        uint16_t length = (uint16_t)(decision >> 24) % sizeof transfer;
        if (decision & (1U << 23))
        {
            for (uint16_t i = 0; i < length; ++i)
            {
                transfer[i] = (uint8_t)(next(&seed) >> 24);
            }
            uint16_t accepted = length < CAPACITY - used ? length : CAPACITY - used;
            assert(ringbuffer_write(ring, transfer, length, STORAGE_SIZE) == accepted);
            memcpy(fifo + used, transfer, accepted);
            used += accepted;
        }
        else
        {
            uint16_t count = length < used ? length : used;
            assert(ringbuffer_read(ring, transfer, length, STORAGE_SIZE) == count);
            assert(!memcmp(fifo, transfer, count));
            used -= count;
            memmove(fifo, fifo + count, used);
        }
        assert(ringbuffer_used(ring, STORAGE_SIZE) == used);
        assert(ringbuffer_unused(ring, STORAGE_SIZE) == CAPACITY - used);
        assert(ringbuffer_is_empty(ring) == (used == 0));
        assert(ringbuffer_is_full(ring, STORAGE_SIZE) == (used == CAPACITY));
    }
}

/** @return Zero when the public ring and reference FIFO agree. */
int main(void)
{
    direct_access();
    short_write();
    compare_fifo();
    return 0;
}
