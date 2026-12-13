/** @file MQTT session transcripts at the public service boundary. */
#include "fake.h"
#include <assert.h>

/** Stop a test session and reset the host fixture. */
static void stop(void)
{
    assert(cellular_stop(90) == CELLULAR_OK);
    cellular_process();
    fake = (Fake_t){0};
}

/** Start id and drive all required ML307 configuration commands. */
static void configure(uint32_t id)
{
    fake_data_ready(id);
    fake_exchange("AT+MQTTCFG=\"version\",0,4\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"cid\",0,1\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"ssl\",0,1,0\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"keepalive\",0,120\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"clean\",0,1\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"retrans\",0,20,0\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"reconn\",0,0,20,0\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"encoding\",0,1,1\r", "OK\r\n");
    fake_exchange("AT+MQTTCFG=\"cached\",0,0\r", "OK\r\n");
    fake_exchange("AT+MQTTCONN=0,\"broker\",8883,\"dev\",\"user\",\"secret\"\r",
                  "OK\r\n+MQTTURC: \"conn\",1,0\r\n");
    cellular_process();
    assert(!fake.length && !fake.count);
}

/** Drive id to the subscription grant stage. */
static void subscribe(uint32_t id)
{
    configure(id);
    fake_feed("+MQTTURC: \"conn\",0,0\r\n");
    cellular_process();
    fake_exchange("AT+MQTTSUB=0,\"/v1/device/dev/rx\",1\r",
                  "+MQTTSUB: 0,35270\r\nOK\r\n+MQTTURC: \"suback\",0,1,1\r\n"
                  "+MQTTURC: \"suback\",1,35270,1\r\n+MQTTURC: \"suback\",0,35270,1,128\r\n");
    assert(!fake.count);
}

/** Run a fresh start id through the required subscription. */
void fake_online(uint32_t id)
{
    subscribe(id);
    fake_feed("+MQTTURC: \"suback\",0,35270,1\r\n");
    cellular_process();
    assert(fake.count == 2 && fake.events[0].type == CELLULAR_EVT_INIT_DONE);
    assert(fake.events[0].request_id == id && fake.events[0].result == CELLULAR_OK);
    assert(fake.events[1].type == CELLULAR_EVT_ONLINE);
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
    configure(22);
    fake_feed("+MQTTURC: \"conn\",0,3\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_AUTH);
    assert(fake.events[0].raw_error == 3);
    stop();
    subscribe(23);
    fake_feed("+MQTTURC: \"suback\",0,35270,128\r\n+MQTTURC: \"suback\",0,35270,1\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_SUBSCRIBE);
    assert(fake.events[0].raw_error == 128);
    stop();
    subscribe(24);
    fake_feed("+MQTTURC: \"suback\",0,35270,0\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_MQTT_SUBSCRIBE);
    stop();
    fake_online(21);
    stop();
}
