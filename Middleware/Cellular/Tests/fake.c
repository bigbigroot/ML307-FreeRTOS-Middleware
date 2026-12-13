/** @file Deterministic host Port. */
#include "fake.h"
#include <assert.h>
#include <string.h>

/** Host fixture owned by the test runner. */
Fake_t fake;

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
    (void)batch;
    assert(fake.length + length <= sizeof fake.tx);
    memcpy(fake.tx + fake.length, data, length);
    fake.length += length;
    return AT_TRANSPORT_OK;
}

/** Copy event metadata to context outside critical sections. */
void record(const CellularEvent_t *event, void *context)
{
    Fake_t *f = context;
    assert(!f->locked && f->count < sizeof f->events / sizeof f->events[0]);
    f->events[f->count++] = *event;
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
    assert(!fake.locked);
    fake.locked = true;
}
/** Release the virtual lock. */
static void unlock(void)
{
    assert(fake.locked);
    fake.locked = false;
}
/** The test manually steps the worker. */
static void wake(void)
{
    assert(!fake.locked);
}
/** Inject virtual UART. */
static const AtTransport_t uart = {transmit, receive};
/** Inject wrapping clock. */
static const AtClock_t timer = {now};
/** @return Whether board-specific supply timing has completed. */
static bool power_ready(void)
{
    return !fake.booting;
}
/** Inject board controls. */
static const ModemControl_t modem = {power, sim, power_ready};
/** Bind the service to the host fixture. */
const CellularPort_t cellular_port = {&uart, &timer, &modem, lock, unlock, wake};
