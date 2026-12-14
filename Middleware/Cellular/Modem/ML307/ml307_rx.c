/**
 * @file ml307_rx.c
 * @brief ML307 direct notification decoder. Lengths count decoded bytes pending board capture.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_rx.h"
#include "ml307_session.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Check header fields in owner before streaming. @return True at the payload delimiter. */
bool ml307_rx_begin(const char *header, void *owner)
{
    Ml307Rx_t *rx = owner;
    if (strncmp(header, ML307_PUBLISH, sizeof ML307_PUBLISH - 1))
    {
        return false;
    }
    const char *p = header + sizeof ML307_PUBLISH - 1;
    int connection = ml307_field(&p, ',');
    int mid = ml307_field(&p, ',');
    if (connection < 0 || mid < 0 || *p++ != '"')
    {
        return false;
    }
    const char *end = strchr(p, '"');
    if (!end || end[1] != ',')
    {
        return false;
    }
    bool match = (size_t)(end - p) == strlen(rx->topic) && !memcmp(rx->topic, p, end - p);
    p = end + 2;
    int total = ml307_field(&p, ',');
    int size = ml307_field(&p, ',');
    if (size < 0)
    {
        return false;
    }
    /* There is no wire offset. After interleaving, resume only at a standalone message. */
    if (size == total)
    {
        rx->used = 0;
        rx->ambiguous = false;
    }
    rx->ambiguous = rx->ambiguous || (size != total && mid == 0);
    rx->invalid =
        rx->ambiguous || !match || total <= 0 || total > (int)sizeof rx->bytes || !size ||
        size > total - rx->used ||
        (rx->used && (rx->connection != connection || rx->mid != mid || rx->total != total));
    rx->mid = (uint16_t)mid;
    rx->limit = (uint16_t)(rx->used + size);
    rx->connection = connection;
    rx->total = (uint16_t)total;
    rx->half = false;
    return true;
}

/** Consume byte for owner. Invalid data drains without writing through the next CRLF. */
void ml307_rx_byte(uint8_t byte, void *owner)
{
    Ml307Rx_t *rx = owner;
    if (rx->invalid || rx->used >= rx->limit)
    {
        rx->invalid = true;
        return;
    }
    unsigned digit = byte | 32U;
    if (byte >= '0' && byte <= '9')
    {
        digit = byte - '0';
    }
    else if (digit >= 'a' && digit <= 'f')
    {
        digit = digit - 'a' + 10;
    }
    else
    {
        rx->invalid = true;
        return;
    }
    if (rx->half)
    {
        rx->bytes[rx->used++] |= digit;
    }
    else
    {
        rx->bytes[rx->used] = (uint8_t)(digit << 4);
    }
    rx->half = !rx->half;
}

/** Validate rx on the active connection. @return True for a complete payload. */
bool ml307_rx_end(Ml307Rx_t *rx, uint8_t connection)
{
    if (rx->invalid || rx->half || rx->used != rx->limit || rx->connection != connection)
    {
        rx->ambiguous = rx->ambiguous || rx->limit != rx->total || rx->used != 0;
        rx->invalid = true;
        rx->used = 0;
        return false;
    }
    if (rx->used != rx->total)
    {
        return false;
    }
    rx->used = 0;
    return true;
}
