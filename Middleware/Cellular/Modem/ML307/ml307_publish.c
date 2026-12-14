/**
 * @file ml307_publish.c
 * @brief R4 §3.5 publish construction and response correlation.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_publish.h"
#include "ml307_session.h"
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Parse one matching +MQTTPUB line into publish context. @return Valid information. */
static bool publish_info(const char *line, void *context)
{
    Ml307Publish_t *tx = context;
    if (tx->offset != tx->slot->length || tx->have_mid || strncmp(line, "+MQTTPUB: ", 10))
    {
        return false;
    }
    line += 10;
    if (ml307_field(&line, ',') != tx->connection)
    {
        return false;
    }
    int mid = ml307_field(&line, ',');
    if (mid < 0 || ml307_field(&line, 0) <= 0)
    {
        return false;
    }
    tx->mid = (uint16_t)mid;
    tx->have_mid = true;
    return true;
}

/** Match PUBACK line against active publish context. @return True for this acknowledgement. */
static bool puback(const char *line, void *context)
{
    Ml307Publish_t *tx = context;
    const char prefix[] = "+MQTTURC: \"puback\",";
    if (!tx->have_mid || strncmp(line, prefix, sizeof prefix - 1))
    {
        return false;
    }
    line += sizeof prefix - 1;
    if (ml307_field(&line, ',') != tx->connection || ml307_field(&line, ',') != tx->mid)
    {
        return false;
    }
    int dup = ml307_field(&line, 0);
    return dup == 0 || dup == 1;
}

/** Build a non-retained data-mode command for tx. @return True if at admitted slot. */
bool ml307_publish_begin(Ml307Publish_t *tx, const PublishSlot_t *slot, uint8_t connection,
                         const char *topic, AtEngine_t *at, uint32_t now)
{
    /** Initial PC fixture uses the number of HEX characters for msg_len. */
    static const AtDescriptor_t command[] = {
        {"AT+MQTTPUB=%s,\"%s\",%s,0,0,%s", 5000, 0, publish_info, NULL},
        {"AT+MQTTPUB=%s,\"%s\",%s,0,0,%s", 5000, 20000, publish_info, puback}};
    char index[] = {(char)('0' + connection), 0};
    char length[6];
    snprintf(length, sizeof length, "%u", 2U * slot->length);
    const char *args[] = {index, topic, slot->qos ? "1" : "0", length};
    *tx = (Ml307Publish_t){.slot = slot, .connection = connection};
    if (!at_begin(at, &command[slot->qos], tx, now, args, 4))
    {
        return false;
    }
    at->await_prompt = true;
    return true;
}

/** Reuse the released command buffer for tx's next HEX segment. @return UART byte count or -1. */
int ml307_publish_send(Ml307Publish_t *tx, AtEngine_t *at, AtWire_t *wire,
                       const AtTransport_t *uart, uint32_t now)
{
    _Static_assert(CFG_CELLULAR_AT_CMD_BYTES >= 128, "HEX segment exceeds command storage");
    const char *hex = "0123456789ABCDEF";
    uint16_t n = tx->slot->length - tx->offset;
    if (!n || at->await_prompt || !at->sent || wire->pending)
    {
        return 0;
    }
    n = n > 64 ? 64 : n;
    for (unsigned i = 0; i < n; ++i)
    {
        uint8_t byte = tx->slot->bytes[tx->offset + i];
        at->command[2 * i] = hex[byte >> 4];
        at->command[2 * i + 1] = hex[byte & 15U];
    }
    AtTransportStatus_t status = wire_write(wire, uart, (const uint8_t *)at->command, 2 * n);
    if (status != AT_TRANSPORT_OK)
    {
        return status == AT_TRANSPORT_BUSY ? 0 : -1;
    }
    tx->offset += n;
    at->since = now;
    return 2 * n;
}
