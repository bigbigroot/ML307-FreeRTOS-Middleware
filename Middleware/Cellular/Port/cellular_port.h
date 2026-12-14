/** @file Link one immutable platform binding per executable. */
#ifndef CELLULAR_PORT_H
#define CELLULAR_PORT_H
#include "cellular.h"

/** A write accepts the entire borrowed segment or nothing. */
typedef enum
{
    AT_TRANSPORT_OK, AT_TRANSPORT_BUSY, AT_TRANSPORT_ERROR
} AtTransportStatus_t;

/** Fallback raw diagnostics for overflow and generic transport errors. */
enum
{
    AT_UART_OVERFLOW = 1U, AT_UART_ERROR = 2U
};

/** Nonblocking UART transmission, with each segment tagged by batch. */
typedef struct
{
    AtTransportStatus_t (*write)(const uint8_t *data, uint16_t length, uint32_t batch);
    /** Consume the completion of batch only. True proves the source is released. */
    bool (*tx_done)(uint32_t batch);
    /** Request cancellation once. BUSY requires polling tx_done until the deadline. */
    AtTransportStatus_t (*abort_tx)(uint32_t batch);
    /** Rebuild UART and clear stale interrupts. Only OK proves memory release. */
    AtTransportStatus_t (*rebuild)(void);
} AtTransport_t;

/** Wrapping monotonic milliseconds. */
typedef struct
{
    uint32_t (*get_time_ms)(void);
} AtClock_t;

/** Board-owned power sequencing. */
typedef struct
{
    void (*set_power)(bool enable);
    void (*set_sim_power)(bool enable);
    bool (*power_ready)(void); /**< True once the board permits serial traffic. */
    /** Return zero only if TLS profile 0 enforces trusted chain and hostname
     * checks for borrowed host. Otherwise return the platform error code. */
    int32_t (*verify_tls_profile)(const char *host);
} ModemControl_t;

/** Static drivers and task synchronization hooks. */
typedef struct
{
    const AtTransport_t *uart;
    const AtClock_t *clock;
    const ModemControl_t *modem;
    void (*lock)(void);
    void (*unlock)(void);
    void (*wake)(void);
    /** Exclude the UART producer and worker from concurrent RX ring or fault latch access.
     * Callable from the worker and producer task or ISR without blocking.
     * Order ring data writes before index publication. Return prior interrupt state.
     */
    uint32_t (*rx_lock)(void);
    /** Leave the RX critical section and restore the saved state. */
    void (*rx_unlock)(uint32_t state);
} CellularPort_t;

/** Link-time injection owned by the platform. */
extern const CellularPort_t cellular_port;
/** Copy as much of data as fits, from a single UART producer in ISR or task context.
 * @param data Source borrowed until return. May be NULL for zero length.
 * @param length Number of source bytes.
 * @return Accepted prefix length. Short writes drop the suffix and latch overflow.
 * The caller notifies the worker after publishing input, including short writes.
 */
uint16_t cellular_rx_feed(const uint8_t *data, uint16_t length);

/** Latch UART hardware errors from the single UART producer in ISR or task context.
 * @param errors Platform-defined bit mask. Zero has no effect. Repeated reports are
 * combined by bitwise OR until taken by the worker. The caller notifies the worker.
 */
void cellular_rx_error(uint32_t errors);

/** Execute one bounded iteration from the sole communication task.
 * @return Maximum wait in milliseconds, zero when work remains. */
uint32_t cellular_process(void);
#endif
