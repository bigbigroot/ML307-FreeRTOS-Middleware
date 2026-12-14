/**
 * @file lifecycle.h
 * @brief Worker-owned timing policy for clean session retries.
 */

#ifndef CELLULAR_LIFECYCLE_H
#define CELLULAR_LIFECYCLE_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "cellular.h"

#ifndef CFG_CELLULAR_BACKOFF_BASE_S
#define CFG_CELLULAR_BACKOFF_BASE_S 2U
#endif
#ifndef CFG_CELLULAR_BACKOFF_CAP_S
#define CFG_CELLULAR_BACKOFF_CAP_S 60U
#endif
#ifndef CFG_CELLULAR_STABLE_S
#define CFG_CELLULAR_STABLE_S 60U
#endif
#ifndef CFG_CELLULAR_CONFIG_RETRY_MS
#define CFG_CELLULAR_CONFIG_RETRY_MS 60000U
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Deadlines use unsigned elapsed milliseconds across clock wrap. */
typedef struct
{
    uint32_t since, delay, base, seed;
} Retry_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Arm retry at now according to error. Seed jitter with device identity and uptime. */
static inline void retry_arm(Retry_t *retry, uint32_t now, CellularError_t error,
                             const char *identity)
{
    retry->since = now;
    if (error == CELLULAR_ERR_TLS || error == CELLULAR_ERR_MQTT_AUTH ||
        error == CELLULAR_ERR_INVALID_PARAM)
    {
        retry->delay = CFG_CELLULAR_CONFIG_RETRY_MS;
        return;
    }
    uint32_t base = retry->base ? retry->base * 2U : CFG_CELLULAR_BACKOFF_BASE_S;
    retry->base = base > CFG_CELLULAR_BACKOFF_CAP_S ? CFG_CELLULAR_BACKOFF_CAP_S : base;
    uint32_t seed = retry->seed ^ now;
    while (*identity)
    {
        seed = seed * 33U + (uint8_t)*identity++;
    }
    retry->seed = seed * 1664525U + 1013904223U;
    retry->delay = retry->base * 1000U + 1U + (retry->seed >> 16) % 250U;
}

#endif
