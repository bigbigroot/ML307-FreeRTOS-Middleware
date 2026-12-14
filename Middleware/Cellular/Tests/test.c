/**
 * @file test.c
 * @brief Host tests at the service API and injected Port boundary.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "cellular.h"
#include "fake.h"
#include <assert.h>
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Check concurrent publication and cancellation. */
void test_queue(void);

/** Check orderly and forced shutdown. */
void test_stop(void);

/** Check isolated TX storage on restart. */
void test_forced_stop(void);

/** Check health during prolonged offline operation. */
void test_health(void);

/** Check delivery evidence pending at shutdown. */
void test_stop_ack(void);

/** Check AT behaviour outside the public service. */
void test_at(void);

/** Check streamed downstream notifications. */
void test_rx(void);

/** Validate V05, V11 and V12. */
void test_recovery(void);

/** Check bounded startup and recovery. */
void test_lifecycle(void);

/** Exercise two start/sync/stop cycles. @return Zero when assertions hold. */
int main(void)
{
    test_at();
    MqttConfig_t cfg = {"broker", "dev", "user", "secret", 8883, 120, true, true};
    assert(cellular_init(&cfg, "/v1/device/other/rx", "/v1/device/dev/tx", record, &fake) ==
           CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_init(&cfg, "/v1/device/dev/rx", "/v1/device/dev/tx", record, &fake) ==
           CELLULAR_OK);
    for (unsigned i = 0; i < 2; ++i)
    {
        assert(cellular_start(1) == CELLULAR_OK);
        cellular_process();
        assert(fake.power && fake.sim);
        assert(fake.length == 3 && !memcmp(fake.tx, "AT\r", 3));
        fake_feed("\r\n+CEREG: 1\r\n+MYSTERY: 0\r\n");
        cellular_process();
        CellularStatus_t before;
        CellularStatistics_t counters;
        assert(cellular_get_status(&before) == CELLULAR_OK && before.state == CELL_BOOT);
        assert(before.network_status == CELL_NETWORK_REGISTERED);
        assert(cellular_get_statistics(&counters) == CELLULAR_OK);
        assert(counters.unknown_urc_count == i + 1);
        fake_feed("\r\nOK\r\n+CEREG: 0\r\n");
        fake.now += 32;
        cellular_process();
        CellularStatus_t status;
        assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_BOOT);
        assert(status.network_status == CELL_NETWORK_UNKNOWN);
        assert(cellular_stop(2) == CELLULAR_OK);
        assert(cellular_stop(3) == CELLULAR_ERR_BUSY);
        cellular_process();
        cellular_process();
        assert(!fake.power && !fake.sim);
        assert(fake.count == 2 && fake.events[0].result == CELLULAR_ERR_CANCELLED);
        assert(fake.events[1].type == CELLULAR_EVT_STOPPED && fake.events[1].request_id == 2);
        fake.count = fake.length = 0;
    }
    test_network();
    test_access_faults();
    test_rx();
    test_session();
    test_lifecycle();
    fake.now = 0xfffffff0U;
    assert(cellular_start(4) == CELLULAR_OK);
    cellular_process();
    fake.now = 0x0f;
    cellular_process();
    assert(fake.count == 0);
    fake.now = 0x10;
    cellular_process();
    cellular_process();
    assert(fake.count == 1 && fake.events[0].type == CELLULAR_EVT_ERROR);
    assert(fake.events[0].result == CELLULAR_ERR_AT_TIMEOUT);
    CellularStatistics_t stats;
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.at_timeout_count == 1);
    assert(cellular_stop(5) == CELLULAR_OK);
    cellular_process();
    fake = (Fake_t){0};
    test_recovery();
    fake = (Fake_t){0};
    test_publish();
    test_queue();
    test_stop();
    test_forced_stop();
    test_health();
    test_stop_ack();
    return 0;
}
