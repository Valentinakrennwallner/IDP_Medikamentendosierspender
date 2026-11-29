/*
 * Weight-measurement thread of the ESP32 (task 21, measurement part).
 *
 * A periodic esp_timer only notifies the thread (Design Document, Chapter 2,
 * Section 2.3); the thread measures with weight_measure(), passes the
 * result to weight_monitor (stability window, sensor-fault state, 5 g
 * reference) and publishes each new stable weight in a one-element mailbox
 * queue for the dose evaluation.
 *
 * The esp_timer callback runs in the esp_timer task (ESP_TIMER_TASK), not
 * in an interrupt; it does nothing but notify, as Section 2.3 requires of
 * the interrupt routine.
 *
 * The intake window comes from the ESP32 clock (components/wall_clock,
 * task 20); without a valid time or table it is "no window" (fail closed).
 *
 * Sensor-fault start and end are queued as FAULT reports in the report
 * buffer (components/report_buffer, task 15); the BLE thread sends them
 * (tasks 18 and 19).
 *
 * Day end (task 16): the first stable weight measured once the clock reports
 * the end of the last intake window is checked against W_after of that
 * window (components/day_end); then the thread stops its timer and runs the
 * end-of-day sequence (main/day_end_sequence.c), which ends in deep sleep.
 * During a sensor fault no stable weight exists, so the day end waits in the
 * 10 s recheck until valid values return. The check runs here because the
 * dose-evaluation thread does not exist yet; in task 21 the call can move
 * into the dose-evaluation thread.
 *
 * Still open in task 21: dose evaluation (dosing_evaluate() as consumer of
 * weight_task_get_stable(); it also registers the table with the clock and
 * queues the RESULT reports).
 *
 * Weights are health data and are never logged (Design Document, Chapter 6,
 * Section 6.2, Requirement 4.4).
 */
#include "weight_task.h"

#include <stddef.h>

#include "app_tasks.h"
#include "day_end.h"
#include "day_end_sequence.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "led_status.h"
#include "report_buffer_service.h"
#include "wall_clock_service.h"
#include "weight_monitor.h"

static const char *WEIGHT_TASK_LOG_TAG = "weight_task";

static weight_calibration_t task_calibration;
static weight_monitor_t task_monitor;
static QueueHandle_t stable_weight_mailbox = NULL;
static TaskHandle_t weight_task_handle = NULL;
static esp_timer_handle_t period_timer = NULL;
/* Copy of the registered table for the day-end check (too large for the stack). */
static dosing_table_t day_end_table;
/* The failed day-end check is logged only once, not every cycle. */
static bool day_end_error_logged = false;

/*
 * Whether an intake window is active, for the 5 g change check of
 * weight_measure(): asks the ESP32 clock with the registered table of
 * expected weights. Without a valid time ("no time", Requirement 3.3),
 * without a registered table or after the day end the result is "no
 * window" (fail closed), so every weight change above 5 g counts as a
 * sensor fault. Design Document, Chapter 6, Section 6.1, Requirements 2.4,
 * 2.11 and 3.3.
 */
static bool weight_task_intake_window_active(void)
{
    return wall_clock_service_intake_window_active();
}

/*
 * Report the start of a sensor fault to the Raspberry Pi: queue a FAULT
 * report (REPORT_STATUS_SENSOR_FAULT, active) in the report buffer, which
 * sends it now or after the reconnect, and log it without health data.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6 and 3.2.
 */
static void weight_task_report_sensor_fault(void)
{
    ESP_LOGW(WEIGHT_TASK_LOG_TAG, "Sensor fault: evaluation suspended, rechecking every 10 s");
    if (!report_buffer_service_push_fault(REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_ACTIVE))
    {
        ESP_LOGE(WEIGHT_TASK_LOG_TAG, "Sensor fault report could not be queued");
    }
}

/*
 * Report that valid values have returned after a sensor fault: queue a
 * FAULT report (REPORT_STATUS_SENSOR_FAULT, cleared) and log that the
 * evaluation resumes. No weight is logged (Requirement 4.4).
 * Design Document, Chapter 6, Section 6.1, Requirements 2.7 and 3.2.
 */
static void weight_task_report_sensor_recovered(void)
{
    ESP_LOGI(WEIGHT_TASK_LOG_TAG, "Sensor recovered: evaluation resumed");
    if (!report_buffer_service_push_fault(REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_CLEARED))
    {
        ESP_LOGE(WEIGHT_TASK_LOG_TAG, "Sensor recovery report could not be queued");
    }
}

/*
 * Apply the LED change requested by weight_monitor: flashing red when a
 * sensor fault starts, off when valid values return (the dose evaluation
 * sets the LED again later). Design Document, Chapter 2, Section 2.1 (LED
 * status display), and Chapter 6, Section 6.1, Requirement 2.6.
 */
static void weight_task_apply_led(weight_monitor_led_t led_request)
{
    esp_err_t result = ESP_OK;

    if (led_request == WEIGHT_MONITOR_LED_FAULT_FLASH)
    {
        result = led_status_set(LED_STATUS_FAULT_FLASH);
    }
    else if (led_request == WEIGHT_MONITOR_LED_OFF)
    {
        result = led_status_set(LED_STATUS_OFF);
    }
    else
    {
        /* WEIGHT_MONITOR_LED_NONE: keep the current LED state. */
    }

    if (result != ESP_OK)
    {
        ESP_LOGE(WEIGHT_TASK_LOG_TAG, "LED update failed: %s", esp_err_to_name(result));
    }
}

/*
 * Timer callback of the measurement period: only notifies the
 * weight-measurement thread. Design Document, Chapter 2, Section 2.3.
 */
static void weight_task_timer_callback(void *argument)
{
    (void)argument;
    if (weight_task_handle != NULL)
    {
        (void)xTaskNotifyGive(weight_task_handle);
    }
}

/*
 * Stop the periodic measurement timer before the end-of-day sequence and
 * empty the stable-weight mailbox: no measurements are performed any more
 * (Requirement 1.7). A failure is logged; the sequence ends in deep sleep
 * anyway. Design Document, Chapter 2, Section 2.2 (esp_timer), and
 * Chapter 6, Section 6.1, Requirement 1.7.
 */
static void weight_task_stop_measurement(void)
{
    esp_err_t result = esp_timer_stop(period_timer);

    if (result == ESP_OK)
    {
        result = esp_timer_delete(period_timer);
    }
    if (result == ESP_OK)
    {
        period_timer = NULL;
    }
    else
    {
        ESP_LOGE(WEIGHT_TASK_LOG_TAG, "Measurement timer could not be stopped: %s",
                 esp_err_to_name(result));
    }
    (void)xQueueReset(stable_weight_mailbox);
}

/*
 * Day end: if the clock reports that the last intake window has ended,
 * check the stable weight against W_after of that window, stop measuring
 * and run the end-of-day sequence, which does not return (deep sleep).
 * Returns false if the day has not ended. If the check cannot be made
 * (no table copy, implausible weight, invalid table), an error is logged
 * once and true is returned without a result: the thread keeps measuring
 * and no evaluation is invented. This call may move into the
 * dose-evaluation thread in task 21.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 1.6 and 1.7.
 */
static bool weight_task_handle_day_end(float stable_weight_grams)
{
    dosing_row_t row;
    day_end_outcome_t outcome;
    int32_t weight_milligrams = 0;

    if (wall_clock_service_current_row(&row) != WALL_CLOCK_ROW_DAY_ENDED)
    {
        return false;
    }
    if ((!wall_clock_service_get_table(&day_end_table)) ||
        (!day_end_grams_to_milligrams(stable_weight_grams, &weight_milligrams)) ||
        (!day_end_evaluate(&day_end_table, weight_milligrams, &outcome)))
    {
        if (!day_end_error_logged)
        {
            ESP_LOGE(WEIGHT_TASK_LOG_TAG, "Day-end check not possible: still measuring");
            day_end_error_logged = true;
        }
        return true;
    }

    weight_task_stop_measurement();
    day_end_sequence_run(&outcome);
    return true;
}

/*
 * One measurement cycle: measure if due (every period, every 10 s during a
 * sensor fault), update the fault state and the stability window, set the
 * LED, report a new fault and publish a new stable weight. When a fault
 * starts the mailbox is emptied so no weight from before the fault is used.
 * After the day end the stable weight goes to the day-end check instead of
 * the mailbox. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.6, 1.7 and 2.4 to 2.7.
 */
static void weight_task_cycle(uint64_t now_ms)
{
    weight_measurement_t measurement = {0, 0.0F};
    weight_monitor_output_t output;
    weight_measure_status_t status;
    weight_task_sample_t sample;
    float previous_weight_grams = 0.0F;
    bool has_previous;

    if (!weight_monitor_measurement_due(&task_monitor, now_ms))
    {
        return;
    }

    has_previous = weight_monitor_previous_weight(&task_monitor, &previous_weight_grams);
    status = weight_measure(&task_calibration, weight_task_intake_window_active(),
                            has_previous, previous_weight_grams, &measurement);
    if (!weight_monitor_process(&task_monitor, status, &measurement, now_ms, &output))
    {
        return;
    }

    if (output.report_sensor_fault)
    {
        (void)xQueueReset(stable_weight_mailbox);
        weight_task_report_sensor_fault();
    }
    if (output.sensor_recovered)
    {
        weight_task_report_sensor_recovered();
    }
    weight_task_apply_led(output.led_request);

    if (output.stable_weight_available &&
        (!weight_task_handle_day_end(output.stable_weight_grams)))
    {
        sample.weight_grams = output.stable_weight_grams;
        sample.measured_at_ms = now_ms;
        (void)xQueueOverwrite(stable_weight_mailbox, &sample);
    }
}

/*
 * Body of the weight-measurement thread: wait for the period notification,
 * read the monotonic clock and run one measurement cycle. Never returns.
 * Design Document, Chapter 2, Section 2.3 (Table 2, priority high).
 */
static void weight_task_main(void *argument)
{
    int64_t now_us;

    (void)argument;
    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        now_us = esp_timer_get_time();
        weight_task_cycle((uint64_t)now_us / UINT64_C(1000));
    }
}

/*
 * Initialise the HX711 and start the periodic measurement timer and the
 * weight-measurement thread with the loaded calibration. Must be called
 * only once, after a valid calibration was loaded from NVS (Requirement
 * 2.8). Design Document, Chapter 2, Sections 2.1 and 2.3.
 */
esp_err_t weight_task_start(const weight_calibration_t *calibration)
{
    const esp_timer_create_args_t timer_args = {
        .callback = weight_task_timer_callback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "weight_period",
        .skip_unhandled_events = true,
    };
    esp_err_t result;

    if (calibration == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (weight_task_handle != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (weight_init() != WEIGHT_RESULT_OK)
    {
        return ESP_FAIL;
    }

    task_calibration = *calibration;
    weight_monitor_init(&task_monitor);

    stable_weight_mailbox = xQueueCreate(1U, sizeof(weight_task_sample_t));
    if (stable_weight_mailbox == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(weight_task_main, "weight", APP_TASK_STACK_WEIGHT_BYTES, NULL,
                    APP_TASK_PRIORITY_WEIGHT, &weight_task_handle) != pdPASS)
    {
        weight_task_handle = NULL;
        return ESP_ERR_NO_MEM;
    }

    result = esp_timer_create(&timer_args, &period_timer);
    if (result == ESP_OK)
    {
        result = esp_timer_start_periodic(period_timer,
                                          (uint64_t)WEIGHT_TASK_PERIOD_MS * UINT64_C(1000));
    }
    return result;
}

/*
 * Interface for the dose evaluation (still open in task 21): wait at most
 * timeout_ms for the newest stable weight and remove it from the mailbox.
 * Returns false on timeout, before weight_task_start() or on a missing
 * argument. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirement 2.6.
 */
bool weight_task_get_stable(weight_task_sample_t *sample, uint32_t timeout_ms)
{
    bool received = false;

    if ((sample != NULL) && (stable_weight_mailbox != NULL))
    {
        received = (xQueueReceive(stable_weight_mailbox, sample, pdMS_TO_TICKS(timeout_ms)) ==
                    pdTRUE);
    }
    return received;
}
