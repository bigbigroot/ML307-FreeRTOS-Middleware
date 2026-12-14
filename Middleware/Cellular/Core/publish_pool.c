/**
 * @file publish_pool.c
 * @brief Bounded publication admission and scheduling under the service lock.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "publish_pool.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** @return Whether id is reserved or admitted in pool. */
bool pool_contains(const PublishPool_t *pool, uint32_t id)
{
    for (unsigned i = 0; i < CFG_CELLULAR_TX_SLOTS; ++i)
    {
        if (pool->slots[i].id == id)
        {
            return true;
        }
    }
    return false;
}

/** Reserve pool capacity for id at priority, recording peak occupancy in stats.
 * @return The producer's private slot or NULL if full. */
PublishSlot_t *pool_reserve(PublishPool_t *pool, uint32_t id, CellularPriority_t priority,
                            CellularStatistics_t *stats)
{
    unsigned used = 0, ordinary = 0, index = 0;
    for (unsigned i = 0; i < CFG_CELLULAR_TX_SLOTS; ++i)
    {
        if (pool->state[i] == SLOT_FREE)
        {
            index = i;
        }
        else
        {
            ++used;
            ordinary += pool->priority[i] != CELL_HIGH;
        }
    }
    if (used == CFG_CELLULAR_TX_SLOTS ||
        (priority != CELL_HIGH &&
         ordinary == CFG_CELLULAR_TX_SLOTS - CFG_CELLULAR_TX_HIGH_RESERVED))
    {
        return NULL;
    }
    pool->state[index] = SLOT_COPYING;
    pool->priority[index] = priority;
    pool->slots[index].id = id;
    if (stats->tx_pool_peak_usage < used + 1)
    {
        stats->tx_pool_peak_usage = used + 1;
    }
    return &pool->slots[index];
}

/** Commit slot to pool while online. @return False if shutdown or session loss raced the copy. */
bool pool_commit(PublishPool_t *pool, PublishSlot_t *slot, bool online)
{
    unsigned index = slot - pool->slots;
    if (!online || pool->state[index] == SLOT_INVALIDATED)
    {
        pool->state[index] = SLOT_FREE;
        slot->id = 0;
        return false;
    }
    pool->state[index] = SLOT_QUEUED;
    pool->queue[pool->count++] = index;
    return true;
}

/** @return Next FIFO publication in pool under 4:2:1 rotation, or NULL. */
const PublishSlot_t *pool_next(PublishPool_t *pool)
{
    const uint8_t turns[] = {CELL_HIGH,   CELL_HIGH,   CELL_HIGH, CELL_HIGH,
                             CELL_NORMAL, CELL_NORMAL, CELL_LOW};
    for (unsigned n = 0; pool->count && n < sizeof turns; ++n)
    {
        uint8_t priority = turns[pool->turn];
        pool->turn = (pool->turn + 1) % sizeof turns;
        for (unsigned i = 0; i < pool->count; ++i)
        {
            uint8_t index = pool->queue[i];
            if (pool->state[index] == SLOT_QUEUED && pool->priority[index] == priority)
            {
                pool->active = index;
                pool->state[index] = SLOT_ACTIVE;
                --pool->count;
                memmove(pool->queue + i, pool->queue + i + 1, pool->count - i);
                return &pool->slots[index];
            }
        }
    }
    return NULL;
}

/** Return the current worker slot to pool. */
void pool_release(PublishPool_t *pool)
{
    pool->state[pool->active] = SLOT_FREE;
    pool->slots[pool->active].id = 0;
}

/** Mark queued id in pool ineligible for dispatch. @return Admission status. */
CellularError_t pool_cancel(PublishPool_t *pool, uint32_t id)
{
    for (unsigned i = 0; i < CFG_CELLULAR_TX_SLOTS; ++i)
    {
        if (pool->slots[i].id == id)
        {
            if (pool->state[i] != SLOT_QUEUED)
            {
                return CELLULAR_ERR_BUSY;
            }
            pool->state[i] = SLOT_CANCELLED;
            return CELLULAR_OK;
        }
    }
    return CELLULAR_ERR_NOT_FOUND;
}

/** Retire cancellations in pool into events, flushing all on error result. @return Event count. */
unsigned pool_drain(PublishPool_t *pool, CellularEvent_t *events, CellularError_t result)
{
    if (result != CELLULAR_OK)
    {
        pool->turn = 0;
        for (unsigned i = 0; i < CFG_CELLULAR_TX_SLOTS; ++i)
        {
            if (pool->state[i] == SLOT_COPYING)
            {
                pool->state[i] = SLOT_INVALIDATED;
            }
        }
    }
    unsigned count = 0, kept = 0;
    for (unsigned i = 0; i < pool->count; ++i)
    {
        unsigned index = pool->queue[i];
        bool cancelled = pool->state[index] == SLOT_CANCELLED;
        if (cancelled || result != CELLULAR_OK)
        {
            events[count++] =
                (CellularEvent_t){.type = CELLULAR_EVT_PUBLISH_DONE,
                                  .request_id = pool->slots[index].id,
                                  .stage = CELL_ACCEPTED,
                                  .result = cancelled ? CELLULAR_ERR_CANCELLED : result};
            pool->slots[index].id = 0;
            pool->state[index] = SLOT_FREE;
        }
        else
        {
            pool->queue[kept++] = index;
        }
    }
    pool->count = kept;
    return count;
}
