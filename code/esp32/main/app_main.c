/*
 * ESP32 application start (task 21, measurement part; task 18, step A):
 * LED self-test, loading the calibration and the pre-shared key from NVS,
 * starting the weight-measurement thread and the BLE secure transport.
 * Without a valid calibration the serial calibration is started and no
 * evaluation runs (fail closed, Requirement 2.8). Without a valid PSK BLE
 * stays disabled, the red LED flashes and the serial PSK commissioning is
 * started (fail closed, Requirement 4.7).
 *
 * The BLE thread (main/app_ble.c, task 18 steps B and C) waits for the
 * STARTUP message with schedule and time; the dose-evaluation thread
 * (main/dose_task.c, task 21) then runs the filling check and the
 * evaluation. Still open: heartbeat and sending reports while connected
 * (task 19). Note: the Design
 * Document flowchart (Chapter 3) loads the calibration after the BLE
 * connection; here the calibration and the PSK are loaded first and BLE
 * runs in parallel to the measurement (group decision, documented in the
 * README).
 */
#include <stdbool.h>
#include <stdint.h>

#include "app_ble.h"
#include "app_led.h"
#include "calibration.h"
#include "dose_task.h"
#include "app_log.h"
#include "app_tasks.h"
#include "esp_app_desc.h"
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
#if APP_LOG_TASK_PRIORITY != APP_TASK_PRIORITY_LOGGING
#error "The logging thread must have the logging priority of Table 2"
#endif

static const char *TAG = "meddispenser";

/* Pause before the calibration dialog is offered again after a failure. */
#define APP_CALIBRATION_RETRY_DELAY_MS UINT32_C(1000)
/* Longest wait for the log output before a restart (group decision). */
#define APP_LOG_FLUSH_TIMEOUT_MS UINT32_C(500)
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
        app_log_warn(TAG, "No valid calibration: starting serial calibration");
        result = weight_calibrate();
        if (result == CALIBRATION_OK)
        {
            app_log_info(TAG, "Calibration saved, restarting");
            (void)app_log_flush(APP_LOG_FLUSH_TIMEOUT_MS);
            esp_restart();
        }
        app_log_error_code(TAG, "Calibration not completed, result", (int32_t)result);
        if (led_status_set(LED_STATUS_FAULT_FLASH) != ESP_OK)
        {
            app_log_error(TAG, "RGB LED update failed");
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
        app_log_warn_code(TAG, "Calibration not available, result", (int32_t)result);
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
        app_log_error(TAG, "RGB LED update failed");
    }
    for (;;)
    {
        app_log_warn(TAG, "No valid pre-shared key: BLE disabled, starting serial commissioning");
        result = psk_commission();
        if (result == PSK_COMMISSIONING_OK)
        {
            app_log_info(TAG, "Pre-shared key saved, restarting");
            (void)app_log_flush(APP_LOG_FLUSH_TIMEOUT_MS);
            esp_restart();
        }
        app_log_error_code(TAG, "PSK commissioning not completed, result", (int32_t)result);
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
        app_log_warn_code(TAG, "Pre-shared key not available, result", (int32_t)result);
    }
    return (result == PERSISTENCE_OK);
}

/*
 * ESP-IDF entry point: LED self-test, load the calibration (or run the
 * serial calibration) and the pre-shared key (or run the serial PSK
 * commissioning), then start the weight-measurement thread, the
 * dose-evaluation thread and the BLE thread with the secure transport.
 * Design Document, Chapter 2, Sections 2.1 (system start) and 2.3,
 * Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.2, Requirement 4.7.
 */
/* ESP-IDF calls app_main() and no header declares it (MISRA C:2012 Rule 8.4). */
void app_main(void);
void app_main(void)
{
    weight_calibration_t calibration;
    uint8_t psk[PERSISTENCE_PSK_SIZE];
    esp_err_t result;

    /* First thing: logging thread and start-up message with the version
     * (Requirements 5.3, 5.4). Without it the application runs without
     * logging. */
    (void)app_log_init(TAG, esp_app_get_description()->version);

    result = led_status_init();
    if (result != ESP_OK)
    {
        app_log_error_code(TAG, "RGB LED initialization failed", (int32_t)result);
        return;
    }

    result = led_status_self_test();
    if (result != ESP_OK)
    {
        app_log_error_code(TAG, "RGB LED self-test failed", (int32_t)result);
        return;
    }
    if (!app_led_init())
    {
        app_log_error(TAG, "LED lock could not be created");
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
        app_log_error_code(TAG, "Weight measurement could not be started", (int32_t)result);
        mbedtls_platform_zeroize(psk, sizeof(psk));
        (void)led_status_set(LED_STATUS_FAULT_FLASH);
        return;
    }
    app_log_info(TAG, "Weight measurement started");

    result = dose_task_start(app_ble_get_startup_schedule);
    if (result != ESP_OK)
    {
        /* No evaluation: flash red (fail closed). */
        app_log_error_code(TAG, "Dose evaluation could not be started", (int32_t)result);
        mbedtls_platform_zeroize(psk, sizeof(psk));
        (void)led_status_set(LED_STATUS_FAULT_FLASH);
        return;
    }
    app_log_info(TAG, "Dose evaluation started");

    if (app_ble_start(psk))
    {
        app_log_info(TAG, "BLE started: waiting for schedule and time");
    }
    mbedtls_platform_zeroize(psk, sizeof(psk));
}
