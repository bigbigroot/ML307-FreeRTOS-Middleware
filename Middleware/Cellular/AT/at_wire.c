/**
 * @file at_wire.c
 * @brief Batch-specific driver ownership, bounded cancellation and isolation.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_wire.h"

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Submit data of length bytes to uart if w is free. @return Admission status. */
AtTransportStatus_t wire_write(AtWire_t *w, const AtTransport_t *uart, const uint8_t *data,
                               uint16_t length)
{
    if (w->pending)
    {
        return AT_TRANSPORT_BUSY;
    }
    if (++w->batch == 0)
    {
        ++w->batch;
    }
    AtTransportStatus_t result = uart->write(data, length, w->batch);
    w->pending = result == AT_TRANSPORT_OK;
    return result;
}

/** Check uart for w's current batch. @return True only after proof of release. */
bool wire_idle(AtWire_t *w, const AtTransport_t *uart)
{
    if (w->pending && uart->tx_done(w->batch))
    {
        w->pending = w->aborting = w->isolated = false;
    }
    return !w->pending;
}

/** Bound w's cancellation via uart at now. @return Ownership result per at_wire.h. */
AtTransportStatus_t wire_abort(AtWire_t *w, const AtTransport_t *uart, uint32_t now)
{
    if (wire_idle(w, uart))
    {
        return AT_TRANSPORT_OK;
    }
    if (w->isolated)
    {
        return AT_TRANSPORT_ERROR;
    }
    if (!w->aborting)
    {
        AtTransportStatus_t result = uart->abort_tx(w->batch);
        if (result == AT_TRANSPORT_OK)
        {
            w->pending = false;
            return result;
        }
        w->aborting = result == AT_TRANSPORT_BUSY;
        w->abort_since = now;
    }
    if (w->aborting && now - w->abort_since < CFG_CELLULAR_ABORT_MS)
    {
        return AT_TRANSPORT_BUSY;
    }
    w->aborting = false;
    w->isolated = w->pending = uart->rebuild() != AT_TRANSPORT_OK;
    return w->isolated ? AT_TRANSPORT_ERROR : AT_TRANSPORT_OK;
}
