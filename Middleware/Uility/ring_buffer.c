/**
 * @file ring_buffer.c
 * @author weigen huang (sentek)
 * @brief 
 * @version 0.1
 * @date 2025-03-03
 * 
 * @copyright Copyright (c) 2025 Sentek Co., Ltd. All rights reserved.
 * 
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ring_buffer.h"
#include "string.h"
#include "uility.h"

/* -------------------------------------------------------------------------------------------- */
/*                                           Functions                                          */
/* -------------------------------------------------------------------------------------------- */


/**
 * @brief return the number of the data, that the ring buffer contains.
 * 
 * @param rb the point of the ring buffer structure
 * @param size the 
 * @return uint16_t 
 */
uint16_t ringbuffer_unused(RingBuffer_t *rb, uint16_t size)
{
    return ringbuffer_pos_distance(rb->end + 1, rb->start, size);
}

/**
 * @brief return the space, that can store the data.
 * 
 * @param rb the point of the ring buffer structure
 * @param size 
 * @return uint16_t 
 */
uint16_t ringbuffer_used(RingBuffer_t *rb, uint16_t size)
{
    return ringbuffer_pos_distance(rb->start, rb->end, size);
}

/**
 * @brief the number of the data can write once
 * 
 * @param rb the point of the ring buffer structure
 * @param w_len the length of the data need to be written
 * @param rb_size the ringbuffer's size
 * @return uint16_t the number of the data can write directly
 */
uint16_t ringbuffer_try_to_write(
    RingBuffer_t *rb,
    uint16_t w_len,
    uint16_t rb_size)
{
    w_len = Min16(
        ((rb_size - sizeof(RingBuffer_t)) - rb->end), w_len
    );

    w_len = Min16(ringbuffer_unused(rb, rb_size), w_len);
    return w_len;
}

/**
 * @brief the number of the data can read directly
 * 
 * @param rb the point of the ring buffer structure
 * @param w_len the length of the data need to be read
 * @param rb_size the ringbuffer's size
 * @return uint16_t the number of the data can read directly
 */
uint16_t ringbuffer_try_to_read(
    RingBuffer_t *rb, 
    uint16_t w_len, 
    uint16_t rb_size)
{
    w_len = Min16(
        ((rb_size - sizeof(RingBuffer_t)) - rb->start), w_len
    );

    w_len = Min16(ringbuffer_used(rb, rb_size), w_len);
    return w_len;
}

/**
 * @brief write into the ringbuffer
 * 
 * @param rb the point of the ring buffer structure
 * @param data the point of the data's memory
 * @param len the length of the data, ought to be written
 * @param rb_size the size of the ringbuffer
 * @return uint16_t the number of the data, have been written,
 */
uint16_t ringbuffer_write(RingBuffer_t *rb, uint8_t *data, 
                    uint16_t len, uint16_t rb_size)
{
    uint16_t mem_size, remian_size, write_cnt;

    mem_size = rb_size - sizeof(RingBuffer_t);
    
    for(write_cnt = 0; (!ringbuffer_is_full(rb, rb_size)) 
        && len > write_cnt; 
        write_cnt += remian_size)
    {
        remian_size = 
        ringbuffer_try_to_write(rb, len - write_cnt, rb_size);
        memcpy(ringbuffer_write_ptr(rb), data + write_cnt, remian_size);
        rb->end = ringbuffer_pos_plus(rb->end, remian_size, rb_size);
    }

    return write_cnt;
}

/**
 * @brief read from ringbuffer
 * 
 * @param rb the point of the ring buffer structure
 * @param data the point of the data's memory
 * @param len the length of the data, want to be written
 * @param rb_size the size of the ringbuffer
 * @return uint16_t uint16_t the number of the data, have been read,
 */
uint16_t ringbuffer_read(RingBuffer_t *rb, uint8_t *data, 
                    uint16_t len, uint16_t rb_size)
{
    uint16_t mem_size, remain_size, read_cnt = 0;

    mem_size = rb_size - sizeof(RingBuffer_t);

    for(read_cnt = 0; (!ringbuffer_is_empty(rb)) 
        && len > read_cnt;
        read_cnt += remain_size)
    {
        remain_size = 
        ringbuffer_try_to_read(rb, len - read_cnt, rb_size);
        memcpy(data + read_cnt, ringbuffer_read_ptr(rb), remain_size);
        rb->start = 
            ringbuffer_pos_plus(rb->start, remain_size, rb_size);
    }

    return read_cnt;
}

/**
 * @brief 
 * 
 * @param rb the point of the ring buffer structure
 * @param num 
 * @param rb_size 
 * @return uint16_t 
 */
uint16_t ringbuffer_write_index_shift(RingBuffer_t *rb, 
                                    uint16_t num, 
                                    uint16_t rb_size)
{
    num = Min16(num, ringbuffer_unused(rb, rb_size));
    rb->end = ringbuffer_pos_plus(rb->end, num, rb_size);
    return num;
}

/**
 * @brief 
 * 
 * @param rb the point of the ring buffer structure
 * @param num 
 * @param rb_size 
 * @return uint16_t 
 */
uint16_t ringbuffer_read_index_shift(RingBuffer_t *rb,
                                        uint16_t num,
                                        uint16_t rb_size)
{
    num = Min16(num, ringbuffer_used(rb, rb_size));
    rb->start = ringbuffer_pos_plus(rb->start, num, rb_size);
    return num;
}