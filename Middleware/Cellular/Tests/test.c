/** @file Host tests at the service API and injected Port boundary. */
#include "cellular.h"
#include "fake.h"
#include <assert.h>
#include <string.h>

/** Exercise two start/sync/stop cycles. @return Zero when assertions hold. */
int main(void)
{
    MqttConfig_t cfg = {"broker", "dev", "user", "secret", 8883, 120, true, true};
    assert(cellular_init(&cfg, "/v1/device/dev/rx", "/v1/device/dev/tx", record, &fake) == CELLULAR_OK);
    for (unsigned i = 0; i < 2; ++i)
    {
        assert(cellular_start(1) == CELLULAR_OK);
        cellular_process();
        assert(fake.power && fake.sim);
        assert(fake.length == 3 && !memcmp(fake.tx, "AT\r", 3));
        fake_feed("\r\nOK\r\n");
        cellular_process();
        CellularStatus_t status;
        assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_SIM);
        assert(cellular_stop(2) == CELLULAR_OK);
        assert(cellular_stop(3) == CELLULAR_ERR_BUSY);
        cellular_process();
        cellular_process();
        assert(!fake.power && !fake.sim);
        assert(fake.count == 2 && fake.events[0].result == CELLULAR_ERR_CANCELLED);
        assert(fake.events[1].type == CELLULAR_EVT_STOPPED && fake.events[1].request_id == 2);
        fake.count = fake.length = 0;
    }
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
    return 0;
}
