/**
 * @file ml307_monitor.h
 * @brief Periodic checks while connected to ML307.
 */

#ifndef ML307_MONITOR_H
#define ML307_MONITOR_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_network.h"

#ifndef CFG_CELLULAR_MQTT_CHECK_MS
#define CFG_CELLULAR_MQTT_CHECK_MS 60000U
#endif
#ifndef CFG_CELLULAR_REG_CHECK_MS
#define CFG_CELLULAR_REG_CHECK_MS 60000U
#endif
#ifndef CFG_CELLULAR_CSQ_MS
#define CFG_CELLULAR_CSQ_MS 30000U
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Timestamps for each check, plus the outstanding query's result. */
typedef struct
{
    uint32_t mqtt, registration, signal;
    int32_t value;
    const AtDescriptor_t *query;
} Ml307Monitor_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Schedule one due check in monitor for connection on idle at at time now. */
void ml307_monitor_schedule(Ml307Monitor_t *monitor, uint8_t connection, AtEngine_t *at,
                            uint32_t now);

/** Apply monitor result to net and locked status unless a URC already invalidated it. */
void ml307_monitor_result(Ml307Monitor_t *monitor, AtResult_t result, Ml307Network_t *net,
                          CellularStatus_t *status);

#endif
