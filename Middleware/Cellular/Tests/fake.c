/**
 * @file fake.c
 * @brief Deterministic host Port.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "fake.h"
#include <assert.h>
#include <pthread.h>
#include <string.h>

/** Real mutual exclusion for racing task calls. */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

/** Track lock ownership per task for callback assertions. */
static _Thread_local bool locked;

/** Host fixture owned by the test runner. */
Fake_t fake;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Advance input by appending transcript s to the ring. */
void fake_feed(const char *s)
{
    while (*s)
    {
        assert(fake.used < sizeof fake.rx);
        fake.rx[(fake.head + fake.used++) % sizeof fake.rx] = (uint8_t)*s++;
    }
}

/** Drain at most capacity bytes to dst. @return Bytes transferred. */
static uint16_t receive(uint8_t *dst, uint16_t capacity)
{
    uint16_t n = 0;
    while (fake.used && n < capacity)
    {
        dst[n++] = fake.rx[fake.head];
        fake.head = (fake.head + 1) % sizeof fake.rx;
        --fake.used;
    }
    return n;
}

/** Capture length bytes of data for batch. @return Whole segment accepted. */
static AtTransportStatus_t transmit(const uint8_t *data, uint16_t length, uint32_t batch)
{
    fake.batch = batch;
    fake.source = data;
    fake.done = fake.hold ? 0 : batch;
    assert(fake.length + length <= sizeof fake.tx);
    memcpy(fake.tx + fake.length, data, length);
    fake.length += length;
    return AT_TRANSPORT_OK;
}

/** Copy event metadata to context outside critical sections. */
void record(const CellularEvent_t *event, void *context)
{
    Fake_t *f = context;
    assert(!locked && f->count < sizeof f->events / sizeof f->events[0]);
    if (event->type == CELLULAR_EVT_INIT_DONE && event->result != CELLULAR_ERR_CANCELLED)
    {
        ++f->restores;
        f->allowed_ports = f->device_locked ? 0 : (0x3ffU & ~f->disabled_ports);
    }
    if (event->type == CELLULAR_EVT_ONLINE ||
        (event->type == CELLULAR_EVT_INIT_DONE && event->result == CELLULAR_OK))
    {
        CellularStatus_t status;
        assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_ONLINE);
    }
    f->events[f->count] = *event;
    if (event->type == CELLULAR_EVT_MESSAGE)
    {
        assert(!strcmp(event->topic, "/v1/device/dev/rx"));
        assert(event->length && event->length <= sizeof f->payloads[0]);
        f->events[f->count].topic = NULL;
        f->events[f->count].payload = memcpy(f->payloads[f->count], event->payload, event->length);
    }
    ++f->count;
}

/** @return Test-controlled milliseconds. */
static uint32_t now(void)
{
    return fake.now;
}

/** Set virtual module supply to on. */
static void power(bool on)
{
    fake.power = on;
}

/** Set virtual SIM supply to on. */
static void sim(bool on)
{
    fake.sim = on;
}

/** Detect accidental nested locks. */
static void lock(void)
{
    assert(!locked);
    assert(!pthread_mutex_lock(&mutex));
    locked = true;
}

/** Release the virtual lock. */
static void unlock(void)
{
    assert(locked);
    locked = false;
    assert(!pthread_mutex_unlock(&mutex));
    if (fake.after_unlock)
    {
        void (*run)(void) = fake.after_unlock;
        fake.after_unlock = NULL;
        run();
    }
}

/** The test manually steps the worker. */
static void wake(void)
{
    assert(!locked);
}

/** Consume a matching batch. @return True when the driver has released memory. */
static bool done(uint32_t batch)
{
    if (fake.done != batch)
    {
        return false;
    }
    fake.done = 0;
    return true;
}

/** Request cancellation of batch. @return Injected cancellation status. */
static AtTransportStatus_t abort_tx(uint32_t batch)
{
    assert(batch == fake.batch);
    ++fake.aborts;
    return fake.abort_result;
}

/** Reinitialize virtual UART. @return Injected rebuild status. */
static AtTransportStatus_t rebuild(void)
{
    ++fake.rebuilds;
    return fake.rebuild_result;
}

/** @return Injected UART error latch, cleared on read. */
static uint32_t take_errors(void)
{
    uint32_t errors = fake.errors;
    fake.errors = 0;
    return errors;
}

/** @return Number of bytes in the virtual RX ring. */
static uint16_t available(void)
{
    return (uint16_t)fake.used;
}

/** Inject virtual UART. */
static const AtTransport_t uart = {transmit, receive,     done,     abort_tx,
                                   rebuild,  take_errors, available};

/** Inject wrapping clock. */
static const AtClock_t timer = {now};

/** @return Whether board-specific supply timing has completed. */
static bool power_ready(void)
{
    return !fake.booting;
}

/** Check expected broker host. @return Simulated profile provisioning result. */
static int32_t verify_tls(const char *host)
{
    assert(!strcmp(host, "broker"));
    return fake.tls_error;
}

/** Inject board controls. */
static const ModemControl_t modem = {power, sim, power_ready, verify_tls};

/** Bind the service to the host fixture. */
const CellularPort_t cellular_port = {&uart, &timer, &modem, lock, unlock, wake};

/** Acknowledge any clean disconnect on the active connection. */
void fake_finish_stop(void)
{
    unsigned before = fake.length;
    cellular_process();
    if (fake.power)
    {
        char response[] = "OK\r\n+MQTTURC: \"conn\",0,2\r\n";
        const char command[] = "AT+MQTTDISC=";
        assert(fake.length == before + sizeof command + 1);
        assert(!memcmp(fake.tx + before, command, sizeof command - 1));
        strchr(response, ',')[1] = (char)fake.tx[before + sizeof command - 1];
        fake_feed(response);
        cellular_process();
    }
    assert(!fake.power && fake.events[fake.count - 1].type == CELLULAR_EVT_STOPPED);
}
