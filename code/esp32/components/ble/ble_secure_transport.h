#ifndef BLE_SECURE_TRANSPORT_H
#define BLE_SECURE_TRANSPORT_H

/*
 * NimBLE peripheral with the shared secure channel (code/protocol/
 * SECURE_CHANNEL.md): one central at a time, PSK-authenticated ECDHE
 * handshake, AES-GCM protected and fragmented messages.
 * Design Document, Chapter 2, Sections 2.1 and 2.2, and Chapter 6,
 * Sections 6.1 and 6.2, Requirements 3.1 to 3.4, 4.1 to 4.3 and 4.7 to 4.9.
 */

#include <stddef.h>
#include <stdint.h>

#include "secure_channel.h"

/* Results of the send and close functions. */
#define BLE_SECURE_TRANSPORT_OK 0
/* Not sent: no authenticated connection, invalid argument, or the
 * connection was closed because of a transport or encryption failure. */
#define BLE_SECURE_TRANSPORT_ERROR (-1)
/* Not sent, connection kept: a message is still being transmitted, the
 * NimBLE buffers are full, or the host task did not answer in time. */
#define BLE_SECURE_TRANSPORT_BUSY (-2)

/* Largest plaintext ble_secure_transport_send_from_task() accepts. */
#define BLE_SECURE_TRANSPORT_MAX_TASK_PAYLOAD 64U

/* Connection events for the application. */
typedef enum
{
    /* The PSK-authenticated handshake has completed. */
    BLE_SECURE_EVENT_ESTABLISHED = 1,
    /* An authenticated connection has ended (by either side). */
    BLE_SECURE_EVENT_DISCONNECTED = 2
} ble_secure_event_t;

/*
 * Authenticated application message. Runs in the NimBLE host task and must
 * return quickly; plaintext is erased after the call. Return nonzero to
 * reject the message and close the connection.
 */
typedef int (*ble_secure_message_callback_t)(
    secure_channel_message_type_t message_type,
    const uint8_t *plaintext,
    size_t plaintext_size,
    void *context);

/*
 * Connection event. Runs in the NimBLE host task and must return quickly
 * (e.g. only notify an application task).
 */
typedef void (*ble_secure_event_callback_t)(ble_secure_event_t event, void *context);

/*
 * Start the NimBLE peripheral using an explicitly commissioned 32-byte PSK
 * (from persistence_psk_load()). The key is copied; the caller erases its
 * own copy afterwards. Fails closed for a missing or all-zero key or a
 * missing message callback; on_event may be NULL. Logs the own BLE address
 * once the host is synchronised (needed for the Raspberry Pi
 * configuration). Design Document, Chapter 6, Section 6.2, Requirements 4.7
 * and 4.8.
 */
int ble_secure_transport_start(
    const uint8_t psk[SECURE_CHANNEL_PSK_SIZE],
    ble_secure_message_callback_t on_message,
    ble_secure_event_callback_t on_event,
    void *context);

/*
 * Seal and notify one application message. Call only from the NimBLE host
 * task (e.g. inside on_message or on_event). Returns BLE_SECURE_TRANSPORT_OK,
 * _BUSY (nothing sent, connection kept) or _ERROR. Design Document,
 * Chapter 6, Section 6.2, Requirements 4.2 and 4.3.
 */
int ble_secure_transport_send(secure_channel_message_type_t message_type,
                              const uint8_t *plaintext,
                              size_t plaintext_size);

/*
 * Send one application message from any other task: the message is copied
 * and sealed and sent by the NimBLE host task; the caller waits at most
 * timeout_ms for the result. At most BLE_SECURE_TRANSPORT_MAX_TASK_PAYLOAD
 * bytes. Called from the host task itself it sends directly. Returns the
 * codes of ble_secure_transport_send(); _BUSY also on a timeout.
 * Design Document, Chapter 2, Section 2.3, and Chapter 6, Section 6.2,
 * Requirements 4.2 and 4.3.
 */
int ble_secure_transport_send_from_task(secure_channel_message_type_t message_type,
                                        const uint8_t *plaintext,
                                        size_t plaintext_size,
                                        uint32_t timeout_ms);

/*
 * Close the transport for good (end of the day): stop advertising, never
 * restart it, terminate an existing connection, erase the session and the
 * stored PSK. Waits at most timeout_ms until the link is down (not when
 * called from the host task). Returns BLE_SECURE_TRANSPORT_OK if no link
 * remains, BLE_SECURE_TRANSPORT_BUSY on a timeout; OK if the transport was
 * never started. Design Document, Chapter 6, Section 6.1, Requirement 1.7.
 */
int ble_secure_transport_close(uint32_t timeout_ms);

/*
 * Terminate the current connection (session erased) but keep advertising,
 * so that the central can reconnect, e.g. after a missing or invalid
 * STARTUP. Waits at most timeout_ms until the link is down (not when called
 * from the host task). Returns BLE_SECURE_TRANSPORT_OK if no link remains,
 * BLE_SECURE_TRANSPORT_BUSY on a timeout. Design Document, Chapter 6,
 * Section 6.1, Requirements 3.2 and 3.3.
 */
int ble_secure_transport_disconnect(uint32_t timeout_ms);

/*
 * 1 while an authenticated session exists, otherwise 0. Safe from any task.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
int ble_secure_transport_is_established(void);

#endif
