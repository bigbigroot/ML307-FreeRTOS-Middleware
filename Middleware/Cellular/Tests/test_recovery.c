/**
 * @file test_recovery.c
 * @brief Fault injection at the public service and Port boundaries.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "fake.h"
#include <assert.h>
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Exercise transport faults with an initialized but stopped service. */
void test_recovery(void)
{
    fake.hold = true;
    fake.abort_result = AT_TRANSPORT_BUSY;
    assert(cellular_start(11) == CELLULAR_OK);
    cellular_process();
    uint32_t old = fake.batch;
    const uint8_t *source = fake.source;
    fake.now += 32;
    cellular_process();
    assert(fake.aborts == 1 && !memcmp(source, "AT\r", 3));
    fake.now += 99;
    cellular_process();
    assert(!fake.rebuilds && fake.length == 3 && !memcmp(source, "AT\r", 3));
    ++fake.now;
    cellular_process();
    assert(fake.rebuilds == 1);
    cellular_process();
    assert(fake.length == 10 && !memcmp(fake.tx + 3, "AT+CSQ\r", 7));
    fake.done = old;
    fake_feed("OK\r\n");
    cellular_process();
    cellular_process();
    assert(fake.length == 10);
    fake_feed("+CSQ: 24,99\r\nOK\r\n");
    cellular_process();
    cellular_process();
    assert(fake.length == 10);
    fake.done = fake.batch;
    fake.hold = false;
    cellular_process();
    cellular_process();
    assert(fake.length == 13 && !memcmp(fake.tx + 10, "AT\r", 3));
    assert(cellular_stop(12) == CELLULAR_OK);
    cellular_process();

    fake = (Fake_t){
        .hold = true, .abort_result = AT_TRANSPORT_ERROR, .rebuild_result = AT_TRANSPORT_ERROR};
    assert(cellular_start(13) == CELLULAR_OK);
    cellular_process();
    source = fake.source;
    fake.now += 32;
    for (unsigned i = 0; i < 8; ++i)
    {
        cellular_process();
        fake.now += 200;
    }
    assert(fake.aborts == 1 && fake.rebuilds == 1 && fake.length == 3);
    assert(!memcmp(source, "AT\r", 3) && fake.count == 2);
    assert(fake.events[1].result == CELLULAR_ERR_UART);
    fake.done = fake.batch;
    fake.hold = false;
    cellular_process();
    fake_feed("OK\r\n");
    cellular_process();
    fake.now += 32;
    cellular_process();
    cellular_process();
    CellularStatistics_t stats;
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.modem_reset_count == 1);
    assert(fake.events[fake.count - 1].type == CELLULAR_EVT_MODEM_RESET);
    assert(cellular_stop(14) == CELLULAR_OK);
    cellular_process();

    fake = (Fake_t){0};
    assert(cellular_start(15) == CELLULAR_OK);
    cellular_process();
    fake_feed("+CER");
    cellular_process();
    fake.errors = AT_UART_OVERFLOW;
    fake_feed("EG: 1\r\nOK\r\n+CSQ: 1,99\r\nOK\r\n");
    cellular_process();
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN);
    assert(status.last_error == CELLULAR_ERR_RX_OVERFLOW);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.rx_overflow_count == 1);
    cellular_process();
    cellular_process();
    assert(fake.length == 10);
    fake_feed("+CSQ: 88,0\r\nOK\r\n");
    cellular_process();
    cellular_process();
    assert(fake.length == 10);
    fake_feed("+CSQ: 1,99\r\nOK\r\n");
    cellular_process();
    cellular_process();
    fake_feed("bad\n+CEREG: 1\r\nOK\r\n");
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN &&
           status.last_error == CELLULAR_ERR_AT_RESPONSE);
    cellular_process();
    fake_feed("+CSQ: 1,99\r\nOK\r\n");
    cellular_process();
    cellular_process();
    fake.errors = AT_UART_ERROR;
    fake_feed("+CEREG: 1\r\nOK\r\n");
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN && status.last_error == CELLULAR_ERR_UART);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.at_error_count >= 3);
    assert(cellular_stop(16) == CELLULAR_OK);
    cellular_process();
}
