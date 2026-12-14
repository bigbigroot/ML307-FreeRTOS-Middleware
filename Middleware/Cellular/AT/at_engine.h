/**
 * @file at_engine.h
 * @brief Task-owned AT parser, transaction and frozen URC registry.
 */

#ifndef AT_ENGINE_H
#define AT_ENGINE_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <stdbool.h>
#include <stdint.h>

#ifndef CFG_CELLULAR_AT_LINE_BYTES
#define CFG_CELLULAR_AT_LINE_BYTES 256U
#endif

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Component owns this intrusive node, prefix and context for the service lifetime. */
typedef struct AtUrcNode
{
    const char *prefix;
    void (*handler)(const uint8_t *data, uint16_t length, void *context);
    void *context;
    struct AtUrcNode *next;
} AtUrcNode_t;

#ifndef CFG_CELLULAR_AT_CMD_BYTES
#define CFG_CELLULAR_AT_CMD_BYTES 256U
#endif

/** Match one complete borrowed line using adapter-owned context. */
typedef bool (*AtMatch_t)(const char *line, void *context);

/** Static command template with optional mandatory info and asynchronous matchers. */
typedef struct
{
    const char *format;
    uint32_t response_ms, async_ms;
    AtMatch_t info, async;
} AtDescriptor_t;

/** Result delivered exactly once by at_poll. */
typedef enum
{
    AT_IDLE,
    AT_WAITING,
    AT_SUCCESS,
    AT_FAILURE,
    AT_TIMEOUT,
    AT_FAULT
} AtResult_t;

/** Zero-initialize once. Only the communication task may mutate this instance. */
typedef struct AtEngine
{
    AtUrcNode_t *nodes;
    bool frozen, dispatching, cr, discard, damaged;
    /** Optional comma-delimited header detector and streaming body consumer. */
    bool (*begin_body)(const char *header, void *owner);
    void (*body_byte)(uint8_t byte, void *owner);
    void *owner;
    /** Optional adapter decoder for a matched extended error, scoped to one transaction. */
    int32_t (*error_code)(const char *line);
    int32_t raw_error;
    bool streaming;
    uint16_t used;
    char line[CFG_CELLULAR_AT_LINE_BYTES];
    uint32_t unknown;
    const AtDescriptor_t *descriptor;
    void *context;
    uint32_t since;
    uint16_t deadline_bytes; /**< Unread part of the fixed RX snapshot at expiry. */
    bool await_prompt, prompt_space;
    bool sent, info_seen, ok, async_seen, timing_async;
    AtResult_t result;
    char command[CFG_CELLULAR_AT_CMD_BYTES];
} AtEngine_t;

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Link node into at. @return False for invalid, duplicate or frozen registration. */
bool at_register(AtEngine_t *at, AtUrcNode_t *node);

/** Seal at for the service lifetime. */
void at_freeze(AtEngine_t *at);

/** Consume length borrowed bytes from data into at. */
void at_feed(AtEngine_t *at, const uint8_t *data, uint16_t length);

/** Format count borrowed args (%s only) into at at time now. Borrow descriptor d and
 * context until completion. @return False for overlap, recursion or invalid input. */
bool at_begin(AtEngine_t *at, const AtDescriptor_t *d, void *context, uint32_t now,
              const char *const *args, unsigned count);

/** Mark at's entire command accepted by the transport. */
void at_sent(AtEngine_t *at);

/** Poll at after feeding this round's input at time now. @return Current or terminal result. */
AtResult_t at_poll(AtEngine_t *at, uint32_t now);

/** Clear at's parser and transaction, retaining all registrations. */
void at_reset(AtEngine_t *at);

#endif
