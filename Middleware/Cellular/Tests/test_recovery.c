/** @file Fault injection at the public service and Port boundaries. */
#include "fake.h"
#include <assert.h>
#include <string.h>

/** Inject stale input during probe preparation, before the final RX boundary. */
static void late_reply(void)
{
    fake_feed("+CSQ: 1,99\r\nOK\r\n");
}

/** Verify delivery of a new MQTT message after the link has recovered. */
static void valid_payload(char index)
{
    unsigned before = fake.count;
    char line[] = "+MQTTURC: \"publish\",0,2,\"/v1/device/dev/rx\",2,2,00EF\r\n";
    strchr(line, ',')[1] = index;
    fake_feed(line);
    cellular_process();
    assert(fake.count == before + 1 && fake.events[before].type == CELLULAR_EVT_MESSAGE);
    assert(fake.events[before].length == 2 && !memcmp(fake.events[before].payload, "\0\xef", 2));
}

/** Verify that a UART error cannot complete a partial MQTT payload. */
static void test_corrupt_payload(void)
{
    fake = (Fake_t){0};
    fake_online(17);
    fake_feed("+MQTTURC: \"publish\",0,2,\"/v1/device/dev/rx\",2,2,12");
    cellular_process();
    assert(fake.count == 2);

    cellular_rx_error(AT_UART_ERROR);
    fake_feed("34\r\n");
    cellular_process();
    assert(fake.count == 4);
    assert(fake.events[2].type == CELLULAR_EVT_ERROR && fake.events[2].result == CELLULAR_ERR_UART);
    assert(fake.events[3].type == CELLULAR_EVT_OFFLINE);

    fake_exchange("AT+CSQ\r", "+CSQ: 1,99\r\nOK\r\n");
    fake_resume_online('1');
    valid_payload('1');

    assert(cellular_stop(18) == CELLULAR_OK);
    fake_finish_stop();
}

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

    fake = (Fake_t){.hold = true, .abort_result = AT_TRANSPORT_ERROR,
                    .rebuild_result = AT_TRANSPORT_ERROR};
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
    uint8_t backlog[1000] = "EG: 1\r\nOK\r\n+CSQ: 1,99\r\nOK\r\n";
    uint8_t incoming[50] = {0};
    CellularStatistics_t before;
    assert(cellular_get_statistics(&before) == CELLULAR_OK);
    assert(cellular_rx_feed(backlog, sizeof backlog) == 1000);
    assert(cellular_rx_feed(incoming, sizeof incoming) == 24);
    assert(cellular_rx_feed(incoming, 1) == 0);
    cellular_rx_error(0x20000000U);
    cellular_process();
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN);
    assert(status.last_error == CELLULAR_ERR_RX_OVERFLOW && status.raw_error == 0x20000000);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.rx_overflow_count == 1);
    fake.clock_reads = 3; /* Worker timestamp, TX release timestamp, probe timestamp. */
    fake.clock_hook = late_reply;
    fake.busy_writes = 1;
    cellular_process();
    assert(!fake.clock_hook && fake.length == 3);
    late_reply();
    cellular_process();
    assert(fake.length == 10 && !memcmp(fake.tx + 3, "AT+CSQ\r", 7));
    assert(cellular_get_statistics(&stats) == CELLULAR_OK);
    assert(stats.uart_rx_bytes == before.uart_rx_bytes + 1024 + 2 * strlen("+CSQ: 1,99\r\nOK\r\n"));
    assert(stats.rx_peak_usage == 1024);
    fake_feed("OK\r\n+CEREG: 1\r\n+CSQ: 88,0\r\nOK\r\n");
    cellular_process();
    cellular_process();
    assert(fake.length == 10);
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN);
    fake_feed("+CSQ: 1,99\r\n");
    cellular_process();
    assert(fake.length == 10);
    fake_feed("OK\r\n");
    cellular_process();
    cellular_process();
    static const uint8_t damaged[] = "+CEREG: 1\0\r\nOK\r\n";
    uint16_t accepted = cellular_rx_feed(damaged, sizeof damaged - 1);
    assert(accepted == sizeof damaged - 1);
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN && status.last_error == CELLULAR_ERR_AT_RESPONSE);
    cellular_process();
    fake_feed("+CSQ: 1,99\r\nOK\r\n");
    cellular_process();
    cellular_process();
    cellular_rx_error(0);
    cellular_rx_error(1U);
    cellular_rx_error(0x40000000U);
    fake_feed("+CEREG: 1\r\nOK\r\n");
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN && status.last_error == CELLULAR_ERR_UART);
    assert(status.raw_error == 0x40000001);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.at_error_count >= 3);
    assert(stats.rx_overflow_count == before.rx_overflow_count + 1);
    uint32_t resets = stats.modem_reset_count;
    fake.length = 0;
    fake_exchange("AT+CSQ\r", "OK\r\n");
    fake.now += 32;
    cellular_process();
    cellular_process();
    assert(!fake.power && fake.events[fake.count - 1].type == CELLULAR_EVT_MODEM_RESET);
    fake_resume_online('0');
    valid_payload('0');
    assert(fake.power);
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.state == CELL_ONLINE);
    assert(cellular_get_statistics(&stats) == CELLULAR_OK && stats.modem_reset_count == resets + 1);
    assert(cellular_stop(16) == CELLULAR_OK);
    fake_finish_stop();
    test_corrupt_payload();
}
