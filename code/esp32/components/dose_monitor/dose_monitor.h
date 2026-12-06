#ifndef DOSE_MONITOR_H
#define DOSE_MONITOR_H

/*
 * Dose evaluation and intake monitoring of the ESP32 (task 21) as pure
 * logic without hardware or FreeRTOS dependencies, unit-tested on the host.
 * The dose-evaluation thread (main/dose_task.c) passes in the schedule, the
 * stable weights, the monotonic time and the state of the clock, and
 * carries out the requested actions (dose_monitor_actions_t).
 *
 * Sequence (Design Document, Chapter 3, ESP32 flowchart):
 * 1. Wait for the schedule (first valid STARTUP message, task 18).
 * 2. Filling check against the sum of the day's target weights
 *    (Requirements 2.9, 2.10): if incorrect, flashing red and FAULT
 *    "filling error" (reported only on change), recheck every 10 s.
 * 3. Table of expected weights (Requirement 2.11), registered with the
 *    clock by the caller.
 * 4. Evaluation of every stable weight against the current row
 *    (Requirements 1.8, 2.12, 2.13): LED colour and RESULT report, each
 *    only when it changes.
 * 5. Day end (Requirements 1.6, 1.7) through components/day_end.
 *
 * Design Document, Chapter 2, Section 2.1 (dose evaluation and intake
 * monitoring), Chapter 3, and Chapter 6, Section 6.1, Requirements 1.6 to
 * 1.8 and 2.9 to 2.13.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "day_end.h"
#include "dosing.h"
#include "report_message.h"
#include "startup_message.h"
#include "wall_clock.h"

/* Recheck interval of an incorrect filling (Requirement 2.10). */
#define DOSE_MONITOR_FILLING_RECHECK_MS UINT32_C(10000)

typedef enum
{
    DOSE_MONITOR_WAIT_SCHEDULE = 0,
    DOSE_MONITOR_FILLING_CHECK = 1,
    DOSE_MONITOR_EVALUATING = 2,
    DOSE_MONITOR_DAY_ENDED = 3
} dose_monitor_state_t;

/* LED colour of an evaluation result (Design Document, Table 1). */
typedef enum
{
    DOSE_MONITOR_LED_OFF = 0,
    DOSE_MONITOR_LED_GREEN = 1,
    DOSE_MONITOR_LED_BLUE = 2,
    DOSE_MONITOR_LED_RED = 3
} dose_monitor_led_t;

/* State of the clock for one stable weight, read by the caller. */
typedef struct
{
    /* Result of wall_clock_service_current_row(). */
    wall_clock_row_status_t row_status;
    /* Local time of day; only used with WALL_CLOCK_ROW_FOUND. */
    uint32_t seconds_since_local_midnight;
} dose_monitor_clock_t;

/* Actions the caller must carry out after a call (all false = nothing). */
typedef struct
{
    /* Register dose_monitor_table() with the clock (Requirement 2.11). */
    bool register_table;
    /* Filling-error indication and FAULT report changed (Req. 2.10). */
    bool filling_error_changed;
    bool filling_error_active;
    /* "No time" indication changed (Requirement 3.3, Table 1). */
    bool no_time_changed;
    bool no_time_active;
    /* New LED colour of the evaluation. */
    bool set_led;
    dose_monitor_led_t led;
    /* New RESULT report (Requirement 2.13). */
    bool report_result;
    report_status_t result_status;
    uint8_t intake_index;
    /* The last intake window has ended: run the day-end sequence. */
    bool day_ended;
    day_end_outcome_t day_end_outcome;
} dose_monitor_actions_t;

typedef struct
{
    dose_monitor_state_t state;
    dosing_table_t table;
    bool filling_error_active;
    bool filling_checked;
    uint64_t next_filling_check_ms;
    bool no_time_active;
    bool led_known;
    dose_monitor_led_t last_led;
    bool report_known;
    report_status_t last_status;
    uint8_t last_intake_index;
} dose_monitor_t;

/*
 * Start in the state "wait for the schedule". Design Document, Chapter 3
 * (ESP32 flowchart).
 */
void dose_monitor_init(dose_monitor_t *monitor);

/*
 * Take the schedule of the first valid STARTUP message and build the table
 * of expected weights; the filling check follows with the next stable
 * weight. Returns false and stays waiting for an invalid schedule, in any
 * other state or on a missing argument. Design Document, Chapter 6,
 * Section 6.1, Requirements 1.5 and 2.11.
 */
bool dose_monitor_set_schedule(dose_monitor_t *monitor, const startup_daily_schedule_t *schedule);

/*
 * Process one stable weight (milligrams) and fill *actions: filling check,
 * evaluation or day end, depending on the state. Design Document,
 * Chapter 3, and Chapter 6, Section 6.1, Requirements 1.6 to 1.8 and 2.9 to
 * 2.13.
 */
void dose_monitor_on_weight(dose_monitor_t *monitor,
                            uint64_t now_ms,
                            int32_t weight_milligrams,
                            const dose_monitor_clock_t *clock,
                            dose_monitor_actions_t *actions);

/*
 * The table of expected weights (valid from DOSE_MONITOR_FILLING_CHECK on;
 * it stays unchanged afterwards, as wall_clock_service_set_table()
 * requires). NULL on a missing argument. Design Document, Chapter 6,
 * Section 6.1, Requirement 2.11.
 */
const dosing_table_t *dose_monitor_table(const dose_monitor_t *monitor);

/*
 * Current state (DOSE_MONITOR_WAIT_SCHEDULE on a missing argument).
 * Design Document, Chapter 3 (ESP32 flowchart).
 */
dose_monitor_state_t dose_monitor_state(const dose_monitor_t *monitor);

/*
 * Intake index (0-based, schedule order) a result at this time refers to:
 * the window's own intake inside a window, the intake of the previous
 * window in a gap row, REPORT_MESSAGE_NO_INTAKE before the first window,
 * after the last window or on a missing argument. Design Document,
 * Chapter 3 (Table 6), and Chapter 6, Section 6.1, Requirement 2.13.
 */
uint8_t dose_monitor_intake_index(const dosing_table_t *table, uint32_t seconds_since_midnight);

#endif
