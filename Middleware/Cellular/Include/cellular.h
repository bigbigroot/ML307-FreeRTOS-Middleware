/**
 * @file cellular.h
 * @brief Cellular service API. All calls from task context.
 */

#ifndef CELLULAR_H
#define CELLULAR_H

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include <stdint.h>
#include <stdbool.h>

/* -------------------------------------------------------------------------------------------- */
/*                                            Types                                             */
/* -------------------------------------------------------------------------------------------- */

/** @brief Result codes for service calls and asynchronous operations. */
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

/** @brief Worker state from power-off through connection, recovery, or shutdown. */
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

/** @brief Publish scheduling priority. */
typedef enum
{
    CELL_HIGH,
    CELL_NORMAL,
    CELL_LOW
} CellularPriority_t;

/** @brief Furthest confirmed stage of a publish request. */
typedef enum
{
    CELL_NONE,
    CELL_ACCEPTED,
    CELL_MODEM_ACCEPTED,
    CELL_BROKER_ACKED
} CellularDelivery_t;

/** @brief Broker endpoint, credentials, and MQTT session settings. */
typedef struct
{
    const char *host, *client_id, *username, *password;
    uint16_t port, keep_alive_s;
    bool clean_session, tls_enabled;
} MqttConfig_t;

/** @brief Last known registration and packet-data readiness. */
typedef enum
{
    CELL_NETWORK_UNKNOWN,
    CELL_NETWORK_REGISTERED,
    CELL_NETWORK_DATA_READY
} CellularNetworkStatus_t;

/** @brief Snapshot of the worker state, network status, and most recent error. */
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

/** @brief Service counters, peak usage, and worker progress. */
typedef struct
{
    uint32_t uart_rx_bytes, uart_tx_bytes, rx_overflow_count, rx_peak_usage;
    uint32_t at_timeout_count, at_error_count, unknown_urc_count;
    uint32_t mqtt_reconnect_count, publish_fail_count, tx_pool_peak_usage;
    uint32_t modem_reset_count;
    uint32_t worker_iterations, last_progress_tick;
} CellularStatistics_t;

/** @brief Event kinds delivered to the application callback. */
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

/** @brief Event details whose populated fields depend on the event kind. */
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

/**
 * @brief Receive a service event from the communication task.
 *
 * @param event Borrowed event. Copy any topic or payload needed after the callback returns.
 * @param context Caller-owned pointer supplied to cellular_init().
 */
typedef void (*CellularEventCallback_t)(const CellularEvent_t *event, void *context);

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/**
 * @brief Initialize the service and copy the MQTT configuration and topics.
 *
 * @param cfg Broker and session settings. The service copies the struct and its strings.
 * @param rx_topic Device topic to subscribe to. Copied during initialization.
 * @param tx_topic Device topic accepted by cellular_publish(). Copied during initialization.
 * @param cb Event callback retained across stop and restart.
 * @param context Pointer passed to cb. The caller keeps it valid for the service lifetime.
 * @return CELLULAR_OK, CELLULAR_ERR_INVALID_PARAM, or CELLULAR_ERR_BUSY if initialized.
 */
CellularError_t cellular_init(const MqttConfig_t *cfg, const char *rx_topic, const char *tx_topic,
                              CellularEventCallback_t cb, void *context);

/**
 * @brief Request startup.
 *
 * @param request_id Nonzero ID used in CELLULAR_EVT_INIT_DONE.
 * @return CELLULAR_OK on admission or a synchronous rejection code.
 */
CellularError_t cellular_start(uint32_t request_id);

/**
 * @brief Request shutdown.
 *
 * @param request_id Nonzero ID used in CELLULAR_EVT_STOPPED. Use an ID distinct from active
 * requests.
 * @return CELLULAR_OK on admission or a synchronous rejection code.
 */
CellularError_t cellular_stop(uint32_t request_id);

/**
 * @brief Copy the current service status.
 *
 * @param[out] out Caller-owned destination for the status snapshot.
 * @return CELLULAR_OK, CELLULAR_ERR_NOT_INITIALIZED, or CELLULAR_ERR_INVALID_PARAM.
 */
CellularError_t cellular_get_status(CellularStatus_t *out);

/**
 * @brief Copy the current counters and worker progress.
 *
 * @param[out] out Caller-owned destination for the statistics snapshot.
 * @return CELLULAR_OK, CELLULAR_ERR_NOT_INITIALIZED, or CELLULAR_ERR_INVALID_PARAM.
 */
CellularError_t cellular_get_statistics(CellularStatistics_t *out);

/**
 * @brief Queue a publish request. The caller may reuse the inputs after return.
 *
 * @param topic Topic matching the configured transmit topic.
 * @param payload Binary data copied into the publish pool.
 * @param length Payload size in bytes, from 1 to 257.
 * @param qos MQTT quality of service, 0 or 1.
 * @param priority Scheduling priority for the queued request.
 * @param request_id Nonzero ID used in CELLULAR_EVT_PUBLISH_DONE.
 * @return CELLULAR_OK on admission, with one completion event. Rejections return an error
 *         synchronously and produce no completion event.
 */
CellularError_t cellular_publish(const char *topic, const uint8_t *payload, uint16_t length,
                                 uint8_t qos, CellularPriority_t priority, uint32_t request_id);

/**
 * @brief Request cancellation of a queued publish.
 *
 * @param request_id Nonzero ID of the publish to cancel.
 * @return CELLULAR_OK if accepted for asynchronous completion with CELLULAR_ERR_CANCELLED.
 *         CELLULAR_ERR_BUSY indicates an active or already cancelling request.
 *         CELLULAR_ERR_NOT_FOUND indicates an unknown or finished request.
 *         An uninitialized service or zero ID returns the corresponding error.
 */
CellularError_t cellular_cancel(uint32_t request_id);

#endif
