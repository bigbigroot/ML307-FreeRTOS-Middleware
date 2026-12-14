/**
 * @file test_queue.c
 * @brief V08 and V09 at public request, callback and UART boundaries.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "fake.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

#define TOPIC "/v1/device/dev/tx"

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Publish id as one byte at priority and immediately overwrite the source. @return Admission. */
static CellularError_t submit(uint8_t id, CellularPriority_t priority)
{
    uint8_t byte = id;
    CellularError_t result = cellular_publish(TOPIC, &byte, 1, 0, priority, id);
    byte = 0;
    return result;
}

/** Each producer owns its id and result, sharing only the launch gate. */
typedef struct
{
    atomic_bool *go;
    uint8_t id;
    CellularError_t result;
} Producer_t;

/** Submit the request described by arg once released. @return NULL. */
static void *producer(void *arg)
{
    Producer_t *p = arg;
    while (!atomic_load(p->go))
    {
    }
    p->result = submit(p->id, CELL_NORMAL);
    return NULL;
}

/** Count terminal events for id and verify expected result. @return Number of matches. */
static unsigned terminals(unsigned id, CellularError_t expected)
{
    unsigned count = 0;
    for (unsigned i = 0; i < fake.count; ++i)
    {
        CellularEvent_t e = fake.events[i];
        if (e.type == CELLULAR_EVT_PUBLISH_DONE && e.request_id == id)
        {
            assert(e.result == expected);
            ++count;
        }
    }
    return count;
}

/** Finish a one-byte transmission and compare the captured copy with hex for id. */
static void finish(unsigned id, const char *hex)
{
    fake_exchange("AT+MQTTPUB=0,\"" TOPIC "\",0,0,0,2\r", "> ");
    assert(fake.length == 2 && !memcmp(fake.tx, hex, 2));
    fake.length = 0;
    fake_modem_accept();
    assert(terminals(id, CELLULAR_OK) == 1);
}

/** Check FIFO within each priority and weighted progress under continuous high traffic. */
static void rotate(void)
{
    fake_online(70);
    fake.count = 0;
    assert(submit(1, CELL_LOW) == CELLULAR_OK);
    assert(submit(2, CELL_NORMAL) == CELLULAR_OK);
    assert(submit(3, CELL_NORMAL) == CELLULAR_OK);
    assert(submit(4, CELL_HIGH) == CELLULAR_OK);
    finish(4, "04");
    assert(submit(5, CELL_HIGH) == CELLULAR_OK);
    finish(5, "05");
    assert(submit(6, CELL_HIGH) == CELLULAR_OK);
    finish(6, "06");
    assert(submit(7, CELL_HIGH) == CELLULAR_OK);
    finish(7, "07");
    assert(submit(8, CELL_HIGH) == CELLULAR_OK);
    finish(2, "02");
    finish(3, "03");
    finish(1, "01");
    finish(8, "08");
    assert(fake.count == 8);
    assert(cellular_stop(71) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
}

/** Simulate preemption by shutdown just as a producer leaves the admission lock. */
static void shutdown_task(void)
{
    assert(cellular_stop(71) == CELLULAR_OK);
    fake_finish_stop();
}

/** Compete for three normal slots, then lose registration during a high-priority transfer. */
void test_queue(void)
{
    fake_online(70);
    fake.count = 0;
    atomic_bool go = false;
    Producer_t tasks[8];
    pthread_t threads[8];
    for (unsigned i = 0; i < 8; ++i)
    {
        tasks[i] = (Producer_t){.id = i + 1, .go = &go};
        assert(!pthread_create(&threads[i], NULL, producer, &tasks[i]));
    }
    atomic_store(&go, true);
    unsigned accepted = 0;
    for (unsigned i = 0; i < 8; ++i)
    {
        assert(!pthread_join(threads[i], NULL));
        assert(tasks[i].result == CELLULAR_OK || tasks[i].result == CELLULAR_ERR_NO_RESOURCE);
        accepted += tasks[i].result == CELLULAR_OK;
    }
    assert(accepted == 3);
    assert(submit(9, CELL_NORMAL) == CELLULAR_ERR_NO_RESOURCE);
    assert(submit(10, CELL_HIGH) == CELLULAR_OK);
    cellular_process();
    assert(submit(11, CELL_HIGH) == CELLULAR_ERR_NO_RESOURCE);
    CellularStatistics_t stats;
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.tx_pool_peak_usage == 4);
    fake_feed("+CEREG: 0\r\n");
    cellular_process();
    assert(submit(12, CELL_HIGH) == CELLULAR_ERR_OFFLINE);
    assert(cellular_stop(71) == CELLULAR_OK);
    fake_finish_stop();
    for (unsigned i = 0; i < 8; ++i)
    {
        assert(terminals(i + 1, CELLULAR_ERR_OFFLINE) == (tasks[i].result == CELLULAR_OK));
    }
    assert(terminals(10, CELLULAR_ERR_NETWORK) == 1);
    assert(!terminals(9, CELLULAR_OK) && !terminals(11, CELLULAR_OK) &&
           !terminals(12, CELLULAR_OK));
    fake = (Fake_t){0};
    fake_online(70);
    fake.after_unlock = shutdown_task;
    assert(submit(1, CELL_NORMAL) == CELLULAR_ERR_OFFLINE);
    assert(!terminals(1, CELLULAR_ERR_CANCELLED));
    fake = (Fake_t){0};
    rotate();
    fake_online(70);
    fake.count = 0;
    assert(submit(1, CELL_LOW) == CELLULAR_OK);
    assert(submit(1, CELL_HIGH) == CELLULAR_ERR_BUSY);
    assert(cellular_stop(1) == CELLULAR_ERR_BUSY);
    cellular_process();
    assert(cellular_cancel(1) == CELLULAR_ERR_BUSY);
    assert(submit(2, CELL_HIGH) == CELLULAR_OK);
    assert(cellular_cancel(2) == CELLULAR_OK);
    assert(submit(2, CELL_NORMAL) == CELLULAR_ERR_BUSY);
    assert(!fake.count);
    assert(submit(3, CELL_HIGH) == CELLULAR_OK);
    finish(1, "01");
    assert(terminals(2, CELLULAR_ERR_CANCELLED) == 1);
    assert(cellular_cancel(2) == CELLULAR_ERR_NOT_FOUND);
    assert(cellular_cancel(1) == CELLULAR_ERR_NOT_FOUND);
    finish(3, "03");
    assert(fake.count == 3);
    assert(submit(2, CELL_NORMAL) == CELLULAR_OK);
    assert(cellular_cancel(2) == CELLULAR_OK);
    assert(cellular_stop(71) == CELLULAR_OK);
    fake_finish_stop();
    assert(terminals(2, CELLULAR_ERR_CANCELLED) == 2);
    assert(fake.events[fake.count - 1].type == CELLULAR_EVT_STOPPED);
    fake = (Fake_t){0};
}
