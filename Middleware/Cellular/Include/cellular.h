/** @file Cellular service API. All calls from task context. */
#ifndef CELLULAR_H
#define CELLULAR_H
#include <stdint.h>
#include <stdbool.h>

/** Service contract for CellularError_t. */
typedef enum
{
    CELLULAR_OK = 0,
    CELLULAR_ERR_INVALID_PARAM,
    CELLULAR_ERR_NOT_INITIALIZED,
    CELLULAR_ERR_BUSY,
    CELLULAR_ERR_NO_RESOURCE,
    CELLULAR_ERR_OFFLINE,
    CELLULAR_ERR_UART,
    CELLULAR_ERR_RX_OVERFLOW,
    CELLULAR_ERR_AT_TIMEOUT,
    CELLULAR_ERR_AT_RESPONSE,
    CELLULAR_ERR_SIM,
    CELLULAR_ERR_NETWORK,
    CELLULAR_ERR_MQTT_CONNECT,
    CELLULAR_ERR_MQTT_AUTH,
    CELLULAR_ERR_MQTT_SUBSCRIBE,
    CELLULAR_ERR_MQTT_PUBLISH,
    CELLULAR_ERR_DELIVERY_UNKNOWN,
    CELLULAR_ERR_CANCELLED,
    CELLULAR_ERR_NOT_FOUND,
    CELLULAR_ERR_TLS
} CellularError_t;

/** Service contract for CellularState_t. */
typedef enum
{
    CELL_OFF,
    CELL_BOOT,
    CELL_SIM,
    CELL_REGISTER,
    CELL_DATA_READY,
    CELL_CONNECT,
    CELL_SUBSCRIBE,
    CELL_ONLINE,
    CELL_BACKOFF,
    CELL_STOPPING
} CellularState_t;

/** Service contract for CellularPriority_t. */
typedef enum
{
    CELL_HIGH,
    CELL_NORMAL,
    CELL_LOW
} CellularPriority_t;

/** Service contract for CellularDelivery_t. */
typedef enum
{
    CELL_NONE,
    CELL_ACCEPTED,
    CELL_MODEM_ACCEPTED,
    CELL_BROKER_ACKED
} CellularDelivery_t;

/** Service contract for MqttConfig_t. */
typedef struct
{
    const char *host, *client_id, *username, *password;
    uint16_t port, keep_alive_s;
    bool clean_session, tls_enabled;
} MqttConfig_t;


/** Service contract for CellularNetworkStatus_t. */
typedef enum
{
    CELL_NETWORK_UNKNOWN,
    CELL_NETWORK_REGISTERED,
    CELL_NETWORK_DATA_READY
} CellularNetworkStatus_t;


/** Service contract for CellularStatus_t. */
typedef struct
{
    CellularState_t state;
    CellularError_t last_error;
    CellularState_t error_state;
    int32_t raw_error;
    CellularNetworkStatus_t network_status;
    uint8_t signal_quality;
    uint32_t reconnect_count, modem_reset_count, last_online_tick;
} CellularStatus_t;

/** Service contract for CellularStatistics_t. */
typedef struct
{
    uint32_t uart_rx_bytes, uart_tx_bytes, rx_overflow_count, rx_peak_usage;
    uint32_t at_timeout_count, at_error_count, unknown_urc_count;
    uint32_t mqtt_reconnect_count, publish_fail_count, tx_pool_peak_usage;
    uint32_t modem_reset_count;
    uint32_t worker_iterations, last_progress_tick;
} CellularStatistics_t;

/** Service contract for CellularEventType_t. */
typedef enum
{
    CELLULAR_EVT_INIT_DONE,
    CELLULAR_EVT_ONLINE,
    CELLULAR_EVT_OFFLINE,
    CELLULAR_EVT_MESSAGE,
    CELLULAR_EVT_PUBLISH_DONE,
    CELLULAR_EVT_MODEM_RESET,
    CELLULAR_EVT_ERROR,
    CELLULAR_EVT_STOPPED
} CellularEventType_t;

/** Service contract for CellularEvent_t. */
typedef struct
{
    CellularEventType_t type;
    uint32_t request_id;
    CellularError_t result;
    int32_t raw_error;
    CellularDelivery_t stage;
    CellularError_t cause;
    CellularState_t error_state;
    const char *topic;
    const uint8_t *payload;
    uint16_t length;
} CellularEvent_t;

/** Receives borrowed event data and the caller-owned context. */
typedef void (*CellularEventCallback_t)(const CellularEvent_t *event,
                                        void *context);
/** Copy cfg and rx_topic/tx_topic once. The caller keeps cb and context
 * valid for the service lifetime, including across every stop and restart.
 * @return OK, INVALID_PARAM for invalid configuration, or BUSY if initialized. */
CellularError_t cellular_init(const MqttConfig_t *cfg, const char *rx_topic,
                              const char *tx_topic, CellularEventCallback_t cb, void *context);
/** Request startup with nonzero request_id. @return OK if accepted, else rejection reason. */
CellularError_t cellular_start(uint32_t request_id);
/** Request shutdown with unique request_id. @return OK if accepted, else rejection reason. */
CellularError_t cellular_stop(uint32_t request_id);
/** Copy current status to out. @return OK or argument/initialization error. */
CellularError_t cellular_get_status(CellularStatus_t *out);
/** Copy cumulative counters to out. @return OK or argument/initialization error. */
CellularError_t cellular_get_statistics(CellularStatistics_t *out);
/** Submit length bytes of payload on configured topic at qos 0/1 and priority.
 * Inputs may be reused on return. @return OK promises a unique PUBLISH_DONE for
 * request_id. A synchronous error never generates a completion. */
CellularError_t cellular_publish(const char *topic, const uint8_t *payload, uint16_t length,
                                 uint8_t qos, CellularPriority_t priority, uint32_t request_id);
/** Cancel queued request_id. @return OK promises asynchronous CANCELLED, BUSY for
 * an active or already cancelling request, NOT_FOUND for an unknown or finished id. */
CellularError_t cellular_cancel(uint32_t request_id);
#endif
