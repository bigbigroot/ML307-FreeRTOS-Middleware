/** @file Single-worker service, with synchronized requests and snapshots. */
#include "cellular_port.h"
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
    uint32_t start_id, stop_id, batch, since;
    CellularStatus_t status;
    CellularStatistics_t stats;
    bool sent;
    unsigned matched;
} CellularContext_t;

/** One process-wide service initialized before starting tasks. */
static CellularContext_t service;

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
    c->cb(&event, c->context);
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
        c->sent = false;
        c->matched = 0;
        cellular_port.unlock();
        emit(c, CELLULAR_EVT_STOPPED, stop, CELLULAR_OK);
        return;
    }
    if (c->status.state == CELL_OFF)
    {
        cellular_port.modem->set_sim_power(true);
        cellular_port.modem->set_power(true);
        cellular_port.lock();
        c->since = cellular_port.clock->get_time_ms();
        c->status.last_error = CELLULAR_OK;
        c->status.state = CELL_BOOT;
        cellular_port.unlock();
    }
    if (c->status.state != CELL_BOOT)
    {
        return;
    }
    if (!c->sent)
    {
        if (cellular_port.uart->write((const uint8_t *)"AT\r", 3, ++c->batch) == AT_TRANSPORT_OK)
        {
            c->sent = true;
            cellular_port.lock();
            c->stats.uart_tx_bytes += 3;
            cellular_port.unlock();
        }
    }
    for (unsigned i = 0; c->sent && i < 4; ++i)
    {
        uint8_t bytes[64];
        uint16_t n = cellular_port.uart->read(bytes, sizeof bytes);
        if (!n)
        {
            break;
        }
        cellular_port.lock();
        c->stats.uart_rx_bytes += n;
        cellular_port.unlock();
        for (unsigned j = 0; j < n; ++j)
        {
            c->matched = bytes[j] == "\r\nOK\r\n"[c->matched] ? c->matched + 1 : bytes[j] == '\r';
            if (c->matched == 6)
            {
                cellular_port.lock();
                c->status.state = CELL_SIM;
                cellular_port.unlock();
                return;
            }
        }
    }
    if ((uint32_t)(cellular_port.clock->get_time_ms() - c->since) >= CFG_CELLULAR_SYNC_MS)
    {
        cellular_port.lock();
        c->status.state = CELL_BACKOFF;
        c->status.last_error = CELLULAR_ERR_AT_TIMEOUT;
        ++c->stats.at_timeout_count;
        cellular_port.unlock();
        emit(c, CELLULAR_EVT_ERROR, 0, CELLULAR_ERR_AT_TIMEOUT);
    }
}
