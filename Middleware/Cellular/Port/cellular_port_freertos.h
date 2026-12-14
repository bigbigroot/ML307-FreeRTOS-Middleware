/**
 * @file cellular_port_freertos.h
 * @brief FreeRTOS adaptation for the single platform communication task.
 * @defgroup cellular_freertos Cellular FreeRTOS Port
 * @{
 */

#ifndef CELLULAR_PORT_FREERTOS_H
#define CELLULAR_PORT_FREERTOS_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <stdint.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Sample only from the worker at least once per kernel tick counter wrap.
 * @return Wrapping milliseconds since the first sample.
 */
uint32_t cellular_freertos_time_ms(void);

/** Hints only. The task must drain the authoritative queues and error latches. */
enum
{
    PORT_WAKE_UART_RX = 1U << 0,
    PORT_WAKE_UART_TX_DONE = 1U << 1,
    PORT_WAKE_REQUEST = 1U << 2,
    PORT_WAKE_UART_ERROR = 1U << 3,
    PORT_WAKE_SHUTDOWN = 1U << 4
};

/** Bind the current worker once, before enabling IRQs or admitting requests.
 * Reserve notification index zero for this worker's entire lifetime.
 */
void cellular_freertos_bind(void);

/** CellularPort_t wake hook for task-context requests, including stop. */
void cellular_freertos_wake(void);

/** Notify after publishing bytes, completion generations or latched errors.
 * @param bits Combination of PORT_WAKE_UART_* flags.
 */
void cellular_freertos_notify_isr(uint32_t bits);

/** Wait in the worker after checking all work sources.
 * @param wait_ms Minimum of the next deadline and monitor interval, zero if work remains.
 * @return Coalesced notification bits or zero on timeout.
 */
uint32_t cellular_freertos_wait(uint32_t wait_ms);

/** Run forever in the bound communication task after platform setup. */
void cellular_freertos_run(void);
#endif

/** @} */
