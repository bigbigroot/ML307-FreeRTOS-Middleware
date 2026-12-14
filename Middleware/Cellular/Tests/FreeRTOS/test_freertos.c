/**
 * @file test_freertos.c
 * @brief Verify the Port using a deterministic FreeRTOS kernel fixture.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "task.h"
#include "cellular_port_freertos.h"
#include "cellular_port.h"
#include <assert.h>
#include <setjmp.h>

/** Trap the fake scheduler after one loop with backlog and one timed wait. */
static jmp_buf finished;

/** Number of completed worker passes during the loop check. */
static unsigned passes;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Simulate the core's scheduling advice. @return Zero then 10 milliseconds. */
uint32_t cellular_process(void)
{
    ++passes;
    return passes == 1 ? 0 : 10;
}

/** Test-owned simulated tick counter. */
static TickType_t ticks;

/** @return Simulated kernel tick count. */
TickType_t xTaskGetTickCount(void)
{
    return ticks;
}

/** Pending notification word owned by the simulated scheduler. */
static uint32_t pending;

/** Last timeout requested from the scheduler. */
static TickType_t wait_ticks;

/** @return Handle of the only simulated task. */
TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    return &pending;
}

/** OR bits into task according to action. @return pdTRUE. */
BaseType_t xTaskNotify(TaskHandle_t task, uint32_t bits, eNotifyAction action)
{
    assert(task == &pending && action == eSetBits);
    pending |= bits;
    return pdTRUE;
}

/** Notify task with bits and action, setting woken. @return pdTRUE. */
BaseType_t xTaskNotifyFromISR(TaskHandle_t task, uint32_t bits, eNotifyAction action,
                              BaseType_t *woken)
{
    *woken = pdTRUE;
    return xTaskNotify(task, bits, action);
}

/** Apply entry and exit masks, store value and timeout. @return Notification state. */
BaseType_t xTaskNotifyWait(uint32_t entry, uint32_t exit_mask, uint32_t *value, TickType_t timeout)
{
    if (passes)
    {
        assert(timeout == (passes == 1 ? 0U : 2U));
        if (passes == 2)
        {
            longjmp(finished, 1);
        }
    }
    wait_ticks = timeout;
    pending &= ~entry;
    *value = pending;
    pending &= ~exit_mask;
    return *value != 0U;
}

/** @return Zero after all Port checks pass. */
int main(void)
{
    ticks = UINT32_MAX - 1U;
    uint32_t base = cellular_freertos_time_ms();
    ticks++;
    assert(cellular_freertos_time_ms() - base == 7U);
    ticks++;
    assert(cellular_freertos_time_ms() - base == 15U);
    ticks += 126U;
    assert(cellular_freertos_time_ms() - base == 1000U);
    cellular_freertos_bind();
    cellular_freertos_wake();
    cellular_freertos_notify_isr(PORT_WAKE_UART_RX);
    cellular_freertos_notify_isr(PORT_WAKE_UART_RX | PORT_WAKE_UART_TX_DONE);
    assert(cellular_freertos_wait(10U) ==
           (PORT_WAKE_REQUEST | PORT_WAKE_UART_RX | PORT_WAKE_UART_TX_DONE));
    assert(wait_ticks == 2U);
    assert(cellular_freertos_wait(0U) == 0U && wait_ticks == 0U);
    assert(cellular_freertos_wait(1U) == 0U && wait_ticks == 1U);
    assert(cellular_freertos_wait(UINT32_MAX) == 0U && wait_ticks == 549755814U);
    if (!setjmp(finished))
    {
        cellular_freertos_run();
    }
    assert(passes == 2);
    return 0;
}
