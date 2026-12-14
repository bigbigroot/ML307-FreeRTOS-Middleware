/**
 * @file test_publish.c
 * @brief Publish tests at the public API and UART boundary.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "fake.h"
#include <assert.h>
#include <string.h>

#define TOPIC "/v1/device/dev/tx"

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Verify a held UART segment against expected bytes at offset through length. */
static void segment(const char *expected, unsigned offset, unsigned length)
{
    assert(fake.length == length && !memcmp(fake.tx, expected + offset, length));
    fake.length = 0;
    cellular_process();
    assert(!fake.length && !memcmp(fake.source, expected + offset, length));
    fake.done = fake.batch;
    cellular_process();
}

/** Submit size bytes with qos and id, then overwrite caller memory and verify each batch. */
static void vector(unsigned size, uint8_t qos, uint32_t id)
{
    uint8_t source[257];
    char expected[514];
    for (unsigned i = 0; i < size; ++i)
    {
        source[i] = (uint8_t[]){0, 13, 10, 255}[i % 4];
        memcpy(expected + 2 * i, &"000D0AFF"[2 * (i % 4)], 2);
    }
    assert(cellular_publish(TOPIC, source, size, qos, CELL_NORMAL, id) == CELLULAR_OK);
    memset(source, 0x55, size);
    fake.hold = true;
    fake_exchange(size == 86 ? "AT+MQTTPUB=0,\"" TOPIC "\",0,0,0,172\r"
                             : "AT+MQTTPUB=0,\"" TOPIC "\",1,0,0,514\r",
                  "\r\n> ");
    assert(!fake.length);
    fake.done = fake.batch;
    cellular_process();
    for (unsigned i = 0; i < size * 2; i += 128)
    {
        unsigned remaining = size * 2 - i;
        segment(expected, i, remaining < 128 ? remaining : 128);
    }
    fake.hold = false;
    assert(!fake.count && !fake.length);
}

/** V13 check the single completion for id, its result, stage and root cause. */
static void failure(uint32_t id, CellularError_t result, CellularDelivery_t stage, int32_t raw)
{
    unsigned done = 0;
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n");
    cellular_process();
    for (unsigned i = 0; i < fake.count; ++i)
    {
        CellularEvent_t *e = &fake.events[i];
        if (e->type == CELLULAR_EVT_PUBLISH_DONE)
        {
            assert(e->request_id == id && e->result == result);
            assert(e->stage == stage && e->raw_error == raw);
            ++done;
        }
    }
    assert(done == 1);
    assert(cellular_stop(99) == CELLULAR_OK);
    cellular_process();
    fake = (Fake_t){0};
}

/** V10 validate admission before any transmission. */
void test_publish(void)
{
    uint8_t bytes[258] = {0};
    assert(cellular_publish(TOPIC, bytes, 1, 0, CELL_LOW, 42) == CELLULAR_ERR_OFFLINE);
    fake_online(40);
    fake.count = 0;
    assert(cellular_publish("other", bytes, 1, 0, CELL_LOW, 42) == CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_publish(TOPIC, bytes, 0, 0, CELL_LOW, 42) == CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_publish(TOPIC, bytes, 258, 0, CELL_LOW, 42) == CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_publish(TOPIC, bytes, 1, 2, CELL_LOW, 42) == CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_publish(TOPIC, bytes, 1, 0, -1, 42) == CELLULAR_ERR_INVALID_PARAM);
    assert(cellular_publish(TOPIC, NULL, 1, 0, CELL_HIGH, 42) == CELLULAR_ERR_INVALID_PARAM);
    cellular_process();
    assert(!fake.count && !fake.length);
    vector(86, 0, 42);
    fake_feed("\r\n+MQTTPUB: 0,0,107\r\nOK\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].type == CELLULAR_EVT_PUBLISH_DONE);
    assert(fake.events[0].request_id == 42 && fake.events[0].result == CELLULAR_OK);
    assert(fake.events[0].stage == CELL_MODEM_ACCEPTED);
    fake.count = 0;
    vector(257, 1, 43);
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\nOK\r\n");
    cellular_process();
    fake_modem_accept();
    fake_feed("+MQTTURC: \"publish\",0,2,\"/v1/device/dev/rx\",3,3,000D0A\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].type == CELLULAR_EVT_MESSAGE);
    assert(fake.events[0].length == 3 && !memcmp(fake.events[0].payload, "\0\r\n", 3));
    fake.count = 0;
    fake_feed("+MQTTURC: \"puback\",0,35270,0\r\n+MQTTURC: \"puback\",1,18798,0\r\n");
    cellular_process();
    assert(!fake.count);
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n+MQTTURC: \"puback\",0,18798,0\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].request_id == 43);
    assert(fake.events[0].stage == CELL_BROKER_ACKED && fake.events[0].result == CELLULAR_OK);
    fake.count = 0;
    assert(cellular_publish(TOPIC, bytes, 1, 1, CELL_HIGH, 52) == CELLULAR_OK);
    fake_exchange("AT+MQTTPUB=0,\"" TOPIC "\",1,0,0,2\r", "+CME ERROR: 515\r\n");
    assert(fake.count == 1 && fake.events[0].request_id == 52);
    assert(fake.events[0].result == CELLULAR_ERR_MQTT_PUBLISH && fake.events[0].raw_error == 515);
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK && status.raw_error == 515);
    fake.count = 0;
    vector(257, 1, 51);
    fake_modem_accept();
    fake.now += 20000;
    for (unsigned i = 0; i < 64; ++i)
    {
        fake_feed("+X\r\n");
    }
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n");
    assert(cellular_process() == 0 && !fake.count);
    cellular_process();
    assert(fake.count == 1 && fake.events[0].request_id == 51);
    assert(fake.events[0].stage == CELL_BROKER_ACKED && fake.events[0].result == CELLULAR_OK);
    fake.count = 0;
    vector(257, 1, 49);
    fake_modem_accept();
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n+MQTTURC: \"conn\",0,1\r\n");
    cellular_process();
    assert(fake.count == 2 && fake.events[0].type == CELLULAR_EVT_PUBLISH_DONE);
    assert(fake.events[0].stage == CELL_BROKER_ACKED && fake.events[0].result == CELLULAR_OK);
    assert(fake.events[1].type == CELLULAR_EVT_OFFLINE);
    assert(cellular_stop(99) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
    fake_online(50);
    fake.count = 0;
    vector(257, 1, 44);
    fake_modem_accept();
    fake.now += 20000;
    for (unsigned i = 0; i < 65; ++i)
    {
        fake_feed("+X\r\n");
    }
    assert(cellular_process() == 0 && !fake.count);
    /* Acknowledgement arrived after the deadline snapshot. */
    fake_feed("+MQTTURC: \"puback\",0,18798,0\r\n");
    cellular_process();
    failure(44, CELLULAR_ERR_DELIVERY_UNKNOWN, CELL_MODEM_ACCEPTED, 0);

    fake_online(45);
    fake.count = 0;
    vector(257, 1, 46);
    fake.errors = AT_UART_ERROR;
    cellular_process();
    failure(46, CELLULAR_ERR_DELIVERY_UNKNOWN, CELL_ACCEPTED, AT_UART_ERROR);

    fake_online(47);
    fake.count = 0;
    assert(cellular_publish(TOPIC, bytes, 1, 1, CELL_HIGH, 48) == CELLULAR_OK);
    cellular_process();
    fake.errors = AT_UART_ERROR;
    cellular_process();
    failure(48, CELLULAR_ERR_UART, CELL_ACCEPTED, AT_UART_ERROR);
}

/** Complete the synchronous portion of a QoS 1 publication. */
void fake_modem_accept(void)
{
    fake_feed("+MQTTPUB: 0,18798,278\r\nOK\r\n");
    cellular_process();
}
