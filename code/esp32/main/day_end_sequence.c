/*
 * End-of-day sequence of the ESP32 (task 16), run by the dose-evaluation
 * thread (task 21) after it has stopped the measurement with
 * weight_task_stop():
 *
 * 1. LED: red and held during deep sleep for a missed dose, otherwise off
 *    (led_status_prepare_for_deep_sleep(), Requirements 1.6 and 1.7).
 * 2. Queue the RESULT "missed" of the last intake (only for a missed dose)
 *    and then DAY_END, so DAY_END is always the last report of the day.
 * 3. Wait until the BLE thread has sent all buffered reports, at most
 *    DAY_END_FLUSH_TIMEOUT_MS (5 min); without a connection this waits for
 *    a reconnect. Reports still unsent are lost in deep sleep (RAM only);
 *    the red LED keeps showing a missed dose, and without DAY_END the
 *    Raspberry Pi alerts after 2 min (Requirement 3.5).
 * 4. Close BLE (app_ble_close(): no further advertising, link terminated).
 * 5. Disable every wake-up source and enter deep sleep: only the reset
 *    button (EN) starts the ESP32 again (Requirement 1.7).
 *
 * The result of the check (taken or missed) is health data and is not
 * logged, nor a weight or a time (Design Document, Chapter 6, Section 6.2,
 * Requirement 4.4).
 */
#include "day_end_sequence.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_ble.h"
#include "app_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_status.h"
#include "report_buffer_service.h"

static const char *DAY_END_LOG_TAG = "day_end";

/* Longest wait for the log output before deep sleep (group decision). */
#define DAY_END_LOG_FLUSH_TIMEOUT_MS UINT32_C(500)
/* Interval in which the number of unsent reports is checked while waiting. */
#define DAY_END_FLUSH_POLL_MS UINT32_C(1000)

/*
 * Monotonic time in milliseconds since boot from esp_timer.
 * Design Document, Chapter 2, Section 2.2 (esp_timer).
 */
static uint64_t day_end_monotonic_ms(void)
{
    int64_t now_us = esp_timer_get_time();

    return (uint64_t)now_us / UINT64_C(1000);
}

/*
 * Show the result of the last intake window and keep it during deep sleep:
 * red held for a missed dose, otherwise off. A failure is logged; the
 * reports and deep sleep follow anyway.
 * Design Document, Chapter 2, Section 2.2 (rtc_gpio_hold_en()), and
 * Chapter 6, Section 6.1, Requirements 1.6 and 1.7.
 */
static void day_end_set_led(bool missed_dose)
{
    esp_err_t result = led_status_prepare_for_deep_sleep(missed_dose);

    if (result != ESP_OK)
    {
        app_log_error_code(DAY_END_LOG_TAG,
                           "LED could not be prepared for deep sleep",
                           (int32_t)result);
    }
}

/*
 * Queue the missed dose of the last intake (only if missed) and then the
 * end of the day, so DAY_END is the last report.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 1.6 and 1.7.
 */
static void day_end_queue_reports(const day_end_outcome_t *outcome)
{
    if (outcome->missed_dose &&
        (!report_buffer_service_push_result(REPORT_STATUS_MISSED, outcome->last_intake_index)))
    {
        app_log_error(DAY_END_LOG_TAG, "Missed-dose report could not be queued");
    }
    if (!report_buffer_service_push_day_end())
    {
        app_log_error(DAY_END_LOG_TAG, "Day-end report could not be queued");
    }
}

/*
 * Wait until the BLE thread has sent all buffered reports, at most
 * DAY_END_FLUSH_TIMEOUT_MS. Logs only the number of reports, not their
 * content. Design Document, Chapter 6, Section 6.1, Requirements 1.7, 3.2
 * and 3.5.
 */
static void day_end_wait_for_reports(void)
{
    uint64_t started_ms = day_end_monotonic_ms();
    day_end_flush_status_t status;
    uint32_t pending;

    if (!app_ble_is_connected())
    {
        app_log_warn(DAY_END_LOG_TAG, "No connection: waiting up to five minutes for a reconnect");
    }

    for (;;)
    {
        pending = report_buffer_service_count();
        status = day_end_flush_status(pending, started_ms, day_end_monotonic_ms());
        if (status != DAY_END_FLUSH_WAIT)
        {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(DAY_END_FLUSH_POLL_MS));
    }

    if (status == DAY_END_FLUSH_DONE)
    {
        app_log_info(DAY_END_LOG_TAG, "All reports sent");
    }
    else
    {
        app_log_warn_code(DAY_END_LOG_TAG,
                          "Reports not sent within the timeout and lost, count",
                          (int32_t)pending);
    }
}

/*
 * End-of-day sequence: LED, reports, wait for sending, close BLE, deep
 * sleep until the reset button (EN). A missing outcome is a programming
 * error and is treated as a missed dose without RESULT report (red LED
 * held, fail closed). Never returns.
 * Design Document, Chapter 2, Section 2.2, Chapter 3 (ESP32 flowchart),
 * and Chapter 6, Section 6.1, Requirements 1.6 and 1.7.
 */
void day_end_sequence_run(const day_end_outcome_t *outcome)
{
    esp_err_t result;

    if (outcome == NULL)
    {
        app_log_error(DAY_END_LOG_TAG, "Day end without result: red LED held (fail closed)");
        day_end_set_led(true);
        if (!report_buffer_service_push_day_end())
        {
            app_log_error(DAY_END_LOG_TAG, "Day-end report could not be queued");
        }
    }
    else
    {
        app_log_info(DAY_END_LOG_TAG, "Day end: last intake window checked");
        day_end_set_led(outcome->missed_dose);
        day_end_queue_reports(outcome);
    }

    day_end_wait_for_reports();
    app_ble_close();

    /* Only the reset button (EN) may start the ESP32 again (Req. 1.7). */
    result = esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    if (result != ESP_OK)
    {
        app_log_error_code(DAY_END_LOG_TAG,
                           "Wake-up sources could not be disabled",
                           (int32_t)result);
    }
    app_log_info(DAY_END_LOG_TAG, "Entering deep sleep until the reset button (EN) is pressed");
    /* Let the logging thread print the last lines (at most 500 ms). */
    (void)app_log_flush(DAY_END_LOG_FLUSH_TIMEOUT_MS);
    esp_deep_sleep_start();
}
