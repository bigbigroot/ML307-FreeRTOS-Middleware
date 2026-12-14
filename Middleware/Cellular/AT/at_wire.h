/**
 * @file at_wire.h
 * @brief Transport ownership and recovery for the single AT worker.
 */

#ifndef AT_WIRE_H
#define AT_WIRE_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include "cellular_port.h"

#ifndef CFG_CELLULAR_ABORT_MS
#define CFG_CELLULAR_ABORT_MS 100U
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Only the communication task changes the transport ownership flags. */
typedef struct
{
    uint32_t batch, abort_since, errors, retry_since;
    CellularError_t fault;
    bool pending, aborting, isolated, recovering, probing, reset_due, reset_used;
} AtWire_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Submit length bytes of data borrowed until completion through uart, tracked by w.
 * @return Whole-segment admission status. */
AtTransportStatus_t wire_write(AtWire_t *w, const AtTransport_t *uart, const uint8_t *data,
                               uint16_t length);

/** Check w against uart completion evidence. @return True when no source is borrowed. */
bool wire_idle(AtWire_t *w, const AtTransport_t *uart);

/** Stop w's current transfer via uart at time now. @return OK when safe, BUSY during
 * abort, ERROR on isolation. */
AtTransportStatus_t wire_abort(AtWire_t *w, const AtTransport_t *uart, uint32_t now);

#endif
