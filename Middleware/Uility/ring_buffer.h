/**
 * @file ring_buffer.h
 * @author weigen huang (sentek)
 * @brief 
 * @version 0.1
 * @date 2025-03-03
 * 
 * @copyright Copyright (c) 2025 Sentek Co., Ltd. All rights reserved.
 * 
 */


#ifndef RING_BUFFER_H
#define RING_BUFFER_H

/**
 * @defgroup Library_ring_buffer Ring Buffer Module
 * @{
 */

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                            Includes                                          */
/* -------------------------------------------------------------------------------------------- */
#include "uility.h"

/* ------------------------------------------ typedef ----------------------------------------- */

/**
 * @brief Event timer object
 * 
 */
typedef 
__PACKED_STRUCT RingBuffer_t
{
    uint16_t start; /**< Read index pointing to the next byte to consume. */
    uint16_t end; /**< Write index marking the next free position. */
    uint8_t mem[0]; /**< Flexible buffer space reserved after the control block. */
} RingBuffer_t;

/* -------------------------------------------------------------------------------------------- */
/*                                     Ring-buffer Function                                     */
/* -------------------------------------------------------------------------------------------- */
/**
 * @brief initalize a ring buffer structure
 * 
 * @param rb  the point of the ring buffer structure
 */
__STATIC_INLINE void ringbuffer_init(RingBuffer_t *rb)
{
    rb->start = 0;
    rb->end = 0;
}

/**
 * @brief get the current write point of the ring buffer
 * 
 * @param rb the point of the ring buffer
 * @return uint8_t * the write point to append the data into the buffer
 */
__STATIC_INLINE uint8_t *ringbuffer_read_ptr(RingBuffer_t *rb)
{
    return rb->mem + rb->start;
}


/**
 * @brief get the current read point of the ring buffer
 * 
 * @param rb the point of the ring buffer
 * @return uint8_t * the read point to fetch the data from the buffer
 */
__STATIC_INLINE uint8_t *ringbuffer_write_ptr(RingBuffer_t *rb)
{
    return rb->mem + rb->end;
}

/**
 * @brief check, if the buffer is empty
 * 
 * @param rb the point of the ring buffer
 * @return true the ring buffer is empty
 * @return false the ring buffer is not empty
 */
__STATIC_INLINE bool ringbuffer_is_empty(RingBuffer_t *rb)
{
    return rb->start == rb->end;
}

/**
 * @brief check the ring buffer is full
 * 
 * @param rb the point of the ring buffer
 * @param rb_size the memory size of the ring buffer object
 * @return true the ring buffer is full
 * @return false the ring buffer is not full
 */
__STATIC_INLINE bool ringbuffer_is_full(RingBuffer_t *rb, uint16_t rb_size)
{
    int16_t diff = (rb->start - rb->end) - 1;
    uint16_t mem_size = rb_size -  sizeof(RingBuffer_t);
    diff += ((diff >> 15)) & (mem_size);
    return diff == (0);    
}

/**
 * @brief return the distance between the two index
 * 
 * @param start the index at the start point
 * @param end the index at the end point 
 * @param size the memory size of the ring buffer object
 * @return uint16_t the distance between the two index
 */
__STATIC_INLINE uint16_t ringbuffer_pos_distance(uint16_t start, uint16_t end, uint16_t size)
{
    uint16_t diff, mem_size;
    mem_size = size -  sizeof(RingBuffer_t);
    diff = end - start;
    diff += (- (diff >> 15)) & mem_size;
    return diff;
}

/**
 * @brief move current index back with a certain distance 
 * 
 * @param pos the current index needed to move
 * @param num move length
 * @param size the memory size of the ring buffer object
 * @return uint16_t the index have been moved
 */
__STATIC_INLINE uint16_t ringbuffer_pos_plus(uint16_t pos, uint16_t num, uint16_t size)
{
    uint16_t acc, mem_size;
    mem_size = size -  sizeof(RingBuffer_t);
    acc = pos + num - mem_size;
    return acc + (((~(acc >> 15)) + 1) & mem_size);
}

uint16_t ringbuffer_unused(RingBuffer_t *rb, uint16_t size);
uint16_t ringbuffer_used(RingBuffer_t *rb, uint16_t size);

uint16_t ringbuffer_try_to_write(RingBuffer_t *rb, uint16_t w_len, uint16_t rb_size);
uint16_t ringbuffer_try_to_read(RingBuffer_t *rb, uint16_t r_len, uint16_t rb_size);

uint16_t ringbuffer_write(RingBuffer_t *rb, uint8_t *data, 
                    uint16_t len, uint16_t rb_size);

uint16_t ringbuffer_read(RingBuffer_t *rb, uint8_t *data, 
                    uint16_t len, uint16_t rb_size);

uint16_t ringbuffer_write_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size);
uint16_t ringbuffer_read_index_shift(RingBuffer_t *rb, uint16_t num, uint16_t size);
#ifdef __cplusplus
}
#endif


/** @} */

#endif /* RING_BUFFER_H */