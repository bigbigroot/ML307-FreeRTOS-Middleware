/**
 * @file ml307_session.h
 * @brief Verified ML307 MQTT setup and single-topic subscription.
 */

#ifndef ML307_SESSION_H
#define ML307_SESSION_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include "cellular.h"

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** Worker-owned attempt, bound to one connection index until invalidation. */
typedef struct
{
    uint8_t connection, step;
    uint16_t mid;
    bool have_mid, connected, subscribed;
    int32_t reason;
} Ml307Session_t;

/** Independent notification classes after active transaction matching. */
typedef enum
{
    ML307_NOTICE_UNKNOWN,
    ML307_NOTICE_HANDLED,
    ML307_NOTICE_MESSAGE,
    ML307_NOTICE_DROP,
    ML307_NOTICE_DISCONNECT
} Ml307Notice_t;

/** MQTT registration prefix for the worker's single dispatch node. */
#define ML307_MQTT_PREFIX "+MQTTURC:"

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Classify borrowed line and save disconnect cause in session if active.
 * @return Notification class after considering an early connection grant. */
Ml307Notice_t ml307_notice(Ml307Session_t *session, const char *line, bool early_grant);

/** Check cfg against modem and command storage limits. @return True if representable. */
bool ml307_config_fits(const MqttConfig_t *cfg);

/** Configure session on idle at using borrowed cfg and topic at now.
 * @return False when formatting would truncate a command. */
bool ml307_session_schedule(Ml307Session_t *session, AtEngine_t *at, const MqttConfig_t *cfg,
                            const char *topic, uint32_t now);

/** Advance session from result, publishing locked status at now. @return Diagnostic or OK. */
CellularError_t ml307_session_result(Ml307Session_t *session, AtResult_t result,
                                     CellularStatus_t *status, uint32_t now);

/** Match decimal field of line terminated by delimiter. @return 0..65535 or -1. */
int ml307_field(const char **line, char delimiter);
#ifndef CFG_CELLULAR_STOP_MS
#define CFG_CELLULAR_STOP_MS 1000U
#endif

/** Request disconnect of session via at at now. @return Command admitted. */
bool ml307_disconnect(Ml307Session_t *session, AtEngine_t *at, uint32_t now);

#endif
