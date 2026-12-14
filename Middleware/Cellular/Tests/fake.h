/**
 * @file fake.h
 * @brief Host Port driver and recorder.
 */

#ifndef FAKE_H
#define FAKE_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "cellular_port.h"

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** PC-only UART capture, virtual time and event log. */
typedef struct
{
    void (*after_unlock)(void);
    bool device_locked;
    unsigned disabled_ports, restores, allowed_ports;
    bool power, sim, booting;
    uint32_t now, batch, done, aborts, rebuilds, errors;
    int32_t tls_error;
    bool hold;
    const uint8_t *source;
    AtTransportStatus_t abort_result, rebuild_result;
    uint8_t tx[8192], rx[1024];
    unsigned length, head, used, count;
    CellularEvent_t events[64];
    uint8_t payloads[64][257];
} Fake_t;

/** Test-owned virtual hardware. */
extern Fake_t fake;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Queue a NUL-terminated UART transcript s excluding the NUL. */
void fake_feed(const char *s);

/** Capture event metadata into the Fake_t at context. */
void record(const CellularEvent_t *event, void *context);

/** Step command and response through worker. */
void fake_exchange(const char *command, const char *response);

/** Start request id and drive the modem through data activation. */
void fake_data_ready(uint32_t id);

/** Check network access through public API. */
void test_network(void);

/** Check SIM, registration and PDP faults. */
void test_access_faults(void);

/** Check MQTT authentication and subscription grants. */
void test_session(void);

/** Start request id and reach online with connection zero. */
void fake_online(uint32_t id);

/** Verify publication admission, transport and delivery. */
void test_publish(void);

/** Feed a module response for connection zero with packet id 18798. */
void fake_modem_accept(void);

/** Complete shutdown, simulating any clean disconnect. */
void fake_finish_stop(void);

#endif
