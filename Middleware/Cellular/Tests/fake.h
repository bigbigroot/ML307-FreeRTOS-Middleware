/** @file Host Port driver and recorder. */
#ifndef FAKE_H
#define FAKE_H
#include "cellular_port.h"
/** PC-only UART capture, virtual time and event log. */
typedef struct
{
    bool power, sim, locked;
    uint32_t now, batch, done, aborts, rebuilds, errors;
    bool hold;
    const uint8_t *source;
    AtTransportStatus_t abort_result, rebuild_result;
    uint8_t tx[8192], rx[1024];
    unsigned length, head, used, count;
    CellularEvent_t events[64];
} Fake_t;
/** Test-owned virtual hardware. */
extern Fake_t fake;
/** Queue a NUL-terminated UART transcript s excluding the NUL. */
void fake_feed(const char *s);
/** Capture event metadata into the Fake_t at context. */
void record(const CellularEvent_t *event, void *context);
#endif
