/**
 * @file FreeRTOS.h
 * @brief Host fixture for a 32-bit FreeRTOS tick counter at 128 Hz.
 */

#ifndef TEST_FREERTOS_H
#define TEST_FREERTOS_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <stdint.h>

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

typedef uint32_t TickType_t;
#define configTICK_RATE_HZ 128U
#define portMAX_DELAY UINT32_MAX

#endif
