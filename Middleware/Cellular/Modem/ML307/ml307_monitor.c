/**
 * @file ml307_monitor.c
 * @brief Serialized NET-07 checks for silent loss of connectivity.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_monitor.h"
#include "ml307_session.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Parse a complete MQTT state line for monitor context. @return Valid response. */
static bool mqtt_info(const char *line, void *context)
{
    Ml307Monitor_t *monitor = context;
    if (strncmp(line, "+MQTTSTATE: ", 12))
    {
        return false;
    }
    line += 12;
    int value = ml307_field(&line, 0);
    if (value < 0 || value > 3)
    {
        return false;
    }
    monitor->value = value;
    return true;
}

/** Parse basic CEREG mode 1 line for monitor context. @return Valid response. */
static bool registration_info(const char *line, void *context)
{
    Ml307Monitor_t *monitor = context;
    if (strncmp(line, "+CEREG: 1,", 10))
    {
        return false;
    }
    line += 10;
    int value = ml307_field(&line, 0);
    if (value < 0 || value > 5)
    {
        return false;
    }
    monitor->value = value;
    return true;
}

/** Parse RSSI from line for monitor context. @return Valid CSQ response. */
static bool signal_info(const char *line, void *context)
{
    Ml307Monitor_t *monitor = context;
    uint8_t signal;
    if (!ml307_csq(line, &signal))
    {
        return false;
    }
    monitor->value = signal;
    return true;
}

/** Session state check. */
static const AtDescriptor_t mqtt = {"AT+MQTTSTATE=%s", 2000, 0, mqtt_info, NULL};

/** Registration status check. */
static const AtDescriptor_t registration = {"AT+CEREG?", 2000, 0, registration_info, NULL};

/** Signal check. */
static const AtDescriptor_t signal_quality = {"AT+CSQ", 2000, 0, signal_info, NULL};

/** Check one due timer in monitor for connection on idle at at now. */
void ml307_monitor_schedule(Ml307Monitor_t *monitor, uint8_t connection, AtEngine_t *at,
                            uint32_t now)
{
    if (now - monitor->mqtt >= CFG_CELLULAR_MQTT_CHECK_MS)
    {
        monitor->mqtt = now;
        monitor->query = &mqtt;
    }
    else if (now - monitor->registration >= CFG_CELLULAR_REG_CHECK_MS)
    {
        monitor->registration = now;
        monitor->query = &registration;
    }
    else if (now - monitor->signal >= CFG_CELLULAR_CSQ_MS)
    {
        monitor->signal = now;
        monitor->query = &signal_quality;
    }
    else
    {
        return;
    }
    const char index[] = {(char)('0' + connection), 0};
    const char *args[] = {index};
    at_begin(at, monitor->query, monitor, now, args, monitor->query == &mqtt);
}

/** Apply monitor result to net and locked status, deferring to disconnect notifications. */
void ml307_monitor_result(Ml307Monitor_t *monitor, AtResult_t result, Ml307Network_t *net,
                          CellularStatus_t *status)
{
    if (status->state != CELL_ONLINE)
    {
        return;
    }
    int value = result == AT_SUCCESS ? monitor->value : -1;
    if (monitor->query == &mqtt && value != 2)
    {
        status->error_state = status->state;
        status->state = CELL_BACKOFF;
        status->last_error = CELLULAR_ERR_MQTT_CONNECT;
        status->raw_error = value;
    }
    else if (monitor->query == &registration && value != 1 && value != 5)
    {
        net->registered = false;
        net->step = NET_REGISTRATION;
        status->error_state = status->state;
        status->state = CELL_REGISTER;
        status->network_status = CELL_NETWORK_UNKNOWN;
        status->last_error = CELLULAR_ERR_NETWORK;
        status->raw_error = value;
    }
    else if (monitor->query == &signal_quality)
    {
        net->signal = status->signal_quality = value < 0 ? 99 : (uint8_t)value;
    }
}
