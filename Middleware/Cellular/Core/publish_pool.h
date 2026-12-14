/**
 * @file publish_pool.h
 * @brief Fixed publication pool. All operations require the service lock.
 */

#ifndef PUBLISH_POOL_H
#define PUBLISH_POOL_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "../Modem/ML307/ml307_publish.h"

#ifndef CFG_CELLULAR_TX_SLOTS
#define CFG_CELLULAR_TX_SLOTS 4U
#endif
#ifndef CFG_CELLULAR_TX_HIGH_RESERVED
#define CFG_CELLULAR_TX_HIGH_RESERVED 1U
#endif
_Static_assert(CFG_CELLULAR_TX_HIGH_RESERVED < CFG_CELLULAR_TX_SLOTS &&
                   CFG_CELLULAR_TX_SLOTS <= UINT8_MAX,
               "Invalid publication quota");

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Slot lifetime, including a producer copying while the worker disconnects. */
typedef enum
{
    SLOT_FREE,
    SLOT_COPYING,
    SLOT_INVALIDATED,
    SLOT_QUEUED,
    SLOT_ACTIVE,
    SLOT_CANCELLED
} SlotState_t;

/** Owned payloads and a FIFO of committed indices. */
typedef struct
{
    PublishSlot_t slots[CFG_CELLULAR_TX_SLOTS];
    uint8_t state[CFG_CELLULAR_TX_SLOTS], priority[CFG_CELLULAR_TX_SLOTS];
    uint8_t queue[CFG_CELLULAR_TX_SLOTS], count, active, turn;
} PublishPool_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Look up id in pool. @return True until the worker retires the publication. */
bool pool_contains(const PublishPool_t *pool, uint32_t id);

/** Claim space in pool for unique id at priority and update stats.
 * @return Exclusive producer storage, or NULL when quota is exhausted. */
PublishSlot_t *pool_reserve(PublishPool_t *pool, uint32_t id, CellularPriority_t priority,
                            CellularStatistics_t *stats);

/** Commit copied slot in pool if online. @return False on rollback. */
bool pool_commit(PublishPool_t *pool, PublishSlot_t *slot, bool online);

/** Claim one request from pool. @return Stable worker storage or NULL. */
const PublishSlot_t *pool_next(PublishPool_t *pool);

/** Retire the active transfer in pool. */
void pool_release(PublishPool_t *pool);

/** Cancel queued id in pool. @return Admission status. */
CellularError_t pool_cancel(PublishPool_t *pool, uint32_t id);

/** Retire cancelled requests in pool into events. A nonzero result also retires
 * queued requests and invalidates producer copies.
 * @return Number of terminal events written. */
unsigned pool_drain(PublishPool_t *pool, CellularEvent_t *events, CellularError_t result);

#endif
