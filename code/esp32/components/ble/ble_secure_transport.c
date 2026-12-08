/*
 * NimBLE peripheral transport of the shared secure channel (task 18,
 * step A: started with the commissioned PSK, connection events for the
 * application, sending from other tasks through the NimBLE event queue,
 * final close at the end of the day, own BLE address in the log).
 *
 * All connection and session state is owned by the NimBLE host task
 * (GAP/GATT callbacks and queued request events). Other tasks only read
 * the flags behind state_lock and hand over send and close requests.
 * The NimBLE host task priority is fixed by ESP-IDF
 * (configMAX_PRIORITIES - 4, i.e. 21), which deviates from "medium" in
 * Design Document, Chapter 2, Section 2.3, Table 2 (see README).
 *
 * The PSK, session keys and plaintexts are never logged and are erased
 * with mbedtls_platform_zeroize() (Design Document, Chapter 6, Section 6.2,
 * Requirements 4.4 and 4.7).
 */
#include "ble_secure_transport.h"

#include <stdbool.h>
#include <string.h>

#include "app_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include "host/ble_att.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nimble/nimble_npl.h"
#include "os/os_mbuf.h"

#include "ble_wire.h"

#define REASSEMBLY_TIMEOUT_US INT64_C(5000000)
#define HANDSHAKE_TIMEOUT_US INT64_C(15000000)
#define MAX_FRAGMENT_COUNT MEDDISP_BLE_MAX_REASSEMBLED_MESSAGE
/* Poll interval while ble_secure_transport_close() waits for the link. */
#define CLOSE_POLL_MS 10U
/* Length of a Bluetooth device address. */
#define BLE_ADDRESS_SIZE 6U

/* Work handed from another task to the NimBLE host task. */
typedef enum
{
    TRANSPORT_REQUEST_SEND = 1,
    TRANSPORT_REQUEST_CLOSE = 2,
    TRANSPORT_REQUEST_DISCONNECT = 3
} transport_request_kind_t;

typedef struct
{
    transport_request_kind_t kind;
    secure_channel_message_type_t message_type;
    uint8_t payload[BLE_SECURE_TRANSPORT_MAX_TASK_PAYLOAD];
    size_t payload_size;
    uint32_t id;
} transport_request_t;

static const char *TAG = "ble_secure";
/*
 * UUIDs of ble_wire.h (MEDDISP_BLE_SERVICE_UUID "7e400001-b5a3-f393-e0a9-
 * e50e24dcca9e" and MEDDISP_BLE_MESSAGE_UUID "7e400002-..."), written
 * byte by byte in NimBLE order (least significant byte first). The Raspberry
 * Pi compares the BlueZ UUID strings with ble_wire.h, so both must match.
 */
static const ble_uuid128_t service_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x7e);
/*
 * Non-const copy of the service UUID for the advertising data: NimBLE's
 * ble_hs_adv_fields takes a non-const pointer, and casting const away
 * would violate MISRA C:2012 Rule 11.8. Never written.
 */
static ble_uuid128_t advertised_service_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x7e);
static const ble_uuid128_t message_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x7e);

static secure_channel_t secure_channel;
static uint8_t commissioned_psk[SECURE_CHANNEL_PSK_SIZE];
static uint8_t receive_message[MEDDISP_BLE_MAX_REASSEMBLED_MESSAGE];
static uint8_t protected_message[SECURE_CHANNEL_MAX_MESSAGE_SIZE + SECURE_CHANNEL_OVERHEAD];
static uint8_t plaintext[SECURE_CHANNEL_MAX_MESSAGE_SIZE];
static uint8_t fragment_buffer[MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD +
                               MEDDISP_BLE_FRAGMENT_HEADER_SIZE];
static ble_secure_message_callback_t message_callback;
static ble_secure_event_callback_t event_callback;
static void *message_context;
static uint16_t message_value_handle;
static uint16_t active_connection = BLE_HS_CONN_HANDLE_NONE;
static uint8_t own_address_type;
static uint16_t next_message_id;
static uint16_t expected_fragment_index;
static uint16_t active_fragment_count;
static uint16_t active_message_id;
static size_t receive_message_size;
static int64_t last_fragment_time_us;
static esp_timer_handle_t reassembly_timer;
static uint16_t transmit_fragment_count;
static uint16_t transmit_fragment_index;
static uint16_t transmit_message_id;
static size_t transmit_message_size;
static size_t transmit_offset;
static bool reassembly_active;
static bool transmit_pending;
/*
 * NimBLE reports BLE_GAP_EVENT_NOTIFY_TX synchronously from inside
 * ble_gatts_notify_custom(). While a notification is being queued, the
 * event is only noted here and the next fragment is sent after the call
 * returned (no recursion into send_next_notification()).
 */
static bool notify_in_progress;
static bool notify_tx_deferred;
static bool transport_started;
static esp_timer_handle_t handshake_timer;

/* Flags read by other tasks; written by the host task under state_lock. */
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static bool handshake_established;
static bool advertising_allowed;
/* Connection handle of the accepted link until its DISCONNECT event. */
static uint16_t link_handle = BLE_HS_CONN_HANDLE_NONE;

/* Hand-over of send and close requests to the host task. */
static TaskHandle_t host_task_handle;
static struct ble_npl_event request_event;
static transport_request_t pending_request;
static uint32_t next_request_id;
static uint32_t completed_request_id;
static int completed_result;
static SemaphoreHandle_t request_slot;
static StaticSemaphore_t request_slot_storage;
static SemaphoreHandle_t request_done;
static StaticSemaphore_t request_done_storage;

static int gatt_access(uint16_t connection_handle, uint16_t attribute_handle,
                       struct ble_gatt_access_ctxt *context, void *argument);
static int start_advertising(void);
static int gap_event(struct ble_gap_event *event, void *argument);

/*
 * Read whether the authenticated session exists (any task).
 * Design Document, Chapter 2, Section 2.3.
 */
static bool get_established(void)
{
    bool established;

    portENTER_CRITICAL(&state_lock);
    established = handshake_established;
    portEXIT_CRITICAL(&state_lock);
    return established;
}

/*
 * Set the session flag (host task only). Design Document, Chapter 2,
 * Section 2.3.
 */
static void set_established(bool established)
{
    portENTER_CRITICAL(&state_lock);
    handshake_established = established;
    portEXIT_CRITICAL(&state_lock);
}

/*
 * Whether advertising may be (re)started; false after the final close.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7.
 */
static bool get_advertising_allowed(void)
{
    bool allowed;

    portENTER_CRITICAL(&state_lock);
    allowed = advertising_allowed;
    portEXIT_CRITICAL(&state_lock);
    return allowed;
}

/*
 * Set the connection handle of the accepted link, or
 * BLE_HS_CONN_HANDLE_NONE once it is down. Design Document, Chapter 2,
 * Section 2.3.
 */
static void set_link_handle(uint16_t handle)
{
    portENTER_CRITICAL(&state_lock);
    link_handle = handle;
    portEXIT_CRITICAL(&state_lock);
}

/*
 * Whether a BLE link is still up (until its DISCONNECT event).
 * Design Document, Chapter 2, Section 2.3.
 */
static bool get_link_up(void)
{
    bool up;

    portENTER_CRITICAL(&state_lock);
    up = (link_handle != BLE_HS_CONN_HANDLE_NONE);
    portEXIT_CRITICAL(&state_lock);
    return up;
}

/*
 * True if the caller runs in the NimBLE host task.
 * Design Document, Chapter 2, Section 2.3.
 */
static bool in_host_task(void)
{
    return (host_task_handle != NULL) && (xTaskGetCurrentTaskHandle() == host_task_handle);
}

/*
 * Report a connection event to the application (host task).
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static void emit_event(ble_secure_event_t event)
{
    if (event_callback != NULL)
    {
        event_callback(event, message_context);
    }
}

/*
 * Disconnect a peer that has not completed the PSK-authenticated handshake
 * in time. Design Document, Chapter 6, Section 6.2, Requirement 4.9.
 */
static void handshake_timeout(void *argument)
{
    (void)argument;
    if ((active_connection != BLE_HS_CONN_HANDLE_NONE) && !get_established())
    {
        app_log_warn(TAG, "Handshake not completed in time: disconnecting");
        (void)ble_gap_terminate(active_connection, BLE_ERR_REM_USER_CONN_TERM);
    }
}

/*
 * Disconnect a peer whose fragmented message stalls.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication).
 */
static void reassembly_timeout(void *argument)
{
    (void)argument;
    if (active_connection != BLE_HS_CONN_HANDLE_NONE)
    {
        (void)ble_gap_terminate(active_connection, BLE_ERR_REM_USER_CONN_TERM);
    }
}

/* Decode a 16-bit GATT fragment header field in network byte order. */
static uint16_t read_u16_be(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8U) | bytes[1]);
}

/* Encode a 16-bit GATT fragment header field in network byte order. */
static void write_u16_be(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)(value >> 8U);
    bytes[1] = (uint8_t)value;
}

/* Discard a partially received fragmented message and its timer. */
static void clear_reassembly(void)
{
    reassembly_active = false;
    receive_message_size = 0U;
    expected_fragment_index = 0U;
    active_fragment_count = 0U;
    active_message_id = 0U;
    last_fragment_time_us = 0;
    if (reassembly_timer != NULL)
    {
        (void)esp_timer_stop(reassembly_timer);
    }
}

/*
 * Drop all per-connection state and erase session keys and message buffers.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.1 and 4.9.
 */
static void reset_session(void)
{
    bool was_established = get_established();

    active_connection = BLE_HS_CONN_HANDLE_NONE;
    set_established(false);
    transmit_pending = false;
    notify_tx_deferred = false;
    if (handshake_timer != NULL)
    {
        (void)esp_timer_stop(handshake_timer);
    }
    clear_reassembly();
    secure_channel_clear(&secure_channel);
    (void)memset(&secure_channel, 0, sizeof(secure_channel));
    mbedtls_platform_zeroize(receive_message, sizeof(receive_message));
    mbedtls_platform_zeroize(protected_message, sizeof(protected_message));
    mbedtls_platform_zeroize(plaintext, sizeof(plaintext));
    mbedtls_platform_zeroize(fragment_buffer, sizeof(fragment_buffer));
    if (was_established)
    {
        emit_event(BLE_SECURE_EVENT_DISCONNECTED);
    }
}

/*
 * Erase the session and terminate the BLE link after an authentication,
 * framing, or transport failure.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.2, 4.3, and 4.9.
 */
static void close_connection(void)
{
    uint16_t connection = active_connection;

    reset_session();
    if (connection != BLE_HS_CONN_HANDLE_NONE)
    {
        (void)ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM);
    }
}

/*
 * Send one unfragmented GATT notification within the negotiated MTU.
 * Returns 0, BLE_SECURE_TRANSPORT_BUSY if NimBLE has no buffer free (the
 * mbuf is consumed either way), or -1. Design Document, Chapter 2,
 * Section 2.2 (ble_gatts_notify_custom()).
 */
static int notify_raw(const uint8_t *data, size_t size)
{
    struct os_mbuf *om;
    int result;
    if ((active_connection == BLE_HS_CONN_HANDLE_NONE) ||
        (message_value_handle == 0U) || (data == NULL) ||
        (ble_att_mtu(active_connection) <= 3U) ||
        (size > (size_t)(ble_att_mtu(active_connection) - 3U)))
    {
        return -1;
    }
    om = ble_hs_mbuf_from_flat(data, (uint16_t)size);
    if (om == NULL)
    {
        return -1;
    }
    result = ble_gatts_notify_custom(active_connection, message_value_handle, om);
    if (result == BLE_HS_ENOMEM)
    {
        return BLE_SECURE_TRANSPORT_BUSY;
    }
    return (result == 0) ? 0 : -1;
}

/*
 * Notify the next fragment of the pending protected message; returns the
 * result of notify_raw() and advances only on success. A NOTIFY_TX event
 * raised during notify_raw() is deferred (notify_tx_deferred); a session
 * reset during the call (failed NOTIFY_TX) is reported as -1.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication).
 */
static int send_next_notification(void)
{
    size_t chunk = transmit_message_size - transmit_offset;
    int result;

    if (!transmit_pending)
    {
        return 0;
    }
    if (chunk > MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD)
    {
        chunk = MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD;
    }
    write_u16_be(&fragment_buffer[0], transmit_message_id);
    write_u16_be(&fragment_buffer[2], transmit_fragment_index);
    write_u16_be(&fragment_buffer[4], transmit_fragment_count);
    write_u16_be(&fragment_buffer[6], (uint16_t)chunk);
    (void)memcpy(&fragment_buffer[MEDDISP_BLE_FRAGMENT_HEADER_SIZE],
                 &protected_message[transmit_offset], chunk);
    notify_in_progress = true;
    result = notify_raw(fragment_buffer, chunk + MEDDISP_BLE_FRAGMENT_HEADER_SIZE);
    notify_in_progress = false;
    if (result != 0)
    {
        notify_tx_deferred = false;
        return result;
    }
    if (!transmit_pending)
    {
        /* The session was closed by the NOTIFY_TX event during the call. */
        notify_tx_deferred = false;
        return -1;
    }
    transmit_offset += chunk;
    ++transmit_fragment_index;
    if (transmit_fragment_index == transmit_fragment_count)
    {
        transmit_pending = false;
        mbedtls_platform_zeroize(protected_message, transmit_message_size);
        transmit_message_size = 0U;
        transmit_offset = 0U;
    }
    return 0;
}

/*
 * Send the fragments whose NOTIFY_TX event arrived while the previous
 * fragment was still being queued, one after the other (iteratively).
 * A failure closes the connection, as in the NOTIFY_TX event handler.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication).
 */
static void send_deferred_notifications(void)
{
    while (notify_tx_deferred && transmit_pending)
    {
        notify_tx_deferred = false;
        if (send_next_notification() != 0)
        {
            close_connection();
        }
    }
    notify_tx_deferred = false;
}

/*
 * Start fragmented transmission of a protected message once the negotiated
 * MTU carries a full fragment. If the first fragment finds no NimBLE buffer,
 * nothing was sent: the message is dropped and BLE_SECURE_TRANSPORT_BUSY is
 * returned, so the caller can retry with a new sequence number.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication).
 */
static int notify_protected(const uint8_t *data, size_t size)
{
    int result;

    if ((data == NULL) || (size == 0U) || (size > sizeof(protected_message)) ||
        transmit_pending ||
        (ble_att_mtu(active_connection) <
         (MEDDISP_BLE_FRAGMENT_HEADER_SIZE + MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD + 3U)))
    {
        return -1;
    }
    transmit_fragment_count = (uint16_t)((size + MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD - 1U) /
                                         MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD);
    transmit_fragment_index = 0U;
    transmit_message_id = next_message_id++;
    transmit_message_size = size;
    transmit_offset = 0U;
    transmit_pending = true;
    result = send_next_notification();
    if ((result == BLE_SECURE_TRANSPORT_BUSY) && (transmit_fragment_index == 0U))
    {
        transmit_pending = false;
        mbedtls_platform_zeroize(protected_message, transmit_message_size);
        transmit_message_size = 0U;
        transmit_offset = 0U;
    }
    else if (result != 0)
    {
        result = -1;
    }
    else
    {
        /* First fragment sent; the rest follows on BLE_GAP_EVENT_NOTIFY_TX. */
        send_deferred_notifications();
    }
    return result;
}

/*
 * Advance the handshake with one complete message; the session becomes
 * established only after the PSK-authenticated key exchange completes.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.1 and 4.9.
 */
static int process_handshake_message(const uint8_t *data, size_t size)
{
    uint8_t handshake_reply[SECURE_CHANNEL_SERVER_HELLO_SIZE];
    size_t handshake_reply_size = 0U;
    bool established = false;

    if ((secure_channel_process_handshake(&secure_channel, data, size,
                                          handshake_reply,
                                          sizeof(handshake_reply),
                                          &handshake_reply_size,
                                          &established) != 0) ||
        ((handshake_reply_size != 0U) &&
         (notify_raw(handshake_reply, handshake_reply_size) != 0)))
    {
        return -1;
    }
    /* Stack reserve of the host task after the ECDHE step (decision: 6144 bytes). */
    app_log_info_code(TAG,
                      "NimBLE host stack bytes never used",
                      (int32_t)uxTaskGetStackHighWaterMark(NULL));
    if (established)
    {
        set_established(true);
        (void)esp_timer_stop(handshake_timer);
        app_log_info(TAG, "BLE secure-channel handshake established");
        emit_event(BLE_SECURE_EVENT_ESTABLISHED);
    }
    return 0;
}

/*
 * Authenticate and decrypt one protected message, pass it to the application
 * callback, and always erase the plaintext.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.2 and 4.3.
 */
static int process_protected_message(const uint8_t *data, size_t size)
{
    secure_channel_message_type_t message_type;
    size_t plaintext_size = 0U;
    int result = -1;

    if (secure_channel_open(&secure_channel, data, size, &message_type,
                            plaintext, sizeof(plaintext),
                            &plaintext_size) == 0)
    {
        result = message_callback(message_type, plaintext, plaintext_size,
                                  message_context);
    }
    mbedtls_platform_zeroize(plaintext, sizeof(plaintext));
    return (result == 0) ? 0 : -1;
}

/*
 * Validate one GATT fragment and reassemble in-order fragments into a
 * protected message; stalled or malformed sequences close the connection.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication).
 */
static int receive_fragment(const uint8_t *value, size_t value_size)
{
    uint16_t message_id;
    uint16_t fragment_index;
    uint16_t fragment_count;
    uint16_t data_size;
    int64_t now = esp_timer_get_time();

    if (value_size < MEDDISP_BLE_FRAGMENT_HEADER_SIZE)
    {
        return -1;
    }
    message_id = read_u16_be(&value[0]);
    fragment_index = read_u16_be(&value[2]);
    fragment_count = read_u16_be(&value[4]);
    data_size = read_u16_be(&value[6]);
    if ((data_size == 0U) || (data_size > MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD) ||
        (value_size != MEDDISP_BLE_FRAGMENT_HEADER_SIZE + data_size) ||
        (fragment_count == 0U) || (fragment_count > MAX_FRAGMENT_COUNT) ||
        (fragment_index >= fragment_count))
    {
        return -1;
    }

    if (reassembly_active && ((now - last_fragment_time_us) > REASSEMBLY_TIMEOUT_US))
    {
        return -1;
    }
    if (!reassembly_active)
    {
        if (fragment_index != 0U)
        {
            return -1;
        }
        reassembly_active = true;
        active_message_id = message_id;
        active_fragment_count = fragment_count;
        expected_fragment_index = 0U;
        receive_message_size = 0U;
    }
    if ((message_id != active_message_id) ||
        (fragment_count != active_fragment_count) ||
        (fragment_index != expected_fragment_index) ||
        (receive_message_size + data_size > sizeof(receive_message)))
    {
        return -1;
    }
    (void)memcpy(&receive_message[receive_message_size],
                 &value[MEDDISP_BLE_FRAGMENT_HEADER_SIZE], data_size);
    receive_message_size += data_size;
    ++expected_fragment_index;
    last_fragment_time_us = now;
    (void)esp_timer_stop(reassembly_timer);
    if (expected_fragment_index != active_fragment_count &&
        (esp_timer_start_once(reassembly_timer, (uint64_t)REASSEMBLY_TIMEOUT_US) != ESP_OK))
    {
        return -1;
    }
    if (expected_fragment_index == active_fragment_count)
    {
        size_t completed_size = receive_message_size;
        int result;
        clear_reassembly();
        result = process_protected_message(receive_message, completed_size);
        mbedtls_platform_zeroize(receive_message, completed_size);
        return result;
    }
    return 0;
}

/*
 * Handle a write from the connected Pi. Before the handshake completes every
 * write is one unfragmented handshake message; afterwards every write is a
 * fragment of a protected message. Malformed or unauthenticated input closes
 * the connection.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.2, 4.3, and 4.9.
 */
static int gatt_access(uint16_t connection_handle, uint16_t attribute_handle,
                       struct ble_gatt_access_ctxt *context, void *argument)
{
    uint8_t value[MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD +
                  MEDDISP_BLE_FRAGMENT_HEADER_SIZE];
    uint16_t value_size;
    (void)attribute_handle;
    (void)argument;

    if ((context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) ||
        (connection_handle != active_connection))
    {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (OS_MBUF_PKTLEN(context->om) > sizeof(value))
    {
        close_connection();
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    value_size = (uint16_t)OS_MBUF_PKTLEN(context->om);
    if ((value_size == 0U) || (os_mbuf_copydata(context->om, 0, value_size, value) != 0))
    {
        close_connection();
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    if (!get_established())
    {
        if (process_handshake_message(value, value_size) != 0)
        {
            close_connection();
            return BLE_ATT_ERR_UNLIKELY;
        }
        return 0;
    }
    if (receive_fragment(value, value_size) != 0)
    {
        close_connection();
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    return 0;
}

static const struct ble_gatt_chr_def characteristics[] = {
    {
        .uuid = &message_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP |
                 BLE_GATT_CHR_F_NOTIFY,
        .val_handle = &message_value_handle,
    },
    {0}
};

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = characteristics,
    },
    {0}
};

/*
 * Advertise the shared service so the configured Pi can connect.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static int start_advertising(void)
{
    struct ble_hs_adv_fields fields;
    struct ble_gap_adv_params parameters;
    const char *name = "MedDisp";
    int result;

    if (!get_advertising_allowed())
    {
        return 0;
    }
    (void)memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &advertised_service_uuid;
    fields.num_uuids128 = 1U;
    fields.uuids128_is_complete = 1U;
    fields.name = (const uint8_t *)name;
    fields.name_len = (uint8_t)strlen(name);
    fields.name_is_complete = 1U;
    result = ble_gap_adv_set_fields(&fields);
    if (result != 0)
    {
        return result;
    }
    (void)memset(&parameters, 0, sizeof(parameters));
    parameters.conn_mode = BLE_GAP_CONN_MODE_UND;
    parameters.disc_mode = BLE_GAP_DISC_MODE_GEN;
    result = ble_gap_adv_start(own_address_type, NULL, BLE_HS_FOREVER,
                               &parameters, gap_event, NULL);
    return result;
}

/*
 * Handle NimBLE connection events: accept one central at a time, start the
 * handshake deadline, and erase the session on disconnection.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.8.
 */
static int gap_event(struct ble_gap_event *event, void *argument)
{
    (void)argument;
    switch (event->type)
    {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status != 0)
            {
                (void)start_advertising();
                return 0;
            }
            if ((active_connection != BLE_HS_CONN_HANDLE_NONE) || !get_advertising_allowed())
            {
                (void)ble_gap_terminate(event->connect.conn_handle,
                                        BLE_ERR_REM_USER_CONN_TERM);
                return 0;
            }
            app_log_info(TAG, "BLE central connected");
            active_connection = event->connect.conn_handle;
            set_link_handle(event->connect.conn_handle);
            clear_reassembly();
            set_established(false);
            if (secure_channel_init(&secure_channel, SECURE_CHANNEL_ROLE_SERVER,
                                    commissioned_psk) != 0)
            {
                close_connection();
            }
            else if (esp_timer_start_once(handshake_timer,
                                          (uint64_t)HANDSHAKE_TIMEOUT_US) != ESP_OK)
            {
                close_connection();
            }
            else
            {
                /* Session ready, handshake deadline running. */
            }
            break;
        case BLE_GAP_EVENT_NOTIFY_TX:
            if ((event->notify_tx.conn_handle == active_connection) &&
                (event->notify_tx.attr_handle == message_value_handle))
            {
                if (event->notify_tx.status != 0)
                {
                    close_connection();
                }
                else if (notify_in_progress)
                {
                    /* Raised from inside ble_gatts_notify_custom(): the
                     * fragment is sent once that call has returned. */
                    notify_tx_deferred = true;
                }
                else if (transmit_pending && (send_next_notification() != 0))
                {
                    close_connection();
                }
                else
                {
                    /* Fragment sent or nothing pending. */
                    send_deferred_notifications();
                }
            }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            if (event->disconnect.conn.conn_handle == active_connection)
            {
                reset_session();
            }
            if (event->disconnect.conn.conn_handle == link_handle)
            {
                app_log_info_code(TAG,
                                  "BLE link closed, reason",
                                  (int32_t)event->disconnect.reason);
                set_link_handle(BLE_HS_CONN_HANDLE_NONE);
            }
            (void)start_advertising();
            break;
        case BLE_GAP_EVENT_SUBSCRIBE:
            /* NimBLE reports the end of a subscription with reason TERM
             * before the DISCONNECT event when a link ends; that is not a
             * central switching notifications off. */
            if ((event->subscribe.conn_handle == active_connection) &&
                (event->subscribe.cur_notify == 0U) &&
                (event->subscribe.reason != BLE_GAP_SUBSCRIBE_REASON_TERM))
            {
                app_log_warn(TAG, "Notifications disabled by the central: disconnecting");
                close_connection();
            }
            break;
        case BLE_GAP_EVENT_MTU:
            if ((event->mtu.conn_handle == active_connection) &&
                (event->mtu.value < MEDDISP_BLE_FRAGMENT_HEADER_SIZE +
                                    MEDDISP_BLE_MAX_FRAGMENT_PAYLOAD + 3U))
            {
                app_log_warn_code(TAG,
                                  "ATT MTU below the required size: disconnecting",
                                  (int32_t)event->mtu.value);
                close_connection();
            }
            break;
        default:
            break;
    }
    return 0;
}

/*
 * Log the own BLE address, which the Raspberry Pi configuration needs
 * (device address, Requirement 4.8). The address is not secret.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.8.
 */
static void log_own_address(void)
{
    uint8_t address[BLE_ADDRESS_SIZE];

    if (ble_hs_id_copy_addr(own_address_type, address, NULL) == 0)
    {
        /* NimBLE stores the address least significant byte first. */
        app_log_ble_address(TAG, address, own_address_type == BLE_OWN_ADDR_PUBLIC);
    }
    else
    {
        app_log_warn(TAG, "Own BLE address not available");
    }
}

/*
 * Log the own address and start advertising when the NimBLE host and
 * controller are synchronized. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.1.
 */
static void host_sync(void)
{
    int result = ble_hs_id_infer_auto(0, &own_address_type);
    if (result == 0)
    {
        log_own_address();
        result = start_advertising();
    }
    if (result != 0)
    {
        app_log_error_code(TAG, "Unable to start BLE advertising", (int32_t)result);
    }
}

/*
 * Final close in the host task: stop advertising for good, terminate the
 * connection, erase the session and the stored PSK.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7.
 */
static void close_transport(void)
{
    portENTER_CRITICAL(&state_lock);
    advertising_allowed = false;
    portEXIT_CRITICAL(&state_lock);
    if (ble_gap_adv_active() != 0)
    {
        (void)ble_gap_adv_stop();
    }
    close_connection();
    mbedtls_platform_zeroize(commissioned_psk, sizeof(commissioned_psk));
    app_log_info(TAG, "BLE transport closed: advertising stopped");
}

/*
 * Run a request handed over by another task in the host task, publish its
 * result and free the request slot. Design Document, Chapter 2,
 * Section 2.3.
 */
static void request_event_handler(struct ble_npl_event *event)
{
    int result = BLE_SECURE_TRANSPORT_OK;

    (void)event;
    if (pending_request.kind == TRANSPORT_REQUEST_CLOSE)
    {
        close_transport();
    }
    else if (pending_request.kind == TRANSPORT_REQUEST_DISCONNECT)
    {
        /* Keeps advertising: the central may reconnect. */
        close_connection();
    }
    else
    {
        result = ble_secure_transport_send(pending_request.message_type,
                                           pending_request.payload,
                                           pending_request.payload_size);
    }
    mbedtls_platform_zeroize(pending_request.payload, sizeof(pending_request.payload));
    completed_request_id = pending_request.id;
    completed_result = result;
    (void)xSemaphoreGive(request_done);
    (void)xSemaphoreGive(request_slot);
}

/*
 * Hand a request to the host task and wait at most timeout_ms for its
 * result. The slot is freed by the host task, so a late result after a
 * timeout cannot be mixed up with the next request (request id).
 * Returns BLE_SECURE_TRANSPORT_BUSY on a timeout.
 * Design Document, Chapter 2, Section 2.3.
 */
static int submit_request(transport_request_kind_t kind,
                          secure_channel_message_type_t message_type,
                          const uint8_t *payload,
                          size_t payload_size,
                          uint32_t timeout_ms)
{
    const TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);
    const TickType_t start_ticks = xTaskGetTickCount();
    TickType_t elapsed_ticks;
    uint32_t id;
    bool completed = false;
    int result = BLE_SECURE_TRANSPORT_BUSY;

    if (xSemaphoreTake(request_slot, timeout_ticks) != pdTRUE)
    {
        return BLE_SECURE_TRANSPORT_BUSY;
    }
    ++next_request_id;
    if (next_request_id == 0U)
    {
        next_request_id = 1U;
    }
    id = next_request_id;
    pending_request.kind = kind;
    pending_request.message_type = message_type;
    pending_request.payload_size = payload_size;
    pending_request.id = id;
    if (payload_size != 0U)
    {
        (void)memcpy(pending_request.payload, payload, payload_size);
    }
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &request_event);

    elapsed_ticks = xTaskGetTickCount() - start_ticks;
    while (!completed && (elapsed_ticks < timeout_ticks))
    {
        if ((xSemaphoreTake(request_done, timeout_ticks - elapsed_ticks) == pdTRUE) &&
            (completed_request_id == id))
        {
            result = completed_result;
            completed = true;
        }
        elapsed_ticks = xTaskGetTickCount() - start_ticks;
    }
    return result;
}

/* Run the NimBLE host event loop until the port is shut down. */
static void host_task(void *argument)
{
    (void)argument;
    host_task_handle = xTaskGetCurrentTaskHandle();
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/*
 * Undo a partly completed ble_secure_transport_start(): delete the timers,
 * deinitialise NimBLE if it was initialised, and erase the stored PSK.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
static void start_cleanup(bool nimble_initialised)
{
    if (reassembly_timer != NULL)
    {
        (void)esp_timer_delete(reassembly_timer);
        reassembly_timer = NULL;
    }
    if (handshake_timer != NULL)
    {
        (void)esp_timer_delete(handshake_timer);
        handshake_timer = NULL;
    }
    if (nimble_initialised)
    {
        (void)nimble_port_deinit();
    }
    mbedtls_platform_zeroize(commissioned_psk, sizeof(commissioned_psk));
}

/*
 * Start the NimBLE peripheral using the commissioned PSK; refuse to start
 * without a non-zero key and a message callback. Order: argument checks,
 * request semaphores and timers, nimble_port_init() (creates the host
 * lock), then the NimBLE calls that need it (preferred ATT MTU, GATT
 * services, request event), and nimble_port_freertos_init() last.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.7 and 4.8.
 */
int ble_secure_transport_start(const uint8_t psk[SECURE_CHANNEL_PSK_SIZE],
                               ble_secure_message_callback_t on_message,
                               ble_secure_event_callback_t on_event,
                               void *context)
{
    int result;
    esp_err_t esp_result;
    size_t index;
    bool has_nonzero_psk = false;
    const esp_timer_create_args_t handshake_timer_args = {
        .callback = handshake_timeout,
        .name = "ble_handshake",
    };
    const esp_timer_create_args_t timer_args = {
        .callback = reassembly_timeout,
        .name = "ble_reassembly",
    };

    if ((psk == NULL) || (on_message == NULL) || transport_started)
    {
        return -1;
    }
    for (index = 0U; index < SECURE_CHANNEL_PSK_SIZE; ++index)
    {
        if (psk[index] != 0U)
        {
            has_nonzero_psk = true;
        }
    }
    if (!has_nonzero_psk)
    {
        return -1;
    }

    request_slot = xSemaphoreCreateBinaryStatic(&request_slot_storage);
    request_done = xSemaphoreCreateBinaryStatic(&request_done_storage);
    if ((request_slot == NULL) || (request_done == NULL))
    {
        return -1;
    }
    (void)xSemaphoreGive(request_slot);

    esp_result = esp_timer_create(&handshake_timer_args, &handshake_timer);
    if (esp_result == ESP_OK)
    {
        esp_result = esp_timer_create(&timer_args, &reassembly_timer);
    }
    if (esp_result != ESP_OK)
    {
        app_log_error_code(TAG, "BLE timers could not be created", (int32_t)esp_result);
        start_cleanup(false);
        return -1;
    }

    /* Must run before any other NimBLE call: it creates the host lock. */
    esp_result = nimble_port_init();
    if (esp_result != ESP_OK)
    {
        app_log_error_code(TAG, "NimBLE could not be initialised", (int32_t)esp_result);
        start_cleanup(false);
        return -1;
    }

    result = ble_att_set_preferred_mtu(MEDDISP_BLE_REQUIRED_ATT_MTU);
    if (result == 0)
    {
        result = ble_gatts_count_cfg(services);
    }
    if (result == 0)
    {
        result = ble_gatts_add_svcs(services);
    }
    if (result != 0)
    {
        app_log_error_code(TAG, "BLE MTU or GATT setup failed", (int32_t)result);
        start_cleanup(true);
        return -1;
    }

    (void)memcpy(commissioned_psk, psk, sizeof(commissioned_psk));
    message_callback = on_message;
    event_callback = on_event;
    message_context = context;
    ble_npl_event_init(&request_event, request_event_handler, NULL);
    advertising_allowed = true;
    ble_hs_cfg.sync_cb = host_sync;
    transport_started = true;
    /* Starts the host task; returns nothing (ESP-IDF v5.5 API). */
    nimble_port_freertos_init(host_task);
    return 0;
}

/*
 * Encrypt and notify one application message to the Pi (host task).
 * A busy transmitter or full NimBLE buffers return
 * BLE_SECURE_TRANSPORT_BUSY without closing the connection; an encryption
 * or transport failure closes it. Design Document, Chapter 6, Section 6.2,
 * Requirements 4.2 and 4.3.
 */
int ble_secure_transport_send(secure_channel_message_type_t message_type,
                              const uint8_t *data, size_t size)
{
    size_t protected_size = 0U;
    int result;

    if (!get_established() || (active_connection == BLE_HS_CONN_HANDLE_NONE) ||
        ((data == NULL) && (size != 0U)) || (size > SECURE_CHANNEL_MAX_MESSAGE_SIZE))
    {
        return BLE_SECURE_TRANSPORT_ERROR;
    }
    if (transmit_pending)
    {
        return BLE_SECURE_TRANSPORT_BUSY;
    }
    if (secure_channel_seal(&secure_channel, message_type, data, size, protected_message,
                            sizeof(protected_message), &protected_size) != 0)
    {
        close_connection();
        return BLE_SECURE_TRANSPORT_ERROR;
    }
    result = notify_protected(protected_message, protected_size);
    if (result == BLE_SECURE_TRANSPORT_BUSY)
    {
        /* Nothing sent; the used sequence number leaves a gap, which the
         * receiver accepts (strictly increasing numbers). */
        return BLE_SECURE_TRANSPORT_BUSY;
    }
    if (result != 0)
    {
        close_connection();
        return BLE_SECURE_TRANSPORT_ERROR;
    }
    return BLE_SECURE_TRANSPORT_OK;
}

/*
 * Send one application message from another task through the host task.
 * Design Document, Chapter 2, Section 2.3, and Chapter 6, Section 6.2,
 * Requirements 4.2 and 4.3.
 */
int ble_secure_transport_send_from_task(secure_channel_message_type_t message_type,
                                        const uint8_t *plaintext,
                                        size_t plaintext_size,
                                        uint32_t timeout_ms)
{
    if (!transport_started || ((plaintext == NULL) && (plaintext_size != 0U)) ||
        (plaintext_size > BLE_SECURE_TRANSPORT_MAX_TASK_PAYLOAD))
    {
        return BLE_SECURE_TRANSPORT_ERROR;
    }
    if (in_host_task())
    {
        return ble_secure_transport_send(message_type, plaintext, plaintext_size);
    }
    if (!get_established())
    {
        return BLE_SECURE_TRANSPORT_ERROR;
    }
    return submit_request(TRANSPORT_REQUEST_SEND, message_type, plaintext, plaintext_size,
                          timeout_ms);
}

/*
 * Run a close or disconnect request in the host task and wait until the
 * link is down, at most timeout_ms in total. Called from the host task the
 * request runs directly and nothing is waited for.
 * Design Document, Chapter 2, Section 2.3, and Chapter 6, Section 6.1,
 * Requirements 1.7 and 3.3.
 */
static int end_link(transport_request_kind_t kind, uint32_t timeout_ms)
{
    const TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);
    const TickType_t start_ticks = xTaskGetTickCount();
    int result;

    if (!transport_started)
    {
        return BLE_SECURE_TRANSPORT_OK;
    }
    if (in_host_task())
    {
        if (kind == TRANSPORT_REQUEST_CLOSE)
        {
            close_transport();
        }
        else
        {
            close_connection();
        }
        return get_link_up() ? BLE_SECURE_TRANSPORT_BUSY : BLE_SECURE_TRANSPORT_OK;
    }
    result = submit_request(kind, SECURE_CHANNEL_MESSAGE_DAY_END, NULL, 0U, timeout_ms);
    while ((result == BLE_SECURE_TRANSPORT_OK) && get_link_up())
    {
        if ((xTaskGetTickCount() - start_ticks) >= timeout_ticks)
        {
            result = BLE_SECURE_TRANSPORT_BUSY;
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(CLOSE_POLL_MS));
        }
    }
    return result;
}

/*
 * Close the transport for good and wait for the link to go down.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7.
 */
int ble_secure_transport_close(uint32_t timeout_ms)
{
    return end_link(TRANSPORT_REQUEST_CLOSE, timeout_ms);
}

/*
 * Terminate the current connection, keep advertising, and wait for the
 * link to go down. Design Document, Chapter 6, Section 6.1,
 * Requirements 3.2 and 3.3.
 */
int ble_secure_transport_disconnect(uint32_t timeout_ms)
{
    return end_link(TRANSPORT_REQUEST_DISCONNECT, timeout_ms);
}

/*
 * Report whether the PSK-authenticated handshake has completed (any task).
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
int ble_secure_transport_is_established(void)
{
    return get_established() ? 1 : 0;
}
