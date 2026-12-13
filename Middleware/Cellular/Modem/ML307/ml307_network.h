/** @file ML307 initialization, registration and PDP checks. */
#ifndef ML307_NETWORK_H
#define ML307_NETWORK_H
#include "at_engine.h"
#include "cellular.h"

#ifndef CFG_CELLULAR_CID
#define CFG_CELLULAR_CID "1"
#endif
#ifndef CFG_CELLULAR_APN
#define CFG_CELLULAR_APN "cmnet"
#endif

/** One step per command after the initial AT synchronization. */
typedef enum
{
    NET_SYNC, NET_ECHO, NET_ERRORS, NET_MODEL, NET_VERSION, NET_SERIAL, NET_SIM,
    NET_NOTIFY, NET_REGISTRATION, NET_SIGNAL, NET_APN, NET_ACTIVE, NET_ADDRESS, NET_READY
} NetworkStep_t;

/** Worker-owned state, including diagnostics never sent to the logger. */
typedef struct
{
    NetworkStep_t step;
    char model[40], version[64], imei[16];
    bool valid, registered;
    uint8_t signal;
    int32_t reason;
    uint32_t since, delay;
} Ml307Network_t;

/** Capture a CME error from a borrowed line of length bytes for network context. */
void ml307_cme(const uint8_t *line, uint16_t length, void *context);
/** Schedule net's next command on idle at at time now. */
void ml307_schedule(Ml307Network_t *net, AtEngine_t *at, uint32_t now);
/** Apply result for net at time now and update locked status. @return Diagnostic or OK. */
CellularError_t ml307_result(Ml307Network_t *net, AtResult_t result, uint32_t now,
                             CellularStatus_t *status);
#endif
