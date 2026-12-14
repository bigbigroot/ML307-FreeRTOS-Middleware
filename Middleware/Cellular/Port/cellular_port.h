/**
 * @file cellular_port.h
 * @brief Link one immutable platform binding per executable.
 */

#ifndef CELLULAR_PORT_H
#define CELLULAR_PORT_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "cellular.h"

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** A write accepts the entire borrowed segment or nothing. */
typedef enum
{
    AT_TRANSPORT_OK,
    AT_TRANSPORT_BUSY,
    AT_TRANSPORT_ERROR
} AtTransportStatus_t;

/** Sticky RX fault bits, atomically cleared by the communication task. */
enum
{
    AT_UART_OVERFLOW = 1U,
    AT_UART_ERROR = 2U
};

/** Nonblocking UART, read returns bytes copied, write tags each segment by batch. */
typedef struct
{
    /**
     * @brief Submit one segment without blocking.
     *
     * @param data Borrowed bytes. Keep the source valid until completion or confirmed release.
     * @param length Number of bytes in the segment.
     * @param batch Identifier used to match completion or cancellation.
     * @return AT_TRANSPORT_OK for full acceptance, AT_TRANSPORT_BUSY for zero bytes accepted,
     *         or AT_TRANSPORT_ERROR on failure.
     */
    AtTransportStatus_t (*write)(const uint8_t *data, uint16_t length, uint32_t batch);

    /**
     * @brief Copy and consume available UART input without blocking.
     *
     * @param[out] dst Caller-owned buffer.
     * @param capacity Maximum number of bytes to copy.
     * @return Number of bytes copied.
     */
    uint16_t (*read)(uint8_t *dst, uint16_t capacity);

    /**
     * @brief Consume the completion for the specified batch.
     *
     * @param batch Identifier supplied to write.
     * @return True if that batch completed and the source is released.
     */
    bool (*tx_done)(uint32_t batch);

    /**
     * @brief Request cancellation of an outstanding batch.
     *
     * @param batch Identifier supplied to write.
     * @return AT_TRANSPORT_OK confirms source release. AT_TRANSPORT_BUSY requires polling
     *         tx_done until the deadline. AT_TRANSPORT_ERROR requires UART recovery.
     */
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
    /** @param enable True to enable modem power, false to disable it. */
    void (*set_power)(bool enable);

    /** @param enable True to enable SIM power, false to disable it. */
    void (*set_sim_power)(bool enable);
    bool (*power_ready)(void); /**< True once the board permits serial traffic. */

    /**
     * @brief Verify that TLS profile 0 enforces trusted-chain and hostname checks.
     *
     * @param host Broker hostname borrowed for the duration of the call.
     * @return Zero when verified, otherwise the platform error code.
     */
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

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Execute one bounded iteration from the sole communication task.
 * @return Maximum wait in milliseconds, zero when work remains. */
uint32_t cellular_process(void);

#endif
