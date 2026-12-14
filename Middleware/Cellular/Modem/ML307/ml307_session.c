/**
 * @file ml307_session.c
 * @brief ML307 MQTT configuration, connection and grant matching.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_session.h"
#include "ml307_network.h"
#include "ml307_rx.h"
#include <stdio.h>
#include <string.h>

/** Command indices for one clean session. */
enum
{
    VERSION,
    CID,
    SSL,
    KEEPALIVE,
    CLEAN,
    RETRANS,
    RECONN,
    ENCODING,
    CACHED,
    CONNECT,
    SUBSCRIBE
};

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Parse a decimal field from line, consuming delimiter. @return Value or -1. */
int ml307_field(const char **line, char delimiter)
{
    const char *p = *line;
    unsigned value = 0;
    while (*p >= '0' && *p <= '9')
    {
        value = value * 10U + (unsigned)(*p++ - '0');
        if (value > UINT16_MAX)
        {
            return -1;
        }
    }
    if (p == *line || *p != delimiter)
    {
        return -1;
    }
    *line = p + (delimiter != 0);
    return (int)value;
}

/** Verify ML307 field and worst-case connection command limits for cfg. @return Fits. */
bool ml307_config_fits(const MqttConfig_t *cfg)
{
    size_t host = strlen(cfg->host), user = strlen(cfg->username);
    size_t client = strlen(cfg->client_id), password = strlen(cfg->password);
    return host <= 128 && user <= 128 && client <= 128 && password <= 256 &&
           host + user + client + password + sizeof "AT+MQTTCONN=0,\"\",65535,\"\",\"\",\"\"\r" <=
               CFG_CELLULAR_AT_CMD_BYTES;
}

/** Decode line for session or early_grant. @return Independent notice or handled response. */
Ml307Notice_t ml307_notice(Ml307Session_t *session, const char *line, bool early_grant)
{
    const char drop[] = "+MQTTURC: \"drop\",";
    const char conn[] = "+MQTTURC: \"conn\",";
    const char pub[] = "+MQTTURC: \"puback\",";
    const char sub[] = "+MQTTURC: \"suback\",";
    if (!strncmp(line, ML307_PUBLISH, sizeof ML307_PUBLISH - 1))
    {
        return ML307_NOTICE_MESSAGE;
    }
    if (!strncmp(line, drop, sizeof drop - 1))
    {
        return ML307_NOTICE_DROP;
    }
    if (!strncmp(line, conn, sizeof conn - 1))
    {
        line += sizeof conn - 1;
        if (ml307_field(&line, ',') == session->connection &&
            (session->connected || (early_grant && !session->reason)))
        {
            int code = ml307_field(&line, 0);
            if (code > 0 && code <= 255)
            {
                session->connected = session->subscribed = false;
                session->reason = code;
                return ML307_NOTICE_DISCONNECT;
            }
        }
        return ML307_NOTICE_HANDLED;
    }
    return !strncmp(line, pub, sizeof pub - 1) || !strncmp(line, sub, sizeof sub - 1)
               ? ML307_NOTICE_HANDLED
               : ML307_NOTICE_UNKNOWN;
}

/** Accept one modem-assigned mid from line for session context. @return Match. */
static bool subscription_id(const char *line, void *context)
{
    Ml307Session_t *s = context;
    if (s->have_mid || strncmp(line, "+MQTTSUB: ", 10))
    {
        return false;
    }
    line += 10;
    if (ml307_field(&line, ',') != s->connection)
    {
        return false;
    }
    int mid = ml307_field(&line, 0);
    if (mid < 0)
    {
        return false;
    }
    s->mid = (uint16_t)mid;
    s->have_mid = true;
    return true;
}

/** Match a complete conn or suback line for active session context. @return Match. */
static bool acknowledgement(const char *line, void *context)
{
    Ml307Session_t *s = context;
    const char *prefix = s->step == CONNECT ? "+MQTTURC: \"conn\"," : "+MQTTURC: \"suback\",";
    size_t n = strlen(prefix);
    if (strncmp(line, prefix, n))
    {
        return false;
    }
    line += n;
    if (ml307_field(&line, ',') != s->connection ||
        (s->step == SUBSCRIBE && (!s->have_mid || ml307_field(&line, ',') != s->mid)))
    {
        return false;
    }
    int code = ml307_field(&line, 0);
    if (code < 0 || code > 255)
    {
        return false;
    }
    s->reason = code;
    return true;
}

/** R4 §3 configuration. Every setting must succeed before the authenticated command. */
static const AtDescriptor_t commands[] = {
    [VERSION] = {"AT+MQTTCFG=\"version\",%s,4", 2000, 0, NULL, NULL},
    [CID] = {"AT+MQTTCFG=\"cid\",%s," CFG_CELLULAR_CID, 2000, 0, NULL, NULL},
    [SSL] = {"AT+MQTTCFG=\"ssl\",%s,1,0", 2000, 0, NULL, NULL},
    [KEEPALIVE] = {"AT+MQTTCFG=\"keepalive\",%s,%s", 2000, 0, NULL, NULL},
    [CLEAN] = {"AT+MQTTCFG=\"clean\",%s,1", 2000, 0, NULL, NULL},
    [RETRANS] = {"AT+MQTTCFG=\"retrans\",%s,20,0", 2000, 0, NULL, NULL},
    [RECONN] = {"AT+MQTTCFG=\"reconn\",%s,0,20,0", 2000, 0, NULL, NULL},
    [ENCODING] = {"AT+MQTTCFG=\"encoding\",%s,1,1", 2000, 0, NULL, NULL},
    [CACHED] = {"AT+MQTTCFG=\"cached\",%s,0", 2000, 0, NULL, NULL},
    [CONNECT] = {"AT+MQTTCONN=%s,\"%s\",%s,\"%s\",\"%s\",\"%s\"", 5000, 30000, NULL,
                 acknowledgement},
    [SUBSCRIBE] = {"AT+MQTTSUB=%s,\"%s\",1", 5000, 10000, subscription_id, acknowledgement}};

/** Build s's next command on at using cfg, topic and now. @return True on admission. */
bool ml307_session_schedule(Ml307Session_t *s, AtEngine_t *at, const MqttConfig_t *cfg,
                            const char *topic, uint32_t now)
{
    char index[] = {(char)('0' + s->connection), 0};
    char value[6];
    const char *args[] = {index, cfg->host, value, cfg->client_id, cfg->username, cfg->password};
    unsigned count = 1;
    s->reason = 0;
    if (s->step == CONNECT)
    {
        snprintf(value, sizeof value, "%u", (unsigned)cfg->port);
        count = 6;
    }
    else if (s->step == KEEPALIVE)
    {
        snprintf(value, sizeof value, "%u", (unsigned)cfg->keep_alive_s);
        args[1] = value;
        count = 2;
    }
    else if (s->step == SUBSCRIBE)
    {
        args[1] = topic;
        count = 2;
    }
    return at_begin(at, &commands[s->step], s, now, args, count);
}

/** Apply result to s and status at now. @return Diagnostic or OK. */
CellularError_t ml307_session_result(Ml307Session_t *s, AtResult_t result, CellularStatus_t *status,
                                     uint32_t now)
{
    if (result != AT_SUCCESS || (s->step == CONNECT && s->reason != 0) ||
        (s->step == SUBSCRIBE && s->reason != 1))
    {
        status->error_state = status->state;
        status->state = CELL_BACKOFF;
        status->raw_error = s->reason;
        status->last_error = s->step == SSL                         ? CELLULAR_ERR_TLS
                             : s->step == SUBSCRIBE                 ? CELLULAR_ERR_MQTT_SUBSCRIBE
                             : s->step == CONNECT && s->reason == 3 ? CELLULAR_ERR_MQTT_AUTH
                                                                    : CELLULAR_ERR_MQTT_CONNECT;
        return status->last_error;
    }
    if (s->step == SUBSCRIBE)
    {
        s->subscribed = true;
        status->state = CELL_ONLINE;
        status->last_online_tick = now;
    }
    else if (++s->step == SUBSCRIBE)
    {
        s->connected = true;
        status->state = CELL_SUBSCRIBE;
    }
    return CELLULAR_OK;
}

/** Match the local disconnect notification in line with session context. @return Match. */
static bool disconnected(const char *line, void *context)
{
    const Ml307Session_t *session = context;
    const char prefix[] = "+MQTTURC: \"conn\",";
    if (strncmp(line, prefix, sizeof prefix - 1))
    {
        return false;
    }
    line += sizeof prefix - 1;
    return ml307_field(&line, ',') == session->connection && ml307_field(&line, 0) == 2;
}

/** Begin disconnect for s on idle at at now. @return Command admitted. */
bool ml307_disconnect(Ml307Session_t *s, AtEngine_t *at, uint32_t now)
{
    /** Bound both response and notification waits within the worker shutdown budget. */
    static const AtDescriptor_t command = {"AT+MQTTDISC=%s", CFG_CELLULAR_STOP_MS,
                                           CFG_CELLULAR_STOP_MS, NULL, disconnected};
    const char index[] = {(char)('0' + s->connection), 0};
    const char *args[] = {index};
    return at_begin(at, &command, s, now, args, 1);
}
