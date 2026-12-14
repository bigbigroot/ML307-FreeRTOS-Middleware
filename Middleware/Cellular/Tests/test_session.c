/** @file MQTT session transcripts at the public service boundary. */
#include "fake.h"
#include <assert.h>
#include <string.h>

/** Stop a test session and reset the host fixture. */
static void stop(void)
{
    assert(cellular_stop(90) == CELLULAR_OK);
    fake_finish_stop();
    fake = (Fake_t){0};
}

/** Replace connection placeholders in a bounded host transcript. */
static void with_index(char *dst, size_t capacity, const char *src, char index)
{
    size_t length = strlen(src);
    assert(length < capacity);
    for (size_t i = 0; i <= length; ++i)
    {
        dst[i] = src[i] == '!' ? index : src[i];
    }
}

/** Exchange indexed command and response transcripts. */
static void exchange_index(char index, const char *command, const char *response)
{
    char tx[160], rx[160];
    with_index(tx, sizeof tx, command, index);
    with_index(rx, sizeof rx, response, index);
    fake_exchange(tx, rx);
}

/** Feed an indexed notification. */
static void feed_index(char index, const char *response)
{
    char rx[160];
    with_index(rx, sizeof rx, response, index);
    fake_feed(rx);
}

/** Start id and drive all required ML307 configuration commands. */
static void configure(uint32_t id, char index)
{
    unsigned before = fake.count;
    if (id)
    {
        fake_data_ready(id);
    }
    else
    {
        fake_resume_data();
    }
    exchange_index(index, "AT+MQTTCFG=\"version\",!,4\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"cid\",!,1\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"ssl\",!,1,0\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"keepalive\",!,120\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"clean\",!,1\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"retrans\",!,20,0\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"reconn\",!,0,20,0\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"encoding\",!,1,1\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCFG=\"cached\",!,0\r", "OK\r\n");
    exchange_index(index, "AT+MQTTCONN=!,\"broker\",8883,\"dev\",\"user\",\"secret\"\r",
                  "OK\r\n+MQTTURC: \"conn\",9,0\r\n");
    cellular_process();
    assert(!fake.length && fake.count == before);
}

/** Drive id to the subscription grant stage. */
static void subscribe(uint32_t id, char index)
{
    unsigned before = fake.count;
    configure(id, index);
    feed_index(index, "+MQTTURC: \"conn\",!,0\r\n");
    cellular_process();
    exchange_index(index, "AT+MQTTSUB=!,\"/v1/device/dev/rx\",1\r",
                  "+MQTTSUB: !,35270\r\nOK\r\n+MQTTURC: \"suback\",!,1,1\r\n"
                  "+MQTTURC: \"suback\",9,35270,1\r\n+MQTTURC: \"suback\",!,35270,1,128\r\n");
    assert(fake.count == before);
}

/** Run a fresh start id through the required subscription. */
void fake_online(uint32_t id)
{
    subscribe(id, '0');
    feed_index('0', "+MQTTURC: \"suback\",!,35270,1\r\n");
    cellular_process();
    assert(fake.count == 2 && fake.events[0].type == CELLULAR_EVT_INIT_DONE);
    assert(fake.events[0].request_id == id && fake.events[0].result == CELLULAR_OK);
    assert(fake.events[1].type == CELLULAR_EVT_ONLINE);
}
void fake_resume_online(char index)
{
    unsigned before = fake.count;
    subscribe(0, index);
    feed_index(index, "+MQTTURC: \"suback\",!,35270,1\r\n");
    cellular_process();
    assert(fake.count > before && fake.count <= before + 2);
    if (fake.count == before + 2)
    {
        assert(fake.events[before].type == CELLULAR_EVT_INIT_DONE);
    }
    assert(fake.events[fake.count - 1].type == CELLULAR_EVT_ONLINE);
}

/** V14 require a verified TLS profile before issuing credentials. */
void test_session(void)
{
    fake_data_ready(20);
    fake.tls_error = -37;
    cellular_process();
    assert(!fake.length && fake.count == 1);
    assert(fake.events[0].result == CELLULAR_ERR_TLS && fake.events[0].raw_error == -37);
    stop();
    configure(22, '0');
    fake_feed("+MQTTURC: \"conn\",0,3\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_AUTH);
    assert(fake.events[0].raw_error == 3);
    stop();
    subscribe(23, '0');
    fake_feed("+MQTTURC: \"suback\",0,35270,128\r\n+MQTTURC: \"suback\",0,35270,1\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_SUBSCRIBE);
    assert(fake.events[0].raw_error == 128);
    stop();
    subscribe(24, '0');
    fake_feed("+MQTTURC: \"suback\",0,35270,0\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_SUBSCRIBE);
    stop();
    subscribe(25, '0');
    fake_feed("+MQTTURC: \"suback\",0,35270,1\r\n"
              "+MQTTURC: \"publish\",0,2,\"/v1/device/dev/rx\",3,3,000D0A\r\n");
    cellular_process();
    assert(fake.count == 3 && fake.events[0].type == CELLULAR_EVT_INIT_DONE);
    assert(fake.events[1].type == CELLULAR_EVT_ONLINE);
    assert(fake.events[2].type == CELLULAR_EVT_MESSAGE && fake.events[2].length == 3);
    assert(!memcmp(fake.events[2].payload, "\0\r\n", 3));
    stop();
    fake_online(21);
    stop();
}

/** Continue configuration on index after the version command, returning grant code. */
static void retry(char index, const char *grant)
{
    char settings[][64] =
    {
        "AT+MQTTCFG=\"cid\",0,1\r", "AT+MQTTCFG=\"ssl\",0,1,0\r",
        "AT+MQTTCFG=\"keepalive\",0,120\r", "AT+MQTTCFG=\"clean\",0,1\r",
        "AT+MQTTCFG=\"retrans\",0,20,0\r", "AT+MQTTCFG=\"reconn\",0,0,20,0\r",
        "AT+MQTTCFG=\"encoding\",0,1,1\r", "AT+MQTTCFG=\"cached\",0,0\r"
    };
    for (unsigned i = 0; i < sizeof settings / sizeof settings[0]; ++i)
    {
        strchr(settings[i], ',')[1] = index;
        fake_exchange(settings[i], "OK\r\n");
    }
    char connect[] = "AT+MQTTCONN=0,\"broker\",8883,\"dev\",\"user\",\"secret\"\r";
    char connected[] = "OK\r\n+MQTTURC: \"conn\",0,0\r\n";
    char sub[] = "AT+MQTTSUB=0,\"/v1/device/dev/rx\",1\r";
    char subscribed[] = "+MQTTSUB: 0,42\r\nOK\r\n+MQTTURC: \"suback\",5,42,1\r\n";
    strchr(strchr(subscribed, '\n'), ',')[1] = index == '0' ? '5' : index - 1;
    strchr(connect, '=')[1] = strchr(connected, ',')[1] = index;
    strchr(sub, '=')[1] = strchr(subscribed, ' ')[1] = index;
    fake_exchange(connect, connected);
    fake_exchange(sub, subscribed);
    assert(fake.events[fake.count - 1].type != CELLULAR_EVT_ONLINE);
    fake_feed(grant);
    cellular_process();
}

/** Simulate a retry at the jitter bounds for the given base in ms and connection index. */
static void expect_retry(uint32_t base, char index)
{
    fake.now += base;
    cellular_process();
    assert(!fake.length);
    fake.now += 250;
    char command[] = "AT+MQTTCFG=\"version\",0,4\r";
    strchr(command, ',')[1] = index;
    fake_exchange(command, "OK\r\n");
}

/** Check edge notifications, delayed initialization and repeated subscription. */
void test_lifecycle(void)
{
    fake.now = 0xfffffff0U;
    fake.device_locked = true;
    fake.disabled_ports = 0x82;
    fake_data_ready(51);
    fake.tls_error = -2;
    cellular_process();
    fake.now += 30000;
    cellular_process();
    assert(fake.count == 2 && fake.events[1].result == CELLULAR_ERR_OFFLINE);
    fake.tls_error = 0;
    fake.now += 29999;
    cellular_process();
    assert(!fake.length && fake.count == 2);
    ++fake.now;
    fake_exchange("AT+MQTTCFG=\"version\",0,4\r", "OK\r\n");
    retry('0', "+MQTTURC: \"suback\",0,42,128\r\n");
    assert(fake.events[2].result == CELLULAR_ERR_MQTT_SUBSCRIBE);
    expect_retry(2000, '1');
    retry('1', "+MQTTURC: \"suback\",1,42,1\r\n");
    assert(fake.count == 4 && fake.events[3].type == CELLULAR_EVT_ONLINE);
    fake_feed("+MQTTURC: \"conn\",1,4\r\n+MQTTURC: \"conn\",1,4\r\n");
    cellular_process();
    assert(fake.count == 5 && fake.events[4].type == CELLULAR_EVT_OFFLINE);
    expect_retry(4000, '2');
    retry('2', "+MQTTURC: \"suback\",2,42,1\r\n");
    assert(fake.count == 6 && fake.events[5].type == CELLULAR_EVT_ONLINE);
    fake.now += 30000;
    fake_exchange("AT+CSQ\r", "+CSQ: 28,0\r\nOK\r\n");
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK && status.signal_quality == 28);
    fake.now += 30000;
    fake_exchange("AT+MQTTSTATE=2\r", "+MQTTSTATE: 3\r\nOK\r\n");
    assert(fake.count == 7 && fake.events[6].type == CELLULAR_EVT_OFFLINE);
    expect_retry(2000, '3');
    retry('3', "+MQTTURC: \"suback\",3,42,1\r\n");
    assert(fake.count == 8 && fake.events[7].type == CELLULAR_EVT_ONLINE);
    fake_feed("+CEREG: 0\r\n+MQTTURC: \"conn\",3,4\r\n");
    cellular_process();
    assert(fake.count == 9 && fake.events[8].type == CELLULAR_EVT_OFFLINE);
    fake_exchange("AT+CEREG?\r", "+CEREG: 1,1\r\nOK\r\n");
    assert(fake.device_locked && fake.disabled_ports == 0x82 && !fake.allowed_ports && fake.restores == 1);
    stop();

    fake_online(52);
    fake.now += 60000;
    fake_exchange("AT+MQTTSTATE=0\r", "+MQTTSTATE: 2\r\nOK\r\n");
    fake_exchange("AT+CEREG?\r", "+CEREG: 1,0\r\nOK\r\n");
    assert(fake.count == 3 && fake.events[2].type == CELLULAR_EVT_OFFLINE);
    fake_exchange("AT+CEREG?\r", "+CEREG: 1,5\r\nOK\r\n");
    stop();

    fake_online(53);
    const uint32_t delays[] = {2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (unsigned i = 0; i < sizeof delays / sizeof delays[0]; ++i)
    {
        char disconnect[] = "+MQTTURC: \"conn\",0,6\r\n";
        strchr(disconnect, ',')[1] = (char)('0' + i % 6);
        fake_feed(disconnect);
        cellular_process();
        char index = (char)('0' + (i + 1) % 6);
        expect_retry(delays[i], index);
        char grant[] = "+MQTTURC: \"suback\",0,42,1\r\n";
        strchr(grant, ',')[1] = index;
        retry(index, grant);
        assert(fake.events[fake.count - 1].type == CELLULAR_EVT_ONLINE);
    }
    stop();
}
