/** @file Link one immutable platform binding per executable. */
#ifndef CELLULAR_PORT_H
#define CELLULAR_PORT_H
#include "cellular.h"

/** A write accepts the entire borrowed segment or nothing. */
typedef enum
{
    AT_TRANSPORT_OK, AT_TRANSPORT_BUSY, AT_TRANSPORT_ERROR
} AtTransportStatus_t;

/** Sticky RX fault bits, atomically cleared by the communication task. */
enum
{
    AT_UART_OVERFLOW = 1U, AT_UART_ERROR = 2U
};

/** Nonblocking UART, read returns bytes copied, write tags each segment by batch. */
typedef struct
{
    AtTransportStatus_t (*write)(const uint8_t *data, uint16_t length, uint32_t batch);
    uint16_t (*read)(uint8_t *dst, uint16_t capacity);
    /** Consume the completion of batch only. True proves the source is released. */
    bool (*tx_done)(uint32_t batch);
    /** Request cancellation once. BUSY requires polling tx_done until the deadline. */
    AtTransportStatus_t (*abort_tx)(uint32_t batch);
    /** Rebuild UART and clear stale interrupts. Only OK proves memory release. */
    AtTransportStatus_t (*rebuild)(void);
    /** Atomically return and clear the UART fault mask. */
    uint32_t (*take_errors)(void);
    /** Current RX occupancy, a scheduling hint. Read still determines actual consumption. */
    uint16_t (*available)(void);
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
} CellularPort_t;

/** Link-time injection owned by the platform. */
extern const CellularPort_t cellular_port;
/** Execute one bounded iteration from the sole communication task.
 * @return Maximum wait in milliseconds, zero when work remains. */
uint32_t cellular_process(void);
#endif
