/**
 * @file ml307_rx.h
 * @brief ML307 direct HEX receive stream.
 */

#ifndef ML307_RX_H
#define ML307_RX_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <stdint.h>
#include <stdbool.h>
#define ML307_PUBLISH "+MQTTURC: \"publish\","

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Worker-owned payload and decoder state. Topic is borrowed from the service. */
typedef struct
{
    const char *topic;
    uint8_t bytes[257];
    uint16_t used, total, mid, limit;
    int connection;
    bool invalid, half, ambiguous;
} Ml307Rx_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Inspect comma-terminated header for receiver owner. @return True to stream the body. */
bool ml307_rx_begin(const char *header, void *owner);

/** Decode one HEX byte into receiver owner. */
void ml307_rx_byte(uint8_t byte, void *owner);

/** Finish a line in rx on connection. @return True for one complete message. */
bool ml307_rx_end(Ml307Rx_t *rx, uint8_t connection);

#endif
