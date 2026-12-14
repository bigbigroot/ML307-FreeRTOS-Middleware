/**
 * @file test_at.c
 * @brief Direct parser scenarios unreachable through the public service.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include <assert.h>
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Count one dispatch of length borrowed data bytes in context. */
static void count(const uint8_t *data, uint16_t length, void *context)
{
    assert(data && length);
    ++*(unsigned *)context;
}

/** Match the borrowed CSQ line and record its RSSI in context. @return True on match. */
static bool signal_info(const char *line, void *context)
{
    if (strcmp(line, "+CSQ: 24,99"))
    {
        return false;
    }
    *(unsigned *)context = 24;
    return true;
}

/** Match a borrowed connection line. @return True only for connection zero. */
static bool connected(const char *line, void *context)
{
    (void)context;
    return !strcmp(line, "+MQTTURC: \"conn\",0,0");
}

/** Feed a complete borrowed transcript s to at. */
static void feed(AtEngine_t *at, const char *s)
{
    at_feed(at, (const uint8_t *)s, (uint16_t)strlen(s));
}

/** Ensure a callback receiving length borrowed data bytes cannot reenter context. */
static void reenter(const uint8_t *data, uint16_t length, void *context)
{
    /** Probe command rejected during dispatch even when the engine is idle. */
    static const AtDescriptor_t probe = {"AT", 1, 0, NULL, NULL};
    assert(data && length);
    assert(!at_begin(context, &probe, NULL, 0, NULL, 0));
}

/** Test registry lifetime, dispatch order and byte splits. */
void test_at(void)
{
    AtEngine_t at = {0};
    unsigned short_hits = 0, long_hits = 0;
    AtUrcNode_t general = {"+MQTTURC:", count, &short_hits, NULL};
    AtUrcNode_t publish = {"+MQTTURC: \"publish\"", count, &long_hits, NULL};
    AtUrcNode_t duplicate = general;
    AtUrcNode_t late = {"+CEREG:", count, &short_hits, NULL};
    assert(at_register(&at, &general));
    assert(!at_register(&at, &general));
    assert(!at_register(&at, &duplicate));
    assert(at_register(&at, &publish));
    AtUrcNode_t unsolicited = {"+CMTI:", reenter, &at, NULL};
    assert(at_register(&at, &unsolicited));
    at_freeze(&at);
    feed(&at, "+CMTI: 1\r\n");
    assert(!at_register(&at, &late));
    const char *s = "+MQTTURC: \"publish\",0,2,\"dev\",1,1,FF\r\n";
    for (; *s; ++s)
    {
        at_feed(&at, (const uint8_t *)s, 1);
    }
    assert(long_hits == 1 && short_hits == 0);

    /* CSQ query and connection fixtures, no public arbitrary-command entry point. */
    /** Query requires an information line before OK. */
    static const AtDescriptor_t csq = {"AT+CSQ", 25, 0, signal_info, NULL};
    /** Connection also requires a matching asynchronous result. */
    static const AtDescriptor_t conn = {"AT+MQTTCONN=0,\"%s\",8883,\"dev\"", 20, 50, NULL,
                                        connected};
    unsigned rssi = 0;
    assert(at_begin(&at, &csq, &rssi, 0, NULL, 0));
    assert(!at_begin(&at, &csq, &rssi, 0, NULL, 0));
    at_sent(&at);
    feed(&at, "OK\r\n+MQTTURC: \"publish\",0,2,\"dev\",1,1,AF\r\n+BAD: 1\r\n+CSQ: 24,99\r");
    assert(long_hits == 2 && at.unknown == 1 && at_poll(&at, 24) == AT_WAITING);
    feed(&at, "\nOK\r\n");
    assert(at_poll(&at, 25) == AT_SUCCESS && rssi == 24);
    char huge[300];
    memset(huge, 'x', sizeof huge - 1);
    huge[sizeof huge - 1] = 0;
    const char *hosts[] = {"bad\n", "bad\"", huge, "broker"};
    for (unsigned i = 0; i < 3; ++i)
    {
        assert(!at_begin(&at, &conn, NULL, 30, &hosts[i], 1));
    }
    assert(at_begin(&at, &conn, NULL, 30, &hosts[3], 1));
    assert(!strcmp(at.command, "AT+MQTTCONN=0,\"broker\",8883,\"dev\"\r"));
    at_sent(&at);
    feed(&at, "OK\r\n+MQTTURC: \"conn\",1,0\r\n");
    assert(at_poll(&at, 50) == AT_WAITING);
    feed(&at, "+MQTTURC: \"conn\",0,0\r\n");
    assert(at_poll(&at, 100) == AT_SUCCESS && short_hits == 2);
    assert(at_begin(&at, &conn, NULL, 120, &hosts[3], 1));
    at_sent(&at);
    feed(&at, "OK\r\n");
    assert(at_poll(&at, 122) == AT_WAITING);
    assert(at_poll(&at, 172) == AT_TIMEOUT);
    assert(at_poll(&at, 173) == AT_IDLE);
}
