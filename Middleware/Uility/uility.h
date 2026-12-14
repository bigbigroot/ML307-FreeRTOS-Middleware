/**
 * @file uility.h
 * @author weigen huang (sentek)
 * @brief The Header file of the uility function
 * @version 0.1
 * @date 2025-03-08
 * 
 * @copyright Copyright (c) 2025 Sentek Co., Ltd. All rights reserved.
 * 
 */

#ifndef UILITY_H
#define UILITY_H

/**
 * @defgroup Library_uility Uility Module
 * @{
 */

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <cmsis_compiler.h>
#include <stdint.h>

/* -------------------------------------------------------------------------------------------- */
/*                                           Funtions                                           */
/* -------------------------------------------------------------------------------------------- */
/**
 * @brief Calculate the Average of the two unsigned number
 * 
 */
#define U_AVERAGE(n1, n2)   (((n1 ^ n2) >> 1) + (n1 & n2))


/**
 * @brief calculate the Exclusive or vaule of all the bytes in a memory region
 * 
 * @param buf buf the start pointer of the memory
 * @param len length of the memory
 * @return uint8_t the Exclusive or vaule
 */
__STATIC_INLINE uint8_t Exclusive_OR_8bits(void *buf, int len)
{
    uint8_t xOR = 0;
    uint8_t *p = buf;

    for(; len > 0; len--)
    {
        xOR ^= *(p++);
    }

    return xOR;
}

/**
 * @brief Compare the two unsigned words and return the biggest one.
 * 
 * @param n1 signed words
 * @param n2 signed words
 * @return int32_t  the biggest value
 */
__STATIC_INLINE int32_t Max(int32_t n1, int32_t n2)
{
    int32_t diff = n1 - n2;

    return n1 - ((diff >> 31) & diff);
}


/**
 * @brief Compare the two unsigned values and return the smallest one.
 * 
 * @param n1 signed words
 * @param n2 signed words
 * @return int32_t  the smallest value
 */
__STATIC_INLINE int32_t Min(int32_t n1, int32_t n2)
{
    int32_t diff = n1 - n2;

    return n2 + ((diff >> 31) & diff);
}

/**
 * @brief return the absolute value
 * 
 * @param n the signed words
 * @return uint32_t the absolute value 
 */
__STATIC_INLINE uint32_t Abs(int32_t n)
{
    uint32_t s = (n >> 31);
    return (n + s) ^ s;
}



/**
 * @brief Compare the two unsigned values and return the smallest one.
 * 
 * @param n1 signed half words
 * @param n2 signed half words
 * @return uint32_t  the smallest value
 */
__STATIC_INLINE int16_t Max16(int16_t n1, int16_t n2)
{
    int16_t diff = n1 - n2;

    return n1 - ((diff >> 15) & diff);
}



/**
 * @brief Compare the two unsigned half words and return the smallest one.
 * 
 * @param n1 signed half words
 * @param n2 signed half words
 * @return uint32_t  the smallest value
 */
__STATIC_INLINE int16_t Min16(int16_t n1, int16_t n2)
{
    int16_t diff = n1 - n2;

    return n2 + ((diff >> 15) & diff);
}



/**
 * @brief return the absolute value
 * 
 * @param n the signed half word
 * @return uint32_t the absolute value 
 */
__STATIC_INLINE uint16_t Abs16(int16_t n)
{
    uint16_t s = (n >> 15);
    return (n + s) ^ s;
}


/**
 * @brief return the absolute value
 * 
 * @param n the signed byte (character)
 * @return uint32_t the absolute value 
 */
__STATIC_INLINE uint8_t Abs8(int8_t n)
{
    uint8_t s = (n >> 7);
    return (n ^ s) - s;
}

__STATIC_INLINE int16_t ConvertEndian16(uint16_t data)
{
    return (data >> 8) | (data << 8);
}


__STATIC_INLINE int32_t ConvertEndian32(uint32_t data)
{
    return (data >> 24) | (data << 24) |
            ((data & 0x0000ff00UL) << 16) |
            ((data & 0x00ff0000UL) >> 16);
}

 
#ifdef __cplusplus
}
#endif


/** @} */

#endif