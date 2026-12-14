/**
 * @file cellular_port_freertos.c
 * @brief FreeRTOS clock and task notification bridge.
 * @ingroup cellular_freertos
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "cellular_port_freertos.h"
#include "cellular_port.h"
#include <stdbool.h>
#include "FreeRTOS.h"
#include "task.h"

_Static_assert(sizeof(TickType_t) == sizeof(uint32_t), "Select 32-bit FreeRTOS ticks");
_Static_assert(configTICK_RATE_HZ > 0, "Invalid FreeRTOS tick frequency");

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Accumulate tick differences, preserving fractional milliseconds across wraps.
 * @return Milliseconds since the first call by the sole communication worker.
 */
uint32_t cellular_freertos_time_ms(void)
{
    static bool started;
    static TickType_t previous;
    static uint32_t milliseconds, remainder;
    TickType_t now = xTaskGetTickCount();
    TickType_t elapsed = started ? now - previous : 0U;
    previous = now;
    started = true;
    uint64_t scaled = (uint64_t)elapsed * 1000U + remainder;
    milliseconds += (uint32_t)(scaled / configTICK_RATE_HZ);
    remainder = (uint32_t)(scaled % configTICK_RATE_HZ);
    return milliseconds;
}

/** Borrowed task handle, immutable once board interrupts are enabled. */
static TaskHandle_t worker;

/** Bind the permanent worker before starting notification producers. */
void cellular_freertos_bind(void)
{
    worker = xTaskGetCurrentTaskHandle();
}

/** Wake the worker from a submitting task. */
void cellular_freertos_wake(void)
{
    (void)xTaskNotify(worker, PORT_WAKE_REQUEST, eSetBits);
}

/** Post UART bits from an eligible interrupt after committing driver state. */
void cellular_freertos_notify_isr(uint32_t bits)
{
    BaseType_t woken = pdFALSE;
    (void)xTaskNotifyFromISR(worker, bits, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

/** Round wait_ms up to finite ticks. @return Pending hints or zero on timeout. */
uint32_t cellular_freertos_wait(uint32_t wait_ms)
{
    uint64_t ticks = ((uint64_t)wait_ms * configTICK_RATE_HZ + 999U) / 1000U;
    TickType_t timeout = ticks >= portMAX_DELAY ? portMAX_DELAY - 1U : (TickType_t)ticks;
    uint32_t bits = 0;
    (void)xTaskNotifyWait(0U, UINT32_MAX, &bits, timeout);
    return bits;
}

/** Drive the permanent worker after binding. Wake bits only hint at pending work. */
void cellular_freertos_run(void)
{
    for (;;)
    {
        (void)cellular_freertos_wait(cellular_process());
    }
}
