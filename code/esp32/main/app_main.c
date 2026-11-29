/*
 * ESP32 application start (task 21, measurement part; task 18, step A):
 * LED self-test, loading the calibration and the pre-shared key from NVS,
 * starting the weight-measurement thread and the BLE secure transport.
 * Without a valid calibration the serial calibration is started and no
 * evaluation runs (fail closed, Requirement 2.8). Without a valid PSK BLE
 * stays disabled, the red LED flashes and the serial PSK commissioning is
 * started (fail closed, Requirement 4.7).
 *
 * Still open: STARTUP handling and the start-up connection logic (task 18,
 * steps B and C), the filling check and the dose-evaluation thread
 * (task 21), heartbeat and report sending (task 19). Note: the Design
 * Document flowchart (Chapter 3) loads the calibration after the BLE
 * connection; here the calibration and the PSK are loaded first and BLE
 * runs in parallel to the measurement (group decision, documented in the
 * README).
 */
#include <stdbool.h>
#include <stdint.h>

#include "ble_secure_transport.h"
#include "calibration.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_status.h"
#include "mbedtls/platform_util.h"
#include "persistence.h"
#include "psk_commissioning.h"
#include "secure_channel.h"
#include "weight_task.h"

#if PERSISTENCE_PSK_SIZE != SECURE_CHANNEL_PSK_SIZE
#error "The stored PSK must have the size of the secure-channel PSK"
#endif

static const char *TAG = "meddispenser";

/* Pause before the calibration dialog is offered again after a failure. */
#define APP_CALIBRATION_RETRY_DELAY_MS UINT32_C(1000)
/* Pause before the PSK dialog is offered again after a failure. */
#define APP_PSK_RETRY_DELAY_MS UINT32_C(1000)

/*
 * Run the serial calibration until it succeeds, then restart so that the
 * new calibration is loaded through the normal start-up path. After a
 * cancellation or an error the red LED flashes and the dialog is offered
 * again; no evaluation runs meanwhile. Never returns.
 * Design Document, Chapter 2, Section 2.1 (weight_calibrate()), and
 * Chapter 6, Section 6.1, Requirement 2.8.
 */
static void app_run_calibration(void)
{
    calibration_result_t result;

    for (;;)
    {
        ESP_LOGW(TAG, "No valid calibration: starting serial calibration");
        result = weight_calibrate();
        if (result == CALIBRATION_OK)
        {
            ESP_LOGI(TAG, "Calibration saved, restarting");
            esp_restart();
        }
        ESP_LOGE(TAG, "Calibration not completed (result %d)", (int)result);
        if (led_status_set(LED_STATUS_FAULT_FLASH) != ESP_OK)
        {
            ESP_LOGE(TAG, "RGB LED update failed");
        }
        vTaskDelay(pdMS_TO_TICKS(APP_CALIBRATION_RETRY_DELAY_MS));
    }
}

/*
 * Load the calibration from NVS. Returns true only for a valid stored
 * calibration; any NVS or data error counts as "no calibration" (fail
 * closed). Design Document, Chapter 2, Section 2.1, and Chapter 6,
 * Section 6.1, Requirement 2.8.
 */
static bool app_load_calibration(weight_calibration_t *calibration)
{
    persistence_result_t result = persistence_init();

    if (result == PERSISTENCE_OK)
    {
        result = persistence_calibration_load(calibration);
    }
    if (result != PERSISTENCE_OK)
    {
        ESP_LOGW(TAG, "Calibration not available (result %d)", (int)result);
    }
    return (result == PERSISTENCE_OK);
}

/*
 * Run the serial PSK commissioning until it succeeds, then restart so that
 * the key is loaded through the normal start-up path. BLE stays disabled
 * and the red LED flashes meanwhile (fail closed). Never returns.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
static void app_run_psk_commissioning(void)
{
    psk_commissioning_result_t result;

    if (led_status_set(LED_STATUS_FAULT_FLASH) != ESP_OK)
    {
        ESP_LOGE(TAG, "RGB LED update failed");
    }
    for (;;)
    {
        ESP_LOGW(TAG, "No valid pre-shared key: BLE disabled, starting serial commissioning");
        result = psk_commission();
        if (result == PSK_COMMISSIONING_OK)
        {
            ESP_LOGI(TAG, "Pre-shared key saved, restarting");
            esp_restart();
        }
        ESP_LOGE(TAG, "PSK commissioning not completed (result %d)", (int)result);
        vTaskDelay(pdMS_TO_TICKS(APP_PSK_RETRY_DELAY_MS));
    }
}

/*
 * Load the pre-shared key from NVS (persistence_init() has already run for
 * the calibration). Returns true only on PERSISTENCE_OK; psk is zeroed
 * otherwise. The key is never logged. Design Document, Chapter 6,
 * Section 6.2, Requirements 4.4 and 4.7.
 */
static bool app_load_psk(uint8_t psk[PERSISTENCE_PSK_SIZE])
{
    persistence_result_t result = persistence_psk_load(psk);

    if (result != PERSISTENCE_OK)
    {
        ESP_LOGW(TAG, "Pre-shared key not available (result %d)", (int)result);
    }
    return (result == PERSISTENCE_OK);
}

/*
 * Authenticated application message (NimBLE host task). Task 18, step A:
 * the STARTUP handling follows in steps B and C, so every application
 * message is rejected, which closes the connection (fail closed). Only the
 * message type is logged, never the content. Design Document, Chapter 6,
 * Section 6.1, Requirements 1.4 and 3.3.
 */
static int app_ble_on_message(secure_channel_message_type_t message_type,
                              const uint8_t *plaintext,
                              size_t plaintext_size,
                              void *context)
{
    (void)plaintext;
    (void)plaintext_size;
    (void)context;
    ESP_LOGW(TAG, "Application message type %d not handled yet: closing",
             (int)message_type);
    return -1;
}

/*
 * Connection event of the BLE transport (NimBLE host task); logged only.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static void app_ble_on_event(ble_secure_event_t event, void *context)
{
    (void)context;
    if (event == BLE_SECURE_EVENT_ESTABLISHED)
    {
        ESP_LOGI(TAG, "Secure connection to the Raspberry Pi established");
    }
    else
    {
        ESP_LOGI(TAG, "Secure connection to the Raspberry Pi ended");
    }
}

/*
 * Start the BLE secure transport with the loaded key and erase the local
 * copy. If the transport cannot be started, the red LED flashes (no
 * connection, no schedule; Requirement 3.3). Design Document, Chapter 6,
 * Section 6.1, Requirement 3.3, and Section 6.2, Requirements 4.7 and 4.8.
 */
static void app_start_ble(uint8_t psk[PERSISTENCE_PSK_SIZE])
{
    int result = ble_secure_transport_start(psk, app_ble_on_message, app_ble_on_event, NULL);

    mbedtls_platform_zeroize(psk, PERSISTENCE_PSK_SIZE);
    if (result != 0)
    {
        ESP_LOGE(TAG, "BLE secure transport could not be started");
        (void)led_status_set(LED_STATUS_FAULT_FLASH);
    }
    else
    {
        ESP_LOGI(TAG, "BLE secure transport started");
    }
}

/*
 * ESP-IDF entry point: LED self-test, load the calibration (or run the
 * serial calibration) and the pre-shared key (or run the serial PSK
 * commissioning), then start the weight-measurement thread and the BLE
 * secure transport. Design Document, Chapter 2, Section 2.1 (system
 * start), Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.2,
 * Requirement 4.7.
 */
void app_main(void)
{
    weight_calibration_t calibration;
    uint8_t psk[PERSISTENCE_PSK_SIZE];
    esp_err_t result;

    ESP_LOGI(TAG, "ESP32 application started");

    result = led_status_init();
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "RGB LED initialization failed: %s", esp_err_to_name(result));
        return;
    }

    result = led_status_self_test();
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "RGB LED self-test failed: %s", esp_err_to_name(result));
        return;
    }

    if (!app_load_calibration(&calibration))
    {
        app_run_calibration();
    }
    if (!app_load_psk(psk))
    {
        app_run_psk_commissioning();
    }

    result = weight_task_start(&calibration);
    if (result != ESP_OK)
    {
        /* No measurement and no evaluation: flash red (fail closed). */
        ESP_LOGE(TAG, "Weight measurement could not be started: %s", esp_err_to_name(result));
        mbedtls_platform_zeroize(psk, sizeof(psk));
        (void)led_status_set(LED_STATUS_FAULT_FLASH);
        return;
    }
    ESP_LOGI(TAG, "Weight measurement started");

    app_start_ble(psk);
}
