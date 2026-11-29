/*
 * Application BLE interface (app_ble.h) on top of the BLE secure transport
 * (task 18, step A). The full application BLE thread with the start-up
 * connection logic and the STARTUP handling (task 18, step C) replaces this
 * file; heartbeat and report sending follow in task 19.
 */
#include "app_ble.h"

#include <stdint.h>

#include "ble_secure_transport.h"
#include "esp_log.h"

static const char *APP_BLE_LOG_TAG = "app_ble";

/* Longest wait for the link to go down when the transport is closed. */
#define APP_BLE_CLOSE_TIMEOUT_MS UINT32_C(2000)

/*
 * True while an authenticated connection to the Raspberry Pi exists.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
bool app_ble_is_connected(void)
{
    return (ble_secure_transport_is_established() != 0);
}

/*
 * Close the BLE connection for good before deep sleep: no further
 * advertising, session and key erased. Design Document, Chapter 6,
 * Section 6.1, Requirement 1.7.
 */
void app_ble_close(void)
{
    if (ble_secure_transport_close(APP_BLE_CLOSE_TIMEOUT_MS) != BLE_SECURE_TRANSPORT_OK)
    {
        ESP_LOGW(APP_BLE_LOG_TAG, "BLE link did not close within the timeout");
    }
}
