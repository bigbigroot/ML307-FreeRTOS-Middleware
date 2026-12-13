/** @file Single-worker service, with synchronized requests and snapshots. */
#include "cellular_port.h"
#include "at_engine.h"
#include "../Modem/ML307/ml307_network.h"
#include <string.h>

#ifndef CFG_CELLULAR_SYNC_MS
#define CFG_CELLULAR_SYNC_MS 1000U
#endif

/** All mutable state for the platform communication task. */
typedef struct
{
    MqttConfig_t cfg;
    char strings[512];
    const char *rx_topic, *tx_topic;
    CellularEventCallback_t cb;
    void *context;
    uint32_t start_id, stop_id, batch;
    CellularStatus_t status;
    CellularStatistics_t stats;
    AtEngine_t at;
    AtUrcNode_t registration, cme;
    Ml307Network_t net;
} CellularContext_t;

/** One process-wide service initialized before starting tasks. */
static CellularContext_t service;

/** Observe basic ML307 CEREG notification data of length bytes for service context. */
static void registration(const uint8_t *data, uint16_t length, void *context)
{
    CellularContext_t *c = context;
    if (length != 9 || data[7] != ' ' || data[8] < '0' || data[8] > '5')
    {
        return;
    }
    bool registered = data[8] == '1' || data[8] == '5';
    c->net.registered = registered;
    cellular_port.lock();
    if (!registered)
    {
        c->status.network_status = CELL_NETWORK_UNKNOWN;
        c->net.reason = data[8] - '0';
        if (c->net.step == NET_READY)
        {
            c->net.step = NET_REGISTRATION;
            c->status.state = CELL_REGISTER;
        }
    }
    else if (c->status.network_status == CELL_NETWORK_UNKNOWN)
    {
        c->status.network_status = CELL_NETWORK_REGISTERED;
    }
    cellular_port.unlock();
}

/** Copy configuration per cellular.h. @return Synchronous acceptance result. */
CellularError_t cellular_init(const MqttConfig_t *cfg, const char *rx_topic,
                              const char *tx_topic, CellularEventCallback_t cb, void *context)
{
    CellularContext_t *c = &service;
    if (c->cb)
    {
        return CELLULAR_ERR_BUSY;
    }
    if (!cfg || !cfg->port || !cb || !cfg->tls_enabled)
    {
        return CELLULAR_ERR_INVALID_PARAM;
    }
    c->cfg = *cfg;
    c->rx_topic = rx_topic;
    c->tx_topic = tx_topic;
    const char **fields[] = {&c->cfg.host, &c->cfg.client_id, &c->cfg.username,
                             &c->cfg.password, &c->rx_topic, &c->tx_topic};
    size_t used = 0;
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i)
    {
        const char *s = *fields[i];
        if (!s || !*s || strpbrk(s, "\"\r\n") || strlen(s) >= sizeof c->strings - used)
        {
            return CELLULAR_ERR_INVALID_PARAM;
        }
        size_t n = strlen(s) + 1;
        *fields[i] = memcpy(c->strings + used, s, n);
        used += n;
    }
    c->registration = (AtUrcNode_t){"+CEREG:", registration, c, NULL};
    c->cme = (AtUrcNode_t){"+CME ERROR:", ml307_cme, &c->net, NULL};
    if (!at_register(&c->at, &c->registration) || !at_register(&c->at, &c->cme))
    {
        return CELLULAR_ERR_INVALID_PARAM;
    }
    at_freeze(&c->at);
    c->cb = cb;
    c->context = context;
    return CELLULAR_OK;
}

/** Reserve id for start or stop in c. @return Request admission result. */
static CellularError_t request(CellularContext_t *c, uint32_t id, bool stop)
{
    if (!c->cb || !id)
    {
        return c->cb ? CELLULAR_ERR_INVALID_PARAM : CELLULAR_ERR_NOT_INITIALIZED;
    }
    cellular_port.lock();
    if (c->stop_id || stop != (c->start_id != 0) || id == c->start_id)
    {
        cellular_port.unlock();
        return CELLULAR_ERR_BUSY;
    }
    *(stop ? &c->stop_id : &c->start_id) = id;
    cellular_port.unlock();
    cellular_port.wake();
    return CELLULAR_OK;
}

/** Queue startup request_id. @return Admission result. */
CellularError_t cellular_start(uint32_t request_id)
{
    return request(&service, request_id, false);
}

/** Queue shutdown request_id. @return Admission result. */
CellularError_t cellular_stop(uint32_t request_id)
{
    return request(&service, request_id, true);
}

/** Copy status to out. @return Query result. */
CellularError_t cellular_get_status(CellularStatus_t *out)
{
    if (!service.cb || !out)
    {
        return service.cb ? CELLULAR_ERR_INVALID_PARAM : CELLULAR_ERR_NOT_INITIALIZED;
    }
    cellular_port.lock();
    *out = service.status;
    cellular_port.unlock();
    return CELLULAR_OK;
}

/** Copy counters to out. @return Query result. */
CellularError_t cellular_get_statistics(CellularStatistics_t *out)
{
    if (!service.cb || !out)
    {
        return service.cb ? CELLULAR_ERR_INVALID_PARAM : CELLULAR_ERR_NOT_INITIALIZED;
    }
    cellular_port.lock();
    *out = service.stats;
    cellular_port.unlock();
    return CELLULAR_OK;
}

/** Deliver type and result for id through c outside the lock. */
static void emit(CellularContext_t *c, CellularEventType_t type, uint32_t id, CellularError_t result)
{
    CellularEvent_t event = {.type = type, .request_id = id, .result = result};
    if (type == CELLULAR_EVT_ERROR)
    {
        event.raw_error = c->status.raw_error;
    }
    c->cb(&event, c->context);
}

/** Initial echo-independent sync after power-up. */
static const AtDescriptor_t sync_command = {"AT", CFG_CELLULAR_SYNC_MS, 0, NULL, NULL};

/** Write c's pending command, then process a bounded UART batch before checking time.
 * @return The transaction outcome or waiting/idle. */
static AtResult_t pump_at(CellularContext_t *c)
{
    AtEngine_t *at = &c->at;
    if (at->descriptor && !at->sent)
    {
        uint16_t length = (uint16_t)strlen(at->command);
        if (cellular_port.uart->write((const uint8_t *)at->command, length, ++c->batch)
            == AT_TRANSPORT_OK)
        {
            at_sent(at);
            cellular_port.lock();
            c->stats.uart_tx_bytes += length;
            cellular_port.unlock();
        }
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        uint8_t bytes[64];
        uint16_t n = cellular_port.uart->read(bytes, sizeof bytes);
        if (!n)
        {
            break;
        }
        at_feed(at, bytes, n);
        cellular_port.lock();
        c->stats.uart_rx_bytes += n;
        c->stats.unknown_urc_count = at->unknown;
        cellular_port.unlock();
    }
    return at_poll(at, cellular_port.clock->get_time_ms());
}

/** Pump the worker once. Only the worker writes protocol state. */
void cellular_process(void)
{
    CellularContext_t *c = &service;
    cellular_port.lock();
    uint32_t start = c->start_id, stop = c->stop_id;
    cellular_port.unlock();
    if (!start)
    {
        return;
    }
    if (stop)
    {
        cellular_port.modem->set_power(false);
        cellular_port.modem->set_sim_power(false);
        emit(c, CELLULAR_EVT_INIT_DONE, start, CELLULAR_ERR_CANCELLED);
        cellular_port.lock();
        c->start_id = c->stop_id = 0;
        c->status.state = CELL_OFF;
        c->status.network_status = CELL_NETWORK_UNKNOWN;
        at_reset(&c->at);
        cellular_port.unlock();
        emit(c, CELLULAR_EVT_STOPPED, stop, CELLULAR_OK);
        return;
    }
    if (c->status.state == CELL_OFF)
    {
        cellular_port.modem->set_sim_power(true);
        cellular_port.modem->set_power(true);
        c->net = (Ml307Network_t){.signal = 99};

        cellular_port.lock();
        c->status.signal_quality = 99;
        c->status.raw_error = 0;
        c->status.last_error = CELLULAR_OK;
        c->status.state = CELL_BOOT;
        cellular_port.unlock();
    }
    uint32_t now = cellular_port.clock->get_time_ms();
    if (c->net.step == NET_SYNC && !c->at.descriptor)
    {
        if (!cellular_port.modem->power_ready() ||
            (uint32_t)(now - c->net.since) < c->net.delay)
        {
            return;
        }
        at_begin(&c->at, &sync_command, c, now, NULL, 0);
    }
    ml307_schedule(&c->net, &c->at, now);
    AtResult_t result = pump_at(c);
    if (result == AT_SUCCESS || result == AT_FAILURE)
    {
        cellular_port.lock();
        CellularError_t error = ml307_result(&c->net, result, now, &c->status);
        if (result == AT_FAILURE)
        {
            ++c->stats.at_error_count;
        }
        cellular_port.unlock();
        if (error != CELLULAR_OK)
        {
            emit(c, CELLULAR_EVT_ERROR, 0, error);
        }
    }
    else if (result == AT_TIMEOUT)
    {
        cellular_port.lock();
        c->status.state = CELL_BACKOFF;
        c->status.last_error = CELLULAR_ERR_AT_TIMEOUT;
        c->status.raw_error = 0;
        ++c->stats.at_timeout_count;
        cellular_port.unlock();
        emit(c, CELLULAR_EVT_ERROR, 0, CELLULAR_ERR_AT_TIMEOUT);
    }
}
