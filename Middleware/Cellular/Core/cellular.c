/** @file Single-worker service, with synchronized requests and snapshots. */
#include "cellular_port.h"
#include "at_engine.h"
#include "../Modem/ML307/ml307_network.h"
#include "../Modem/ML307/ml307_session.h"
#include "at_wire.h"
#include "../Modem/ML307/ml307_publish.h"
#include "lifecycle.h"
#include "publish_pool.h"
#include "../Modem/ML307/ml307_monitor.h"
#include "../Modem/ML307/ml307_rx.h"
#include "../../Utility/ring_buffer.h"
#include <string.h>

#ifndef CFG_CELLULAR_SYNC_MS
#define CFG_CELLULAR_SYNC_MS 1000U
#endif

#ifndef CFG_CELLULAR_INIT_TIMEOUT_MS
#define CFG_CELLULAR_INIT_TIMEOUT_MS 30000U
#endif

/** All mutable state for the platform communication task. */
typedef struct
{
    MqttConfig_t cfg;
    char strings[512];
    const char *rx_topic, *tx_topic;
    CellularEventCallback_t cb;
    void *context;
    uint32_t start_id, stop_id;
    AtWire_t wire;
    CellularStatus_t status;
    CellularStatistics_t stats;
    AtEngine_t at;
    AtUrcNode_t registration;
    Ml307Network_t net;
    Ml307Session_t session;
    Ml307Rx_t rx;
    AtUrcNode_t mqtt;
    PublishPool_t pool;
    Ml307Publish_t tx;
    uint8_t batches_left;
    bool init_done, started, online_notified;
    uint32_t started_at, stopping_at;
    Retry_t retry;
    Ml307Monitor_t monitor;
} CellularContext_t;

/** One process-wide service initialized before starting tasks. */
static CellularContext_t service;

/** Effective RX capacity excludes the slot that distinguishes full from empty. */
#define CELLULAR_RX_CAPACITY 1024U

/** Aligned static ring with 1024 usable bytes and one reserved slot. */
static union
{
    RingBuffer_t ring;
    uint8_t storage[sizeof(RingBuffer_t) + CELLULAR_RX_CAPACITY + 1U];
} uart_rx;

/** Sticky hardware error mask protected by the RX guard. */
static uint32_t rx_errors;

/** A short feed latches overflow independently of the hardware error mask. */
static bool rx_overflow;

uint16_t cellular_rx_feed(const uint8_t *data, uint16_t length)
{
    uint32_t state = cellular_port.rx_lock();
    uint16_t accepted = ringbuffer_write_const(&uart_rx.ring, data, length, sizeof uart_rx.storage);
    if (accepted < length)
    {
        rx_overflow = true;
    }
    cellular_port.rx_unlock(state);
    return accepted;
}

void cellular_rx_error(uint32_t errors)
{
    uint32_t state = cellular_port.rx_lock();
    rx_errors |= errors;
    cellular_port.rx_unlock(state);
}

/** @return The current number of unread RX bytes. */
static uint16_t rx_available(void)
{
    uint32_t state = cellular_port.rx_lock();
    uint16_t used = ringbuffer_used(&uart_rx.ring, sizeof uart_rx.storage);
    cellular_port.rx_unlock(state);
    return used;
}

/** Copy up to capacity bytes into dst. @return Bytes removed from the RX ring. */
static uint16_t rx_read(uint8_t *dst, uint16_t capacity)
{
    uint32_t state = cellular_port.rx_lock();
    uint16_t count = ringbuffer_read(&uart_rx.ring, dst, capacity, sizeof uart_rx.storage);
    cellular_port.rx_unlock(state);
    return count;
}

/** Take the RX fault latches atomically and update worker c's diagnostics. */
static void rx_collect_faults(CellularContext_t *c)
{
    uint32_t state = cellular_port.rx_lock();
    uint32_t errors = rx_errors;
    bool overflow = rx_overflow;
    rx_errors = 0;
    rx_overflow = false;
    cellular_port.rx_unlock(state);

    c->wire.errors |= errors;
    if (overflow)
    {
        c->wire.fault = CELLULAR_ERR_RX_OVERFLOW;
        cellular_port.lock();
        ++c->stats.rx_overflow_count;
        cellular_port.unlock();
    }
}

/** Discard queued UART input and faults in one RX critical section.
 * @param overflow Receives the previous stream's overflow latch.
 * @return Unread bytes removed from the ring.
 */
static uint16_t rx_discard(bool *overflow)
{
    uint32_t state = cellular_port.rx_lock();
    uint16_t discarded = ringbuffer_used(&uart_rx.ring, sizeof uart_rx.storage);
    ringbuffer_init(&uart_rx.ring);
    *overflow = rx_overflow;
    rx_errors = 0;
    rx_overflow = false;
    cellular_port.rx_unlock(state);
    return discarded;
}

/** Remove input from the previous modem power cycle and account for its overflow. */
static void rx_clear(CellularContext_t *c)
{
    bool overflow;
    uint16_t discarded = rx_discard(&overflow);
    cellular_port.lock();
    c->stats.uart_rx_bytes += discarded;
    c->stats.rx_overflow_count += overflow;
    cellular_port.unlock();
}

/** Observe basic ML307 CEREG notification data of length bytes for service context. */
static void registration(const uint8_t *data, uint16_t length, void *context)
{
    CellularContext_t *c = context;
    if (c->status.state == CELL_STOPPING)
    {
        return;
    }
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
            c->session.connected = c->session.subscribed = false;
            c->status.error_state = c->status.state;
            c->status.last_error = CELLULAR_ERR_NETWORK;
            c->status.raw_error = c->net.reason;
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

/** Observe a borrowed MQTT URC of length bytes for service context.
 * Request acknowledgements are matched by the active descriptor first. */
static void mqtt_urc(const uint8_t *data, uint16_t length, void *context)
{
    CellularContext_t *c = context;
    if (c->status.state == CELL_STOPPING)
    {
        return;
    }
    (void)length;
    bool early_grant = c->status.state == CELL_CONNECT && c->at.async_seen;
    Ml307Notice_t notice = ml307_notice(&c->session, (const char *)data, early_grant);
    bool lost = notice == ML307_NOTICE_DROP;
    if (lost || notice == ML307_NOTICE_MESSAGE)
    {
        if (lost || !c->at.streaming || c->status.state != CELL_ONLINE || !c->session.subscribed)
        {
            c->rx.ambiguous = c->rx.ambiguous || c->rx.used != 0;
            c->rx.used = 0;
            c->rx.invalid = true;
        }
        else if (ml307_rx_end(&c->rx, c->session.connection))
        {
            CellularEvent_t event = {.type = CELLULAR_EVT_MESSAGE, .topic = c->rx_topic,
                                     .payload = c->rx.bytes, .length = c->rx.total};
            c->cb(&event, c->context);
        }
        if (c->rx.invalid)
        {
            cellular_port.lock();
            ++c->stats.at_error_count;
            cellular_port.unlock();
        }
        return;
    }
    if (notice == ML307_NOTICE_DISCONNECT)
    {
        cellular_port.lock();
        c->status.error_state = c->status.state;
        c->status.state = CELL_BACKOFF;
        c->status.last_error = CELLULAR_ERR_MQTT_CONNECT;
        c->status.raw_error = c->session.reason;
        cellular_port.unlock();
    }
    else if (notice == ML307_NOTICE_UNKNOWN)
    {
        ++c->at.unknown;
    }
}

/** Check device-specific topic for client and direction suffix. @return Exact match. */
static bool device_topic(const char *topic, const char *client, const char *suffix)
{
    const char prefix[] = "/v1/device/";
    size_t length = strlen(client);
    return !strncmp(topic, prefix, sizeof prefix - 1) &&
           !strncmp(topic + sizeof prefix - 1, client, length) &&
           !strcmp(topic + sizeof prefix - 1 + length, suffix);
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
    if (!cfg || !cfg->port || !cb || !cfg->tls_enabled || !cfg->clean_session || !cfg->keep_alive_s)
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
        if (!s || !*s || strpbrk(s, "\"\r\n\\") || strlen(s) >= sizeof c->strings - used)
        {
            return CELLULAR_ERR_INVALID_PARAM;
        }
        size_t n = strlen(s) + 1;
        *fields[i] = memcpy(c->strings + used, s, n);
        used += n;
    }
    if (strpbrk(c->cfg.client_id, "/+#") ||
        !device_topic(c->rx_topic, c->cfg.client_id, "/rx") ||
        !device_topic(c->tx_topic, c->cfg.client_id, "/tx") ||
        !ml307_config_fits(&c->cfg))
    {
        return CELLULAR_ERR_INVALID_PARAM;
    }
    c->registration = (AtUrcNode_t){"+CEREG:", registration, c, NULL};
    c->at.error_code = ml307_error_code;
    c->mqtt = (AtUrcNode_t){ML307_MQTT_PREFIX, mqtt_urc, c, NULL};
    if (!at_register(&c->at, &c->mqtt) ||
        !at_register(&c->at, &c->registration))
    {
        return CELLULAR_ERR_INVALID_PARAM;
    }
    c->at.owner = &c->rx;
    c->at.begin_body = ml307_rx_begin;
    c->at.body_byte = ml307_rx_byte;
    c->rx.topic = c->rx_topic;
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
    if (c->stop_id || stop != (c->start_id != 0) || id == c->start_id ||
        pool_contains(&c->pool, id))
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

/** Validate and copy caller inputs as documented by cellular.h. @return Admission result. */
CellularError_t cellular_publish(const char *topic, const uint8_t *payload, uint16_t length,
                                 uint8_t qos, CellularPriority_t priority, uint32_t request_id)
{
    CellularContext_t *c = &service;
    if (!c->cb)
    {
        return CELLULAR_ERR_NOT_INITIALIZED;
    }
    if (!request_id || !topic || strcmp(topic, c->tx_topic) || !payload || !length ||
        length > 257U || qos > 1U || (unsigned)priority > CELL_LOW)
    {
        return CELLULAR_ERR_INVALID_PARAM;
    }
    cellular_port.lock();
    if (c->status.state != CELL_ONLINE || c->stop_id)
    {
        cellular_port.unlock();
        return CELLULAR_ERR_OFFLINE;
    }
    if (pool_contains(&c->pool, request_id))
    {
        cellular_port.unlock();
        return CELLULAR_ERR_BUSY;
    }
    PublishSlot_t *slot = pool_reserve(&c->pool, request_id, priority, &c->stats);
    cellular_port.unlock();
    if (!slot)
    {
        return CELLULAR_ERR_NO_RESOURCE;
    }
    slot->length = length;
    slot->qos = qos;
    memcpy(slot->bytes, payload, length);
    cellular_port.lock();
    bool committed = pool_commit(&c->pool, slot, c->status.state == CELL_ONLINE && !c->stop_id);
    cellular_port.unlock();
    if (!committed)
    {
        return CELLULAR_ERR_OFFLINE;
    }
    cellular_port.wake();
    return CELLULAR_OK;
}

/** Withdraw queued request_id before dequeue. @return Synchronous cancellation status. */
CellularError_t cellular_cancel(uint32_t request_id)
{
    if (!service.cb || !request_id)
    {
        return service.cb ? CELLULAR_ERR_INVALID_PARAM : CELLULAR_ERR_NOT_INITIALIZED;
    }
    cellular_port.lock();
    CellularError_t result = pool_cancel(&service.pool, request_id);
    cellular_port.unlock();
    if (result == CELLULAR_OK)
    {
        cellular_port.wake();
    }
    return result;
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
    if (type == CELLULAR_EVT_ERROR || (type == CELLULAR_EVT_OFFLINE && result != CELLULAR_ERR_CANCELLED))
    {
        event.raw_error = c->status.raw_error;
        event.error_state = c->status.error_state;
        event.cause = result;
    }
    c->cb(&event, c->context);
}

/** Resolve c's active publication with cause and raw evidence before callback. */
static void publish_done(CellularContext_t *c, CellularError_t cause, int32_t raw)
{
    Ml307Publish_t *tx = &c->tx;
    CellularEvent_t event = {.type = CELLULAR_EVT_PUBLISH_DONE, .request_id = tx->slot->id,
                             .result = cause, .stage = CELL_ACCEPTED, .raw_error = raw};
    if (cause == CELLULAR_OK)
    {
        event.stage = tx->slot->qos ? CELL_BROKER_ACKED : CELL_MODEM_ACCEPTED;
    }
    else if (tx->offset == tx->slot->length)
    {
        event.result = CELLULAR_ERR_DELIVERY_UNKNOWN;
        if (tx->have_mid && c->at.ok)
        {
            event.stage = CELL_MODEM_ACCEPTED;
        }
    }
    cellular_port.lock();
    if (cause != CELLULAR_OK)
    {
        event.cause = cause;
        event.error_state = cause == CELLULAR_ERR_CANCELLED ? CELL_STOPPING : CELL_ONLINE;
        c->status.error_state = event.error_state;
        c->status.last_error = cause;
        c->status.raw_error = raw;
        ++c->stats.publish_fail_count;
    }
    pool_release(&c->pool);
    *tx = (Ml307Publish_t){0};
    cellular_port.unlock();
    c->cb(&event, c->context);
}

/** Return pending publications in c with result before notifying shutdown or disconnect. */
static void drain_publish(CellularContext_t *c, CellularError_t result)
{
    CellularEvent_t events[CFG_CELLULAR_TX_SLOTS];
    cellular_port.lock();
    unsigned count = pool_drain(&c->pool, events, result);
    c->stats.publish_fail_count += count;
    cellular_port.unlock();
    for (unsigned i = 0; i < count; ++i)
    {
        c->cb(&events[i], c->context);
    }
}

/** Start c's publication on an idle engine at now. */
static void schedule_publish(CellularContext_t *c, uint32_t now)
{
    cellular_port.lock();
    const PublishSlot_t *slot = !c->stop_id && c->status.state == CELL_ONLINE ?
                                pool_next(&c->pool) : NULL;
    cellular_port.unlock();
    if (slot && !ml307_publish_begin(&c->tx, slot, c->session.connection,
                                      c->tx_topic, &c->at, now))
    {
        publish_done(c, CELLULAR_ERR_INVALID_PARAM, 0);
    }
}

/** Initial echo-independent sync after power-up. */
static const AtDescriptor_t sync_command = {"AT", CFG_CELLULAR_SYNC_MS, 0, NULL, NULL};

/** Apply the completed non-publish result for worker c at now before delivering later URCs. */
static void complete_command(CellularContext_t *c, AtResult_t result, uint32_t now)
{
    bool session_command = c->at.context == &c->session;
    if (result == AT_SUCCESS)
    {
        c->wire.reset_used = false;
    }
    cellular_port.lock();
    CellularError_t error = CELLULAR_OK;
    if (c->at.context == &c->monitor)
    {
        ml307_monitor_result(&c->monitor, result, &c->net, &c->status);
    }
    else if (!session_command)
    {
        error = ml307_result(&c->net, result, now, &c->status);
    }
    else if (c->status.state == CELL_CONNECT || c->status.state == CELL_SUBSCRIBE)
    {
        error = ml307_session_result(&c->session, result, &c->status, now);
    }
    if (result == AT_FAILURE)
    {
        if (c->at.raw_error)
        {
            c->status.raw_error = c->at.raw_error;
        }
        ++c->stats.at_error_count;
    }
    cellular_port.unlock();
    if (error != CELLULAR_OK)
    {
        emit(c, CELLULAR_EVT_ERROR, 0, error);
    }
    else if (session_command && c->status.state == CELL_ONLINE)
    {
        c->monitor = (Ml307Monitor_t){.mqtt = now, .registration = now, .signal = now};
        if (!c->init_done)
        {
            c->init_done = true;
            emit(c, CELLULAR_EVT_INIT_DONE, c->start_id, CELLULAR_OK);
        }
        c->online_notified = true;
        emit(c, CELLULAR_EVT_ONLINE, 0, CELLULAR_OK);
    }
}

/** Settle complete wire results before a later line can change session state. */
static void feed_lines(CellularContext_t *c, const uint8_t *bytes, uint16_t n)
{
    AtEngine_t *at = &c->at;
    while (n && !at->damaged)
    {
        const uint8_t *end = memchr(bytes, '\n', n);
        uint16_t count = end ? (uint16_t)(end - bytes + 1) : n;
        at_feed(at, bytes, count);
        bytes += count;
        n -= count;
        if (at->descriptor && at->result == AT_SUCCESS && at->context == &c->session &&
            c->status.state == CELL_SUBSCRIBE && wire_idle(&c->wire, cellular_port.uart))
        {
            uint32_t now = cellular_port.clock->get_time_ms();
            complete_command(c, at_poll(at, now), now);
        }
        else if (at->descriptor && at->result == AT_SUCCESS && c->tx.slot &&
            c->status.state == CELL_ONLINE && c->session.connection == c->tx.connection &&
            wire_idle(&c->wire, cellular_port.uart))
        {
            at_poll(at, cellular_port.clock->get_time_ms());
            publish_done(c, CELLULAR_OK, 0);
        }
    }
}

/** Write c's pending command, then process a bounded UART batch before checking time.
 * @return The transaction outcome or waiting/idle. */
static AtResult_t pump_at(CellularContext_t *c)
{
    AtEngine_t *at = &c->at;
    AtWire_t *w = &c->wire;
    w->errors = 0;
    w->fault = CELLULAR_OK;
    bool sending_probe = w->recovering && at->descriptor && !at->sent;
    if (!sending_probe)
    {
        rx_collect_faults(c);
    }
    if (w->fault == CELLULAR_OK && !w->errors && at->descriptor && !at->sent)
    {
        uint16_t length = (uint16_t)strlen(at->command);
        uint16_t discarded = 0;
        bool overflow = false;
        if (sending_probe)
        {
            /* Establish the RX boundary immediately before attempting TX admission. */
            discarded = rx_discard(&overflow);
        }
        AtTransportStatus_t tx = wire_write(w, cellular_port.uart,
                                            (const uint8_t *)at->command, length);
        if (tx == AT_TRANSPORT_ERROR)
        {
            w->errors = AT_UART_ERROR;
        }
        if (tx == AT_TRANSPORT_OK)
        {
            at_sent(at);
        }
        if (tx == AT_TRANSPORT_OK || discarded || overflow)
        {
            cellular_port.lock();
            c->stats.uart_tx_bytes += tx == AT_TRANSPORT_OK ? length : 0;
            c->stats.uart_rx_bytes += discarded;
            c->stats.rx_overflow_count += overflow;
            cellular_port.unlock();
        }
        if (sending_probe && tx == AT_TRANSPORT_BUSY)
        {
            /* No probe was sent. Keep the deadline and establish a new boundary next time. */
            return at_poll(at, cellular_port.clock->get_time_ms());
        }
    }
    const AtDescriptor_t *d = at->descriptor;
    uint32_t entered = cellular_port.clock->get_time_ms();
    uint32_t duration = d ? (at->timing_async ? d->async_ms : d->response_ms) : 0;
    bool expired = d && entered - at->since >= duration;
    if (expired && !at->deadline_bytes)
    {
        /* Freeze the boundary once. Later arrivals cannot postpone this timeout. */
        at->deadline_bytes = rx_available();
    }
    while (c->batches_left && (!expired || at->deadline_bytes))
    {
        uint8_t bytes[64];
        uint16_t limit = at->deadline_bytes;
        uint16_t capacity = limit && limit < sizeof bytes ? limit : sizeof bytes;
        uint16_t n = rx_read(bytes, capacity);
        if (limit)
        {
            at->deadline_bytes = n ? (uint16_t)(limit - n) : 0;
        }
        rx_collect_faults(c);
        if (!n)
        {
            break;
        }
        --c->batches_left;
        if (w->fault == CELLULAR_OK && !w->errors && !at->damaged)
        {
            feed_lines(c, bytes, n);
        }
        cellular_port.lock();
        c->stats.uart_rx_bytes += n;
        c->stats.unknown_urc_count = at->unknown;
        cellular_port.unlock();
        if (limit && !at->deadline_bytes)
        {
            break;
        }
    }
    if (w->fault == CELLULAR_ERR_RX_OVERFLOW)
    {
        if (!w->errors)
        {
            w->errors = AT_UART_OVERFLOW;
        }
        return AT_FAULT;
    }
    if (w->errors || at->damaged)
    {
        w->fault = w->errors ? CELLULAR_ERR_UART : CELLULAR_ERR_AT_RESPONSE;
        return AT_FAULT;
    }
    uint32_t now = cellular_port.clock->get_time_ms();
    if (!wire_idle(&c->wire, cellular_port.uart))
    {
        if (at->descriptor && now - at->since < at->descriptor->response_ms)
        {
            return AT_WAITING;
        }
        return AT_TIMEOUT;
    }
    if (at->descriptor && at->result == AT_WAITING)
    {
        if (!expired && now - at->since >= duration && !c->batches_left)
        {
            at->deadline_bytes = rx_available();
        }
        if (at->deadline_bytes)
        {
            return AT_WAITING;
        }
    }
    return at_poll(at, now);
}

/** Accept a complete ML307 +CSQ line, ignoring unused context. @return Valid syntax. */
static bool probe_info(const char *line, void *context)
{
    (void)context;
    return ml307_csq(line, NULL);
}

/** Bound cancellation for c, reporting isolation only once. @return Driver outcome. */
static AtTransportStatus_t release_tx(CellularContext_t *c)
{
    bool isolated = c->wire.isolated;
    AtTransportStatus_t result = wire_abort(&c->wire, cellular_port.uart,
                                             cellular_port.clock->get_time_ms());
    if (result == AT_TRANSPORT_ERROR && !isolated)
    {
        cellular_port.lock();
        c->status.error_state = c->status.state;
        c->status.raw_error = AT_TRANSPORT_ERROR;
        c->status.last_error = CELLULAR_ERR_UART;
        ++c->stats.at_error_count;
        cellular_port.unlock();
        emit(c, CELLULAR_EVT_ERROR, 0, CELLULAR_ERR_UART);
    }
    return result;
}

/** Record transport failure result and invalidate c's unfinished response. */
static void lose_sync(CellularContext_t *c, AtResult_t result)
{
    CellularError_t error = result == AT_TIMEOUT ? CELLULAR_ERR_AT_TIMEOUT :
                            result == AT_FAULT ? c->wire.fault : CELLULAR_ERR_AT_RESPONSE;
    cellular_port.lock();
    c->status.error_state = c->status.state;
    c->status.state = CELL_BACKOFF;
    c->status.last_error = error;
    c->status.raw_error = (int32_t)c->wire.errors;
    c->stats.at_timeout_count += result == AT_TIMEOUT;
    c->stats.at_error_count += result != AT_TIMEOUT;
    cellular_port.unlock();
    c->wire.recovering = true;
    c->rx = (Ml307Rx_t){.topic = c->rx_topic};
    at_reset(&c->at);
    emit(c, CELLULAR_EVT_ERROR, 0, error);
    release_tx(c);
}

/** Advance c's publication after UART result at now. Never retry the business payload. */
static void process_publish(CellularContext_t *c, AtResult_t result, uint32_t now)
{
    Ml307Publish_t *tx = &c->tx;
    if (c->status.state != CELL_ONLINE || c->session.connection != tx->connection)
    {
        if (tx->offset == tx->slot->length && !c->wire.pending)
        {
            at_reset(&c->at);
            publish_done(c, c->status.last_error, c->status.raw_error);
            return;
        }
        result = AT_FAULT;
        c->wire.fault = c->status.last_error;
        c->wire.errors = (uint32_t)c->status.raw_error;
    }
    if (result == AT_WAITING)
    {
        int sent = ml307_publish_send(tx, &c->at, &c->wire, cellular_port.uart, now);
        if (sent > 0)
        {
            cellular_port.lock();
            c->stats.uart_tx_bytes += (uint32_t)sent;
            cellular_port.unlock();
        }
        if (sent >= 0)
        {
            return;
        }
        result = AT_FAULT;
        c->wire.fault = CELLULAR_ERR_UART;
        c->wire.errors = AT_UART_ERROR;
    }
    if (result == AT_TIMEOUT || result == AT_FAULT)
    {
        /* Never send a probe as the rest of an unfinished payload. */
        if (c->at.sent && tx->offset < tx->slot->length)
        {
            c->wire.reset_due = true;
        }
        lose_sync(c, result);
        publish_done(c, result == AT_TIMEOUT ? CELLULAR_ERR_AT_TIMEOUT : c->wire.fault,
                     (int32_t)c->wire.errors);
        return;
    }
    publish_done(c, result == AT_SUCCESS ? CELLULAR_OK : CELLULAR_ERR_MQTT_PUBLISH,
                 c->at.raw_error);
}

/** Recover c after uncertain framing. Preserve registered handlers across restart. */
static void recover(CellularContext_t *c)
{
    /** Require a distinctive information line before the final OK. */
    static const AtDescriptor_t probe = {"AT+CSQ", CFG_CELLULAR_SYNC_MS, 0, probe_info, NULL};
    AtWire_t *w = &c->wire;
    if (!w->probing)
    {
        if (release_tx(c) != AT_TRANSPORT_OK)
        {
            return;
        }
        if (w->reset_due && w->reset_used)
        {
            /* One power cycle per outage. Keep probing a silent modem at low rate. */
            if (cellular_port.clock->get_time_ms() - w->retry_since < 60000U)
            {
                return;
            }
            w->reset_due = false;
        }
        if (w->reset_due)
        {
            w->reset_used = true;
            w->reset_due = w->recovering = false;
            cellular_port.modem->set_power(false);
            rx_clear(c);
            cellular_port.lock();
            ++c->stats.modem_reset_count;
            ++c->status.modem_reset_count;
            c->status.network_status = CELL_NETWORK_UNKNOWN;
            c->status.state = CELL_OFF;
            cellular_port.unlock();
            emit(c, CELLULAR_EVT_MODEM_RESET, 0, c->status.last_error);
            return;
        }
        if (!c->at.descriptor)
        {
            at_reset(&c->at);
            at_begin(&c->at, &probe, c, cellular_port.clock->get_time_ms(), NULL, 0);
        }
    }
    c->at.suppress_urcs = true;
    AtResult_t result = pump_at(c);
    c->at.suppress_urcs = false;
    if (result == AT_WAITING)
    {
        w->probing = c->at.sent;
        return;
    }
    w->probing = false;
    at_reset(&c->at);
    if (result != AT_SUCCESS)
    {
        w->retry_since = cellular_port.clock->get_time_ms();
        w->reset_due = true;
        lose_sync(c, result);
        return;
    }
    w->recovering = false;
    cellular_port.lock();
    c->status.network_status = CELL_NETWORK_UNKNOWN;
    c->status.state = CELL_OFF;
    cellular_port.unlock();
}

/** Settle accepted requests in c before cutting power. Only a synchronized command
 * channel can issue MQTTDISC. Preserve quarantined UART storage across start/stop.
 * @param start Startup request identifier.
 * @param stop Shutdown request identifier.
 */
static void process_stop(CellularContext_t *c, uint32_t start, uint32_t stop)
{
    uint32_t now = cellular_port.clock->get_time_ms();
    if (c->status.state != CELL_STOPPING)
    {
        bool online = c->status.state == CELL_ONLINE;
        /* Consume evidence already available without starting another data segment. */
        if (c->tx.slot && c->tx.offset == c->tx.slot->length)
        {
            AtResult_t result = pump_at(c);
            if (c->tx.slot && (result != AT_WAITING || c->status.state != CELL_ONLINE))
            {
                process_publish(c, result, now);
            }
        }
        bool can_disconnect = c->session.connected && !c->wire.recovering &&
                              !c->wire.pending && (!c->at.descriptor || c->at.ok);
        cellular_port.lock();
        c->status.state = CELL_STOPPING;
        cellular_port.unlock();
        c->stopping_at = now;
        if (c->tx.slot)
        {
            publish_done(c, CELLULAR_ERR_CANCELLED, 0);
        }
        drain_publish(c, CELLULAR_ERR_CANCELLED);
        if (!c->init_done)
        {
            emit(c, CELLULAR_EVT_INIT_DONE, start, CELLULAR_ERR_CANCELLED);
        }
        if (online)
        {
            emit(c, CELLULAR_EVT_OFFLINE, 0, CELLULAR_ERR_CANCELLED);
        }
        at_reset(&c->at);
        if (can_disconnect)
        {
            ml307_disconnect(&c->session, &c->at, now);
        }
    }
    if (c->at.descriptor)
    {
        AtResult_t result = pump_at(c);
        if (result == AT_WAITING && now - c->stopping_at < CFG_CELLULAR_STOP_MS)
        {
            return;
        }
        if (result != AT_SUCCESS)
        {
            bool timeout = result == AT_TIMEOUT || result == AT_WAITING;
            CellularError_t error = timeout ? CELLULAR_ERR_AT_TIMEOUT :
                                    result == AT_FAULT ? c->wire.fault : CELLULAR_ERR_AT_RESPONSE;
            cellular_port.lock();
            c->status.error_state = CELL_STOPPING;
            c->status.last_error = error;
            c->status.raw_error = (int32_t)c->wire.errors;
            c->stats.at_timeout_count += timeout;
            c->stats.at_error_count += !timeout;
            cellular_port.unlock();
            emit(c, CELLULAR_EVT_ERROR, 0, error);
        }
        at_reset(&c->at);
    }
    if (release_tx(c) == AT_TRANSPORT_BUSY)
    {
        return;
    }
    c->wire.probing = c->wire.recovering = c->wire.reset_due = c->wire.reset_used = false;
    cellular_port.modem->set_power(false);
    cellular_port.modem->set_sim_power(false);
    rx_clear(c);
    c->started = c->init_done = c->online_notified = false;
    c->session = (Ml307Session_t){0};
    cellular_port.lock();
    c->start_id = c->stop_id = 0;
    c->status.state = CELL_OFF;
    c->status.network_status = CELL_NETWORK_UNKNOWN;
    cellular_port.unlock();
    emit(c, CELLULAR_EVT_STOPPED, stop, CELLULAR_OK);
}

/** Pump worker c once. Only the worker writes protocol state. */
static void process_requests(CellularContext_t *c)
{
    cellular_port.lock();
    uint32_t start = c->start_id, stop = c->stop_id;
    cellular_port.unlock();
    if (!start)
    {
        return;
    }
    if (stop)
    {
        process_stop(c, start, stop);
        return;
    }
    drain_publish(c, CELLULAR_OK);
    uint32_t now = cellular_port.clock->get_time_ms();
    if (!c->started)
    {
        c->started = true;
        c->started_at = now;
        c->retry = (Retry_t){0};
    }
    if (!c->init_done && now - c->started_at >= CFG_CELLULAR_INIT_TIMEOUT_MS)
    {
        c->init_done = true;
        emit(c, CELLULAR_EVT_INIT_DONE, start, CELLULAR_ERR_OFFLINE);
    }
    if (c->wire.recovering)
    {
        recover(c);
        return;
    }
    if (c->wire.pending && !c->at.descriptor && !wire_idle(&c->wire, cellular_port.uart))
    {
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
        c->status.error_state = CELL_OFF;
        c->status.last_error = CELLULAR_OK;
        c->status.state = CELL_BOOT;
        cellular_port.unlock();
    }
    if (c->net.step == NET_SYNC && !c->at.descriptor)
    {
        if (!cellular_port.modem->power_ready() ||
            (uint32_t)(now - c->net.since) < c->net.delay)
        {
            return;
        }
        at_begin(&c->at, &sync_command, c, now, NULL, 0);
    }
    if (c->status.state == CELL_ONLINE &&
        now - c->status.last_online_tick >= CFG_CELLULAR_STABLE_S * 1000U)
    {
        c->retry.base = 0;
    }
    if (c->status.state == CELL_BACKOFF && !c->at.descriptor &&
        now - c->retry.since >= c->retry.delay)
    {
        cellular_port.lock();
        c->status.state = CELL_DATA_READY;
        ++c->status.reconnect_count;
        ++c->stats.mqtt_reconnect_count;
        cellular_port.unlock();
    }
    if (c->status.state == CELL_DATA_READY)
    {
        uint8_t index = c->session.connection;
        if (c->session.step || c->session.connected)
        {
            index = (uint8_t)((index + 1U) % 6U);
        }
        c->rx = (Ml307Rx_t){.topic = c->rx_topic};
        c->session = (Ml307Session_t){.connection = index};
        const ModemControl_t *modem = cellular_port.modem;
        int32_t code = modem->verify_tls_profile ? modem->verify_tls_profile(c->cfg.host) : -1;
        cellular_port.lock();
        c->status.state = code ? CELL_BACKOFF : CELL_CONNECT;
        if (code)
        {
            c->status.error_state = CELL_CONNECT;
            c->status.raw_error = code;
            c->status.last_error = CELLULAR_ERR_TLS;
        }
        cellular_port.unlock();
        if (code)
        {
            retry_arm(&c->retry, now, CELLULAR_ERR_TLS, c->cfg.client_id);
            emit(c, CELLULAR_EVT_ERROR, 0, CELLULAR_ERR_TLS);
            return;
        }
    }
    ml307_schedule(&c->net, &c->at, now);
    if (!c->at.descriptor && (c->status.state == CELL_CONNECT || c->status.state == CELL_SUBSCRIBE) &&
        !ml307_session_schedule(&c->session, &c->at, &c->cfg, c->rx_topic, now))
    {
        cellular_port.lock();
        c->status.error_state = c->status.state;
        c->status.raw_error = 0;
        c->status.state = CELL_BACKOFF;
        c->status.last_error = CELLULAR_ERR_INVALID_PARAM;
        cellular_port.unlock();
        retry_arm(&c->retry, now, CELLULAR_ERR_INVALID_PARAM, c->cfg.client_id);
        emit(c, CELLULAR_EVT_ERROR, 0, CELLULAR_ERR_INVALID_PARAM);
        return;
    }
    if (!c->at.descriptor)
    {
        schedule_publish(c, now);
    }
    if (c->status.state == CELL_ONLINE && !c->at.descriptor)
    {
        ml307_monitor_schedule(&c->monitor, c->session.connection, &c->at, now);
    }
    CellularState_t previous = c->status.state;
    AtResult_t result = pump_at(c);
    if (c->tx.slot)
    {
        process_publish(c, result, now);
    }
    else if (result == AT_SUCCESS || result == AT_FAILURE)
    {
        complete_command(c, result, now);
    }
    else if (result == AT_TIMEOUT || result == AT_FAULT)
    {
        lose_sync(c, result);
    }
    if (previous != CELL_BACKOFF && c->status.state == CELL_BACKOFF && !c->wire.recovering)
    {
        retry_arm(&c->retry, now, c->status.last_error, c->cfg.client_id);
    }
    if (c->online_notified && c->status.state != CELL_ONLINE)
    {
        c->online_notified = false;
        c->session.connected = c->session.subscribed = false;
        if (c->tx.slot)
        {
            publish_done(c, c->status.last_error, c->status.raw_error);
        }
        drain_publish(c, CELLULAR_ERR_OFFLINE);
        emit(c, CELLULAR_EVT_OFFLINE, 0, c->status.last_error);
    }
}

#ifndef CFG_CELLULAR_HEALTH_MS
#define CFG_CELLULAR_HEALTH_MS 100U
#endif

/** Reduce wait to the time remaining on a wrapping timer since start at now. */
static void limit_wait(uint32_t *wait, uint32_t now, uint32_t start, uint32_t duration)
{
    uint32_t age = now - start;
    uint32_t left = age >= duration ? 0 : duration - age;
    if (left < *wait)
    {
        *wait = left;
    }
}

/** @return Worker c's next deadline in ms from now, including periodic health checks. */
static uint32_t next_wait(CellularContext_t *c, uint32_t now)
{
    uint32_t wait = CFG_CELLULAR_HEALTH_MS;
    if (!c->start_id)
    {
        return wait;
    }
    if (!c->started || (c->stop_id && c->status.state != CELL_STOPPING))
    {
        return 0;
    }
    if (!c->init_done && !c->stop_id)
    {
        limit_wait(&wait, now, c->started_at, CFG_CELLULAR_INIT_TIMEOUT_MS);
    }
    if (c->wire.aborting)
    {
        limit_wait(&wait, now, c->wire.abort_since, CFG_CELLULAR_ABORT_MS);
        return wait;
    }
    if (c->wire.isolated)
    {
        return wait;
    }
    if (c->stop_id)
    {
        limit_wait(&wait, now, c->stopping_at, CFG_CELLULAR_STOP_MS);
    }
    if (c->at.descriptor)
    {
        const AtDescriptor_t *d = c->at.descriptor;
        limit_wait(&wait, now, c->at.since, c->at.timing_async ? d->async_ms : d->response_ms);
    }
    else if (c->wire.recovering)
    {
        if (c->wire.reset_due && c->wire.reset_used)
        {
            limit_wait(&wait, now, c->wire.retry_since, 60000U);
        }
        else
        {
            return 0;
        }
    }
    else if (c->status.state == CELL_BACKOFF)
    {
        limit_wait(&wait, now, c->retry.since, c->retry.delay);
    }
    else if (c->status.state == CELL_ONLINE)
    {
        if (c->pool.count)
        {
            return 0;
        }
        limit_wait(&wait, now, c->monitor.mqtt, CFG_CELLULAR_MQTT_CHECK_MS);
        limit_wait(&wait, now, c->monitor.registration, CFG_CELLULAR_REG_CHECK_MS);
        limit_wait(&wait, now, c->monitor.signal, CFG_CELLULAR_CSQ_MS);
    }
    else if (c->net.step != NET_SYNC || c->status.state == CELL_OFF || c->net.delay)
    {
        limit_wait(&wait, now, c->net.since, c->net.delay);
    }
    return wait;
}

/** Complete one inspection and then publish progress. @return Maximum worker wait in ms. */
uint32_t cellular_process(void)
{
    CellularContext_t *c = &service;
    uint16_t used = rx_available();
    c->batches_left = 4;
    process_requests(c);
    uint16_t remaining = rx_available();
    uint32_t now = cellular_port.clock->get_time_ms();
    cellular_port.lock();
    if (used > c->stats.rx_peak_usage)
    {
        c->stats.rx_peak_usage = used;
    }
    uint32_t wait = next_wait(c, now);
    if (remaining && c->start_id && !c->wire.aborting && !c->wire.isolated &&
        !(c->wire.reset_due && c->wire.reset_used) &&
        (c->at.descriptor || c->wire.recovering || c->net.step != NET_SYNC))
    {
        wait = 0;
    }
    ++c->stats.worker_iterations;
    c->stats.last_progress_tick = now;
    cellular_port.unlock();
    return wait;
}
