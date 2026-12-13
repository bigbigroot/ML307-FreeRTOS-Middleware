/** @file Link one immutable platform binding per executable. */
#ifndef CELLULAR_PORT_H
#define CELLULAR_PORT_H
#include "cellular.h"

/** A write accepts the entire borrowed segment or nothing. */
typedef enum
{
    AT_TRANSPORT_OK, AT_TRANSPORT_BUSY, AT_TRANSPORT_ERROR
} AtTransportStatus_t;

/** Nonblocking UART, read returns bytes copied, write tags each segment by batch. */
typedef struct
{
    AtTransportStatus_t (*write)(const uint8_t *data, uint16_t length, uint32_t batch);
    uint16_t (*read)(uint8_t *dst, uint16_t capacity);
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
/** Execute one bounded iteration from the sole communication task. */
void cellular_process(void);
#endif
