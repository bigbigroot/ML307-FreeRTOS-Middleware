/**
 * @file task.h
 * @brief Controlled FreeRTOS task boundary for host tests.
 */

#ifndef TEST_TASK_H
#define TEST_TASK_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "FreeRTOS.h"
#include <assert.h>

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

typedef int BaseType_t;
typedef void *TaskHandle_t;

/** Notification actions supported by this fixture. */
typedef enum
{
    eSetBits
} eNotifyAction;
#define pdFALSE 0
#define pdTRUE 1
#define portYIELD_FROM_ISR(woken) assert((woken) == pdTRUE)

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** @return Simulated kernel tick count. */
TickType_t xTaskGetTickCount(void);

/** @return Current simulated worker. */
TaskHandle_t xTaskGetCurrentTaskHandle(void);

/** OR bits into task according to action. @return pdTRUE. */
BaseType_t xTaskNotify(TaskHandle_t task, uint32_t bits, eNotifyAction action);

/** Notify task with bits and action, setting woken. @return pdTRUE. */
BaseType_t xTaskNotifyFromISR(TaskHandle_t task, uint32_t bits, eNotifyAction action,
                              BaseType_t *woken);

/** Simulate entry/exit masks, output value and timeout. @return Notification state. */
BaseType_t xTaskNotifyWait(uint32_t entry, uint32_t exit_mask, uint32_t *value, TickType_t timeout);

#endif
