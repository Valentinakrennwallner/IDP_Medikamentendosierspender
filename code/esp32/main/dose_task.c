/*
 * Dose-evaluation thread of the ESP32 (task 21), priority "high" (Table 2,
 * APP_TASK_PRIORITY_EVALUATION).
 *
 * 1. Wait until the schedule source delivers the day's schedule (first valid
 *    STARTUP message, task 18).
 * 2. For every stable weight from the weight-measurement thread
 *    (weight_task_get_stable()): components/dose_monitor decides, this
 *    thread carries out the actions:
 *    - register the table of expected weights with the clock,
 *    - LED through app_led (fault indications and result colour),
 *    - FAULT "filling error" and RESULT reports into the report buffer,
 *    - at the day end: stop the measurement and run the end-of-day
 *      sequence (main/day_end_sequence.c, deep sleep).
 *
 * During a sensor fault no stable weight arrives, so the evaluation is
 * suspended (Requirement 2.6). Neither weights, the schedule, times nor the
 * results are logged (Design Document, Chapter 6, Section 6.2,
 * Requirement 4.4).
 */
#include "dose_task.h"

#include <string.h>

#include "app_led.h"
#include "app_tasks.h"
#include "day_end.h"
#include "day_end_sequence.h"
#include "dose_monitor.h"
#include "app_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "report_buffer_service.h"
#include "wall_clock_service.h"
#include "weight_task.h"

static const char *DOSE_TASK_LOG_TAG = "dose_task";

/* Wait for a stable weight (also the poll interval for the schedule). */
#define DOSE_TASK_WAIT_MS UINT32_C(1000)

static dose_monitor_t evaluation_monitor;
static dose_task_schedule_fn schedule_source = NULL;
static TaskHandle_t dose_task_handle = NULL;

/*
 * Monotonic time in milliseconds since boot from esp_timer.
 * Design Document, Chapter 2, Section 2.2 (esp_timer).
 */
static uint64_t dose_task_monotonic_ms(void)
{
    int64_t now_us = esp_timer_get_time();

    return (uint64_t)now_us / UINT64_C(1000);
}

/*
 * LED colour of the evaluation for app_led.
 * Design Document, Chapter 1, Section 1.2 (Table 1).
 */
static led_status_t dose_task_led(dose_monitor_led_t led)
{
    led_status_t colour;

    switch (led)
    {
        case DOSE_MONITOR_LED_GREEN:
            colour = LED_STATUS_GREEN;
            break;
        case DOSE_MONITOR_LED_BLUE:
            colour = LED_STATUS_BLUE;
            break;
        case DOSE_MONITOR_LED_RED:
            colour = LED_STATUS_RED;
            break;
        default:
            colour = LED_STATUS_OFF;
            break;
    }
    return colour;
}

/*
 * Take the schedule from the source once it is available and build the
 * table. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.5 and 2.11.
 */
static void dose_task_take_schedule(void)
{
    startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
    startup_daily_schedule_t schedule;
    size_t count = 0U;

    if (schedule_source(entries, DOSING_MAX_INTAKES, &count))
    {
        schedule.entries = entries;
        schedule.entry_count = count;
        if (dose_monitor_set_schedule(&evaluation_monitor, &schedule))
        {
            app_log_info(DOSE_TASK_LOG_TAG, "Schedule available: filling check");
        }
        else
        {
            app_log_error(DOSE_TASK_LOG_TAG, "Schedule not usable for the table");
        }
    }
    (void)memset(entries, 0, sizeof(entries));
}

/*
 * Carry out the actions of one stable weight.
 * Design Document, Chapter 3, and Chapter 6, Section 6.1, Requirements 1.6,
 * 1.7, 1.8, 2.10, 2.11 and 2.13.
 */
static void dose_task_apply(const dose_monitor_actions_t *actions)
{
    if (actions->filling_error_changed)
    {
        if (actions->filling_error_active)
        {
            app_log_warn(DOSE_TASK_LOG_TAG,
                         "Filling incorrect: red LED flashing, recheck every ten seconds");
        }
        else
        {
            app_log_info(DOSE_TASK_LOG_TAG, "Filling correct again");
        }
        app_led_set_filling_error(actions->filling_error_active);
        if (!report_buffer_service_push_fault(REPORT_STATUS_FILLING_ERROR,
                                              actions->filling_error_active
                                                  ? REPORT_FAULT_ACTIVE
                                                  : REPORT_FAULT_CLEARED))
        {
            app_log_error(DOSE_TASK_LOG_TAG, "Filling report could not be queued");
        }
    }
    if (actions->register_table)
    {
        if (wall_clock_service_set_table(dose_monitor_table(&evaluation_monitor)))
        {
            app_log_info(DOSE_TASK_LOG_TAG,
                         "Filling correct: table registered, evaluation started");
        }
        else
        {
            app_log_error(DOSE_TASK_LOG_TAG, "Table could not be registered: no evaluation");
        }
    }
    if (actions->no_time_changed)
    {
        if (actions->no_time_active)
        {
            app_log_warn(DOSE_TASK_LOG_TAG,
                         "No valid time: evaluation suspended, red LED flashing");
        }
        app_led_set_no_time(actions->no_time_active);
    }
    if (actions->set_led)
    {
        app_led_set_result(dose_task_led(actions->led));
    }
    if (actions->report_result)
    {
        if (report_buffer_service_push_result(actions->result_status, actions->intake_index))
        {
            app_log_info(DOSE_TASK_LOG_TAG, "Dose result changed: reported");
        }
        else
        {
            app_log_error(DOSE_TASK_LOG_TAG, "Result report could not be queued");
        }
    }
    if (actions->day_ended)
    {
        weight_task_stop();
        day_end_sequence_run(&actions->day_end_outcome);
    }
}

/*
 * Process one stable weight: convert it to milligrams, read the clock and
 * pass both to dose_monitor. An implausible weight is skipped.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 2.12 and 2.13.
 */
static void dose_task_process(const weight_task_sample_t *sample)
{
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock;
    dosing_row_t row;
    wall_clock_time_t now;
    int32_t weight_milligrams = 0;

    if (!day_end_grams_to_milligrams(sample->weight_grams, &weight_milligrams))
    {
        return;
    }
    clock.row_status = wall_clock_service_current_row(&row);
    clock.seconds_since_local_midnight = 0U;
    if (clock.row_status == WALL_CLOCK_ROW_FOUND)
    {
        if (wall_clock_service_now(&now))
        {
            clock.seconds_since_local_midnight = now.seconds_since_local_midnight;
        }
        else
        {
            clock.row_status = WALL_CLOCK_ROW_NO_TIME;
        }
    }
    dose_monitor_on_weight(&evaluation_monitor, dose_task_monotonic_ms(), weight_milligrams, &clock,
                           &actions);
    dose_task_apply(&actions);
}

/*
 * Body of the dose-evaluation thread: take the schedule, then process every
 * stable weight. Never returns (the day end ends in deep sleep).
 * Design Document, Chapter 2, Section 2.3 (Table 2, priority high).
 */
static void dose_task_main(void *argument)
{
    weight_task_sample_t sample;

    (void)argument;
    for (;;)
    {
        /* Without a schedule the weight is taken from the mailbox but not used. */
        if (weight_task_get_stable(&sample, DOSE_TASK_WAIT_MS) &&
            (dose_monitor_state(&evaluation_monitor) != DOSE_MONITOR_WAIT_SCHEDULE))
        {
            dose_task_process(&sample);
        }
        if (dose_monitor_state(&evaluation_monitor) == DOSE_MONITOR_WAIT_SCHEDULE)
        {
            dose_task_take_schedule();
        }
    }
}

/*
 * Start the dose-evaluation thread. Design Document, Chapter 2,
 * Section 2.3 (Table 2), and Chapter 3 (ESP32 flowchart).
 */
esp_err_t dose_task_start(dose_task_schedule_fn get_schedule)
{
    if (get_schedule == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (dose_task_handle != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    schedule_source = get_schedule;
    dose_monitor_init(&evaluation_monitor);
    if (xTaskCreate(dose_task_main, "dose", APP_TASK_STACK_EVALUATION_BYTES, NULL,
                    APP_TASK_PRIORITY_EVALUATION, &dose_task_handle) != pdPASS)
    {
        dose_task_handle = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
