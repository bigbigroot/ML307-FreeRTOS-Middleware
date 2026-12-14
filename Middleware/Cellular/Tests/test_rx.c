/** @file MQTT direct receive transcripts at the application boundary. */
#include "fake.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define RX "+MQTTURC: \"publish\",0,2,\"/v1/device/dev/rx\","

/** Send n sequential data bytes in one indication. */
static void vector(unsigned n)
{
    unsigned before = fake.count;
    char line[640];
    int k = snprintf(line, sizeof line, RX "%u,%u,", n, n);
    for (unsigned i = 0; i < n; ++i)
    {
        k += snprintf(line + k, sizeof line - k, "%02X", i % 256U);
    }
    strcat(line, "\r\n");
    fake_feed(line);
    while (cellular_process() == 0)
    {
    }
    if (n > 257)
    {
        assert(fake.count == before);
        return;
    }
    assert(fake.count == before + 1 && fake.events[before].length == n);
    for (unsigned i = 0; i < n; ++i)
    {
        assert(fake.events[before].payload[i] == (uint8_t)i);
    }
}

/** Fill the receive ring across its physical end and reuse each source immediately. */
static void test_feed_capacity(void)
{
    fake_online(82);
    static const char line[] = RX "5,5,000D0a222C\r\n";
    uint8_t first[1024 - (sizeof line - 1) + 7];
    uint8_t last[sizeof line - 1 - 7];
    for (size_t i = 0; i < sizeof first - 7; i += 2)
    {
        memcpy(first + i, "\r\n", 2);
    }
    memcpy(first + sizeof first - 7, line, 7);
    memcpy(last, line + 7, sizeof last);

    CellularStatistics_t before, after;
    assert(cellular_get_statistics(&before) == CELLULAR_OK);
    assert(cellular_rx_feed(NULL, 0) == 0);
    assert(cellular_rx_feed(first, sizeof first) == sizeof first);
    memset(first, 0, sizeof first);
    assert(cellular_rx_feed(last, sizeof last) == sizeof last);
    memset(last, 0, sizeof last);

    assert(fake.count == 2);
    for (unsigned i = 0; i < 3; ++i)
    {
        assert(cellular_process() == 0);
        assert(fake.count == 2);
    }
    cellular_process();
    assert(fake.count == 3 && fake.events[2].type == CELLULAR_EVT_MESSAGE);
    assert(fake.events[2].length == 5 && !memcmp(fake.events[2].payload, "\0\r\n\",", 5));
    assert(cellular_get_statistics(&after) == CELLULAR_OK);
    assert(after.uart_rx_bytes == before.uart_rx_bytes + 1024);
    assert(after.rx_peak_usage == 1024 && after.rx_overflow_count == before.rx_overflow_count);

    assert(cellular_stop(83) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
}

/** Check split and coalesced notifications through the fake wrapping UART. */
void test_rx(void)
{
    fake_online(80);
    const char *line = RX "5,5,000D0a222C\r\n";
    for (; *line; ++line)
    {
        fake_feed((char[]){*line, 0});
        cellular_process();
    }
    assert(fake.count == 3 && fake.events[2].type == CELLULAR_EVT_MESSAGE);
    assert(fake.events[2].length == 5 && !memcmp(fake.events[2].payload, "\0\r\n\",", 5));
    vector(86);
    vector(257);
    vector(258);
    fake_feed(RX "3,1,01\r\n" RX "3,2,02fF\r\n" RX "1,1,A0\r\n");
    cellular_process();
    assert(fake.count == 7 && fake.events[5].length == 3);
    assert(!memcmp(fake.events[5].payload, "\x01\x02\xff", 3));
    assert(fake.events[6].length == 1 && fake.events[6].payload[0] == 0xa0);
    CellularStatistics_t before, after;
    assert(cellular_get_statistics(&before) == CELLULAR_OK);
    fake_feed(RX "1,1,FG\r\n" RX "1,1,F\r\n" RX "1,1,0011\r\n"
              "+MQTTURC: \"publish\",0,2,\"/v1/device/dev/tx\",1,1,10\r\n"
              "+MQTTURC: \"publish\",1,2,\"/v1/device/dev/rx\",1,1,20\r\n");
    cellular_process();
    fake_feed(RX "2,1,01\r\n"
              "+MQTTURC: \"publish\",0,3,\"/v1/device/dev/rx\",2,1,02\r\n"
              RX "2,1,03\r\n" RX "2,1,04\r\n");
    cellular_process();
    assert(fake.count == 7);
    fake_feed(RX "1,1,");
    for (unsigned i = 0; i < 600; ++i)
    {
        fake_feed("0");
    }
    fake_feed("\r\n" RX "1,1,88\r\n");
    while (cellular_process() == 0)
    {
    }
    assert(fake.count == 8 && fake.events[7].payload[0] == 0x88);
    assert(cellular_get_statistics(&after) == CELLULAR_OK);
    assert(after.at_error_count >= before.at_error_count + 7);
    fake_feed(RX "2,1,01\r\n+MQTTURC: \"drop\",0,1\r\n" RX "2,1,02\r\n");
    cellular_process();
    assert(fake.count == 8);
    assert(cellular_stop(81) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
    test_feed_capacity();
}
