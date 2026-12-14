/**
 * @file ml307_publish.h
 * @brief ML307 data-mode publishing, owned by the communication task.
 */

#ifndef ML307_PUBLISH_H
#define ML307_PUBLISH_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include "at_wire.h"

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Service-owned copy of one admitted publication. Zero id means free. */
typedef struct
{
    uint32_t id;
    uint16_t length;
    uint8_t qos;
    uint8_t bytes[257];
} PublishSlot_t;

/** One active transfer borrowing a stable slot until terminal notification. */
typedef struct
{
    const PublishSlot_t *slot;
    uint16_t offset, mid;
    uint8_t connection;
    bool have_mid;
} Ml307Publish_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Bind tx to slot on connection and topic via at at now. @return Command admission. */
bool ml307_publish_begin(Ml307Publish_t *tx, const PublishSlot_t *slot, uint8_t connection,
                         const char *topic, AtEngine_t *at, uint32_t now);

/** Write a segment of tx through idle wire and uart using at storage at now.
 * @return Accepted byte count, zero for busy, negative for transport error. */
int ml307_publish_send(Ml307Publish_t *tx, AtEngine_t *at, AtWire_t *wire,
                       const AtTransport_t *uart, uint32_t now);

#endif
