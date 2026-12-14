/**
 * @file ml307_network.c
 * @brief ML307 boot through a usable IPv4 data context (R5 §§3,6–8,10).
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "ml307_network.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Save a bounded identity line in net context. @return True if line is relevant. */
static bool identity(const char *line, void *context)
{
    Ml307Network_t *net = context;
    size_t n = strlen(line);
    if (*line == '+')
    {
        return false;
    }
    if (net->step == NET_MODEL && strstr(line, "ML307") && n < sizeof net->model)
    {
        memcpy(net->model, line, n + 1);
        return true;
    }
    if (net->step == NET_VERSION && n < sizeof net->version)
    {
        memcpy(net->version, line, n + 1);
        return true;
    }
    if (net->step == NET_SERIAL && n == 15 && strspn(line, "0123456789") == n)
    {
        memcpy(net->imei, line, n + 1);
        return true;
    }
    return false;
}

/** Read unsigned field at cursor bounded by max. @return Value or -1 if invalid. */
static int number(const char **cursor, int max)
{
    const char *p = *cursor;
    if (*p < '0' || *p > '9')
    {
        return -1;
    }
    int value = 0;
    do
    {
        value = value * 10 + *p++ - '0';
        if (value > max)
        {
            return -1;
        }
    } while (*p >= '0' && *p <= '9');
    *cursor = p;
    return value;
}

/** Normalize SIM state or numeric CME text. @return R5 cause or -1 for unknown. */
static int sim_reason(const char *text)
{
    if (!strcmp(text, "SIM not inserted"))
    {
        return 10;
    }
    if (!strcmp(text, "SIM PIN") || !strcmp(text, "SIM PIN required"))
    {
        return 11;
    }
    if (!strcmp(text, "SIM PUK") || !strcmp(text, "SIM PUK required"))
    {
        return 12;
    }
    int code = number(&text, 65535);
    return *text ? -1 : code;
}

/** Decode a matched failure line. @return Vendor cause, or zero for an unqualified error. */
int32_t ml307_error_code(const char *line)
{
    if (strncmp(line, "+CME ERROR:", 11) && strncmp(line, "+CMS ERROR:", 11))
    {
        return 0;
    }
    line += 11;
    return sim_reason(line + strspn(line, " "));
}

/** Check quoted IPv4 address p. @return True for a complete, assigned address. */
static bool address(const char *p)
{
    if (*p++ != '"')
    {
        return false;
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        int octet = number(&p, 255);
        if (octet < 0 || (!i && (!octet || octet == 127 || octet >= 224)) ||
            *p++ != (i == 3 ? '"' : '.'))
        {
            return false;
        }
    }
    return !*p || *p == ',';
}

/** Check the entire CSQ line. @return True and optionally store signal for valid RSSI/BER. */
bool ml307_csq(const char *line, uint8_t *signal)
{
    if (strncmp(line, "+CSQ: ", 6))
    {
        return false;
    }
    const char *p = line + 6;
    int rssi = number(&p, 99);
    if (rssi < 0 || (rssi > 31 && rssi != 99) || *p++ != ',')
    {
        return false;
    }
    int ber = number(&p, 99);
    if (ber < 0 || (ber > 7 && ber != 99) || *p)
    {
        return false;
    }
    if (signal)
    {
        *signal = (uint8_t)rssi;
    }
    return true;
}

/** Parse a response line into worker context. @return True for an expected info line. */
static bool info(const char *line, void *context)
{
    Ml307Network_t *net = context;
    if (net->step == NET_SIM && !strncmp(line, "+CPIN: ", 7))
    {
        net->valid = !strcmp(line + 7, "READY");
        net->reason = net->valid ? 0 : sim_reason(line + 7);
        return true;
    }
    if (net->step == NET_REGISTRATION && !strncmp(line, "+CEREG: ", 8))
    {
        const char *p = line + 8;
        if (number(&p, 5) < 0 || *p++ != ',')
        {
            return false;
        }
        int stat = number(&p, 5);
        if (stat < 0 || (*p && *p != ','))
        {
            return false;
        }
        net->registered = stat == 1 || stat == 5;
        net->reason = stat;
        if (stat == 3 && line[8] == '3')
        {
            const char *last = strrchr(p, ',');
            if (last)
            {
                ++last;
                int cause = number(&last, 255);
                if (cause >= 0 && !*last)
                {
                    net->reason = cause;
                }
            }
        }
        return true;
    }
    if (net->step == NET_SIGNAL)
    {
        return ml307_csq(line, &net->signal);
    }
    if (net->step != NET_APN && net->step != NET_ACTIVE && net->step != NET_ADDRESS)
    {
        return false;
    }
    const char *prefix = net->step == NET_APN      ? "+CGDCONT: "
                         : net->step == NET_ACTIVE ? "+CGACT: "
                                                   : "+CGPADDR: ";
    size_t n = strlen(prefix);
    if (strncmp(line, prefix, n))
    {
        return false;
    }
    line += n;
    if (strncmp(line, CFG_CELLULAR_CID ",", sizeof CFG_CELLULAR_CID))
    {
        return true;
    }
    line += sizeof CFG_CELLULAR_CID;
    if (net->step == NET_APN)
    {
        const char *expected = "\"IP\",\"" CFG_CELLULAR_APN "\"";
        size_t len = strlen(expected);
        net->valid = !strncmp(line, expected, len) && (!line[len] || line[len] == ',');
    }
    else
    {
        net->valid = net->step == NET_ACTIVE ? !strcmp(line, "1") : address(line);
    }
    return true;
}

/** Static descriptors indexed by the current network step. */
static const AtDescriptor_t commands[] = {
    [NET_ECHO] = {"ATE0", 1000, 0, NULL, NULL},
    [NET_ERRORS] = {"AT+CMEE=2", 1000, 0, NULL, NULL},
    [NET_MODEL] = {"ATI", 1000, 0, identity, NULL},
    [NET_VERSION] = {"AT+CGMR", 1000, 0, identity, NULL},
    [NET_SERIAL] = {"AT+CGSN", 1000, 0, identity, NULL},
    [NET_SIM] = {"AT+CPIN?", 5000, 0, info, NULL},
    [NET_NOTIFY] = {"AT+CEREG=1", 1000, 0, NULL, NULL},
    [NET_REGISTRATION] = {"AT+CEREG?", 2000, 0, info, NULL},
    [NET_SIGNAL] = {"AT+CSQ", 2000, 0, info, NULL},
    [NET_APN] = {"AT+CGDCONT?", 5000, 0, info, NULL},
    [NET_ACTIVE] = {"AT+CGACT?", 5000, 0, info, NULL},
    [NET_ADDRESS] = {"AT+CGPADDR=" CFG_CELLULAR_CID, 5000, 0, info, NULL}};

/** Start net's next eligible command on at at time now. */
void ml307_schedule(Ml307Network_t *net, AtEngine_t *at, uint32_t now)
{
    if (!at->descriptor && net->step > NET_SYNC && net->step < NET_READY &&
        (uint32_t)(now - net->since) >= net->delay)
    {
        net->valid = false;
        net->reason = 0;
        at_begin(at, &commands[net->step], net, now, NULL, 0);
    }
}

/** Advance net on result at now and publish status. @return Diagnostic or OK. */
CellularError_t ml307_result(Ml307Network_t *net, AtResult_t result, uint32_t now,
                             CellularStatus_t *status)
{
    NetworkStep_t step = net->step;
    if (result != AT_SUCCESS || ((step == NET_SIM || step >= NET_APN) && !net->valid) ||
        (step >= NET_REGISTRATION && !net->registered))
    {
        net->since = now;
        net->delay = step == NET_SIM ? 60000U : 2000U;
        if (step >= NET_REGISTRATION)
        {
            net->step = net->registered ? NET_APN : NET_REGISTRATION;
        }
        status->error_state = status->state;
        status->raw_error = net->reason;
        status->last_error = step < NET_SIM    ? CELLULAR_ERR_AT_RESPONSE
                             : step == NET_SIM ? CELLULAR_ERR_SIM
                                               : CELLULAR_ERR_NETWORK;
        return status->last_error;
    }
    net->delay = 0;
    ++net->step;
    status->state = net->step < NET_SIM      ? CELL_BOOT
                    : net->step == NET_SIM   ? CELL_SIM
                    : net->step == NET_READY ? CELL_DATA_READY
                                             : CELL_REGISTER;
    if (step >= NET_REGISTRATION)
    {
        status->network_status =
            net->step == NET_READY ? CELL_NETWORK_DATA_READY : CELL_NETWORK_REGISTERED;
        status->signal_quality = net->signal;
    }
    return CELLULAR_OK;
}
