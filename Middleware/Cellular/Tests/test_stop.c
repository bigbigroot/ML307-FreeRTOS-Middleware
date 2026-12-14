/**
 * @file test_stop.c
 * @brief V09, V13 and V18 at the public service and virtual UART boundary.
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

/** Fill all four slots, then stop while waiting for a QoS 1 acknowledgement. */
void test_stop(void)
{
    fake_online(100);
    fake.count = 0;
    uint8_t byte = 42;
    assert(cellular_publish(TOPIC, &byte, 1, 1, CELL_NORMAL, 1) == CELLULAR_OK);
    fake_exchange("AT+MQTTPUB=0,\"" TOPIC "\",1,0,0,2\r", "> ");
    fake.length = 0;
    fake_modem_accept();
    for (unsigned i = 2; i <= 4; ++i)
    {
        assert(cellular_publish(TOPIC, &byte, 1, 1, i == 4 ? CELL_HIGH : CELL_NORMAL, i) ==
               CELLULAR_OK);
    }
    assert(cellular_cancel(3) == CELLULAR_OK);
    assert(cellular_stop(101) == CELLULAR_OK);
    assert(cellular_publish(TOPIC, &byte, 1, 0, CELL_HIGH, 5) == CELLULAR_ERR_OFFLINE);
    fake_exchange("AT+MQTTDISC=0\r", "+MQTTURC: \"puback\",0,18798,0\r\nOK\r\n");
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_STOPPING);
    unsigned mask = 0;
    for (unsigned i = 0; i < fake.count; ++i)
    {
        CellularEvent_t e = fake.events[i];
        if (e.type == CELLULAR_EVT_PUBLISH_DONE)
        {
            assert(e.request_id >= 1 && e.request_id <= 4 && !(mask & (1U << e.request_id)));
            mask |= 1U << e.request_id;
            assert(e.result ==
                   (e.request_id == 1 ? CELLULAR_ERR_DELIVERY_UNKNOWN : CELLULAR_ERR_CANCELLED));
            assert(e.stage == (e.request_id == 1 ? CELL_MODEM_ACCEPTED : CELL_ACCEPTED));
        }
    }
    assert(mask == 30 && fake.power);
    unsigned count = fake.count;
    fake_feed("+MQTTURC: \"conn\",0,2\r\n");
    cellular_process();
    cellular_process();
    assert(fake.count == count + 1 && fake.events[count].type == CELLULAR_EVT_STOPPED);
    assert(fake.events[count].request_id == 101 && !fake.power && !fake.sim);
    fake = (Fake_t){0};
}

/** Bound a silent disconnect at wrap and protect a UART source past forced power-off. */
void test_forced_stop(void)
{
    fake.now = UINT32_MAX - 100;
    fake_online(102);
    fake.hold = true;
    fake.abort_result = AT_TRANSPORT_BUSY;
    fake.rebuild_result = AT_TRANSPORT_ERROR;
    assert(cellular_stop(103) == CELLULAR_OK);
    cellular_process();
    const uint8_t *source = fake.source;
    assert(!memcmp(source, "AT+MQTTDISC=0\r", 14));
    fake.now += 1000;
    cellular_process();
    assert(fake.aborts == 1 && fake.power);
    fake.now += 100;
    cellular_process();
    assert(!fake.power && fake.rebuilds == 1);
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_OFF);
    assert(status.last_error == CELLULAR_ERR_UART && status.error_state == CELL_STOPPING);
    assert(fake.events[fake.count - 1].type == CELLULAR_EVT_STOPPED);
    assert(cellular_start(104) == CELLULAR_OK);
    fake.length = 0;
    fake.done = fake.batch - 1;
    cellular_process();
    assert(!fake.length && !memcmp(source, "AT+MQTTDISC=0\r", 14));
    fake.done = fake.batch;
    fake.hold = false;
    cellular_process();
    assert(fake.length == 3 && !memcmp(fake.tx, "AT\r", 3));
    assert(cellular_stop(105) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
}

/** Shared monitor fixture. */
typedef struct
{
    atomic_bool running, ready;
} Watch_t;

/** Poll coherent public snapshots while the worker advances. @return NULL. */
static void *observe(void *context)
{
    Watch_t *watch = context;
    CellularStatistics_t previous = {0};
    do
    {
        CellularStatus_t status;
        CellularStatistics_t snapshot;
        assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_BOOT);
        assert(cellular_get_statistics(&snapshot) == CELLULAR_OK);
        assert(snapshot.worker_iterations >= previous.worker_iterations);
        if (previous.worker_iterations)
        {
            assert(snapshot.last_progress_tick - previous.last_progress_tick ==
                   snapshot.worker_iterations - previous.worker_iterations);
        }
        previous = snapshot;
        atomic_store(&watch->ready, true);
    } while (atomic_load(&watch->running));
    return NULL;
}

/** Distinguish a healthy offline loop from a stalled task and drain merged wakeups. */
void test_health(void)
{
    fake.booting = true;
    assert(cellular_start(106) == CELLULAR_OK);
    cellular_process();
    Watch_t watch = {.running = true};
    pthread_t monitor;
    assert(!pthread_create(&monitor, NULL, observe, &watch));
    while (!atomic_load(&watch.ready))
    {
    }
    for (unsigned i = 0; i < 1000; ++i)
    {
        ++fake.now;
        assert(cellular_process() <= 100U);
    }
    atomic_store(&watch.running, false);
    assert(!pthread_join(monitor, NULL));
    CellularStatistics_t stats;
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.last_progress_tick == fake.now);
    fake.now += 500;
    assert(cellular_get_statistics(&stats) == CELLULAR_OK &&
           fake.now - stats.last_progress_tick >= 500);
    fake.booting = false;
    assert(cellular_process() == 32);
    for (unsigned i = 0; i < 100; ++i)
    {
        fake_feed("+X\r\n");
    }
    assert(cellular_process() == 0);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.rx_peak_usage >= 400);
    ++fake.now;
    assert(cellular_process() == 31 && !fake.used);
    assert(cellular_stop(107) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
}

/** An acknowledgement buffered before stop remains delivery evidence. */
void test_stop_ack(void)
{
    fake_online(108);
    fake.count = 0;
    uint8_t byte = 42;
    assert(cellular_publish(TOPIC, &byte, 1, 1, CELL_NORMAL, 7) == CELLULAR_OK);
    fake_exchange("AT+MQTTPUB=0,\"" TOPIC "\",1,0,0,2\r", "> ");
    fake_modem_accept();
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n");
    assert(cellular_stop(109) == CELLULAR_OK);
    fake_finish_stop();
    assert(fake.events[0].type == CELLULAR_EVT_PUBLISH_DONE && fake.events[0].request_id == 7);
    assert(fake.events[0].result == CELLULAR_OK && fake.events[0].stage == CELL_BROKER_ACKED);
    fake = (Fake_t){0};
}
