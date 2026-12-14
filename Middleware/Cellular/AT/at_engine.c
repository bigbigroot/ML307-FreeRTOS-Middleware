/**
 * @file at_engine.c
 * @brief Incremental CRLF framing and line dispatch.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Match at's complete line. @return True for a recognized transaction line. */
static bool response(AtEngine_t *at)
{
    const AtDescriptor_t *d = at->descriptor;
    if (!d || !at->sent || at->result != AT_WAITING)
    {
        return false;
    }
    const char *line = at->line;
    if (!strcmp(line, "ERROR") || !strncmp(line, "+CME ERROR:", 11) ||
        !strncmp(line, "+CMS ERROR:", 11))
    {
        if (at->error_code)
        {
            at->raw_error = at->error_code(line);
        }
        at->result = AT_FAILURE;
        return true;
    }
    bool known = false;
    if (!strcmp(line, "OK"))
    {
        at->ok = !d->info || at->info_seen;
        known = true;
    }
    else if (!at->ok && d->info && d->info(line, at->context))
    {
        known = at->info_seen = true;
    }
    else if (d->async && !at->async_seen && d->async(line, at->context))
    {
        known = at->async_seen = true;
    }
    if (at->ok && (!d->async || at->async_seen))
    {
        at->result = AT_SUCCESS;
    }
    return known;
}

/** Deliver at's complete line to at most one matching component. */
static void dispatch(AtEngine_t *at)
{
    bool known = response(at);
    for (AtUrcNode_t *it = at->nodes; it; it = it->next)
    {
        size_t n = strlen(it->prefix);
        if (n <= at->used && !memcmp(it->prefix, at->line, n) &&
            (it->prefix[n - 1] == ':' || strchr(": ,", at->line[n])))
        {
            it->handler((const uint8_t *)at->line, at->used, it->context);
            return;
        }
    }
    if (!known && at->line[0] == '+')
    {
        ++at->unknown;
    }
}

/** Frame length bytes of data in at. Drain invalid lines through the next CRLF. */
void at_feed(AtEngine_t *at, const uint8_t *data, uint16_t length)
{
    if (at->dispatching)
    {
        return;
    }
    at->dispatching = true;
    while (length--)
    {
        uint8_t ch = *data++;
        if (at->prompt_space)
        {
            at->prompt_space = false;
            if (ch == ' ')
            {
                continue;
            }
        }
        if (at->await_prompt && at->sent && !at->used && !at->cr && ch == '>')
        {
            at->await_prompt = false;
            at->prompt_space = true;
            continue;
        }
        if (at->cr && ch == '\n')
        {
            if (!at->discard && at->used)
            {
                at->line[at->used] = 0;
                dispatch(at);
            }
            at->streaming = false;
            at->discard = false;
            at->used = 0;
        }
        else if (at->streaming && !at->cr && ch != '\r' && ch != '\n' && ch)
        {
            at->body_byte(ch, at->owner);
        }
        else if (at->cr || ch == '\n' || !ch || (ch != '\r' && at->used >= sizeof at->line - 1))
        {
            at->damaged = at->discard = true;
            break;
        }
        else if (ch != '\r' && !at->discard)
        {
            at->line[at->used++] = (char)ch;
            if (ch == ',' && at->begin_body)
            {
                at->line[at->used] = 0;
                at->streaming = at->begin_body(at->line, at->owner);
            }
        }
        at->cr = ch == '\r';
    }
    at->dispatching = false;
}

/** Format d with count args. @return True if at now borrows context and d from now. */
bool at_begin(AtEngine_t *at, const AtDescriptor_t *d, void *context, uint32_t now,
              const char *const *args, unsigned count)
{
    if (at->descriptor || at->dispatching || !d || !d->format || !*d->format ||
        strpbrk(d->format, "\r\n") || !d->response_ms || (d->async && !d->async_ms))
    {
        return false;
    }
    size_t used = 0;
    for (const char *p = d->format; *p; ++p)
    {
        const char *part = p;
        size_t n = 1;
        if (*p == '%')
        {
            if (*++p != 's' || !count || !args || !*args || strpbrk(*args, "\"\r\n"))
            {
                return false;
            }
            part = *args++;
            --count;
            n = strlen(part);
        }
        if (n > sizeof at->command - 2 - used)
        {
            return false;
        }
        memcpy(at->command + used, part, n);
        used += n;
    }
    if (count)
    {
        return false;
    }
    at->command[used++] = '\r';
    at->command[used] = 0;
    at->descriptor = d;
    at->context = context;
    at->since = now;
    at->deadline_bytes = 0;
    at->raw_error = 0;
    at->result = AT_WAITING;
    at->await_prompt = at->prompt_space = false;
    at->sent = at->info_seen = at->ok = at->async_seen = at->timing_async = false;
    return true;
}

/** Enable response matching for at after write acceptance. */
void at_sent(AtEngine_t *at)
{
    at->sent = true;
}

/** Poll at after RX at time now. @return One terminal result or idle/waiting. */
AtResult_t at_poll(AtEngine_t *at, uint32_t now)
{
    const AtDescriptor_t *d = at->descriptor;
    if (!d || at->dispatching)
    {
        return d ? AT_WAITING : AT_IDLE;
    }
    if (at->result == AT_WAITING)
    {
        if (at->ok && !at->timing_async)
        {
            at->timing_async = true;
            at->since = now;
        }
        if ((uint32_t)(now - at->since) < (at->ok ? d->async_ms : d->response_ms))
        {
            return AT_WAITING;
        }
        at->result = AT_TIMEOUT;
    }
    at->descriptor = NULL;
    return at->result;
}

/** Discard at's unfinished line and command without modifying the TX buffer. */
void at_reset(AtEngine_t *at)
{
    at->descriptor = NULL;
    at->deadline_bytes = 0;
    at->used = 0;
    at->await_prompt = at->prompt_space = false;
    at->streaming = false;
    at->damaged = at->cr = at->discard = at->sent = false;
}
