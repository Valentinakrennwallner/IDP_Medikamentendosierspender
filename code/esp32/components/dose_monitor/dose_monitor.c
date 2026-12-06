#include "dose_monitor.h"

#include <string.h>

/*
 * Reset all actions to "nothing to do".
 * Design Document, Chapter 3 (ESP32 flowchart).
 */
static void dose_monitor_clear_actions(dose_monitor_actions_t *actions)
{
    (void)memset(actions, 0, sizeof(*actions));
    actions->led = DOSE_MONITOR_LED_OFF;
    actions->result_status = REPORT_STATUS_TAKEN;
    actions->intake_index = REPORT_MESSAGE_NO_INTAKE;
}

/*
 * Filling check (Requirements 2.9, 2.10): the first stable weight is
 * checked at once, after an incorrect filling the next check follows
 * 10 s later. Correct: clear a reported filling error and register the
 * table. Incorrect: report the filling error once.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 2.9 and 2.10.
 */
static void dose_monitor_check_filling(dose_monitor_t *monitor,
                                       uint64_t now_ms,
                                       int32_t weight_milligrams,
                                       dose_monitor_actions_t *actions)
{
    if (monitor->filling_checked && (now_ms < monitor->next_filling_check_ms))
    {
        return;
    }
    monitor->filling_checked = true;
    if (dosing_filling_is_correct(&monitor->table, weight_milligrams))
    {
        if (monitor->filling_error_active)
        {
            monitor->filling_error_active = false;
            actions->filling_error_changed = true;
            actions->filling_error_active = false;
        }
        monitor->state = DOSE_MONITOR_EVALUATING;
        actions->register_table = true;
    }
    else
    {
        if (!monitor->filling_error_active)
        {
            monitor->filling_error_active = true;
            actions->filling_error_changed = true;
            actions->filling_error_active = true;
        }
        monitor->next_filling_check_ms = now_ms + (uint64_t)DOSE_MONITOR_FILLING_RECHECK_MS;
    }
}

/*
 * LED colour of an evaluation result (Table 1, Requirement 1.8).
 * Design Document, Chapter 1, Section 1.2 (Table 1), and Chapter 6,
 * Section 6.1, Requirement 1.8.
 */
static dose_monitor_led_t dose_monitor_led_for(dosing_result_t result)
{
    dose_monitor_led_t led;

    switch (result)
    {
        case DOSING_RESULT_TAKEN:
            led = DOSE_MONITOR_LED_GREEN;
            break;
        case DOSING_RESULT_NOT_YET_TAKEN:
        case DOSING_RESULT_DAY_ENDED_OK:
            led = DOSE_MONITOR_LED_OFF;
            break;
        case DOSING_RESULT_WRONG_AMOUNT_SMALL:
            led = DOSE_MONITOR_LED_BLUE;
            break;
        default:
            /* Wrong amount, missed, unscheduled removal, unexpected
             * increase, day ended with a missed dose. */
            led = DOSE_MONITOR_LED_RED;
            break;
    }
    return led;
}

/*
 * RESULT report of an evaluation result: status and intake index
 * (decisions of task 21: "taken" before the first window is not reported;
 * an unexpected increase before the first window is reported as "wrong
 * amount" for intake 0 until the protocol has an own status). Returns
 * false if no report is due. Design Document, Chapter 6, Section 6.1,
 * Requirement 2.13.
 */
static bool dose_monitor_report_for(dosing_result_t result,
                                    uint8_t intake_index,
                                    report_status_t *status,
                                    uint8_t *index)
{
    bool report = true;

    *index = intake_index;
    switch (result)
    {
        case DOSING_RESULT_TAKEN:
            *status = REPORT_STATUS_TAKEN;
            /* Before the first window no intake is due. */
            report = (intake_index != REPORT_MESSAGE_NO_INTAKE);
            break;
        case DOSING_RESULT_NOT_YET_TAKEN:
            *status = REPORT_STATUS_NOT_YET_TAKEN;
            break;
        case DOSING_RESULT_WRONG_AMOUNT_SMALL:
        case DOSING_RESULT_WRONG_AMOUNT:
            *status = REPORT_STATUS_WRONG_AMOUNT;
            break;
        case DOSING_RESULT_MISSED:
            *status = REPORT_STATUS_MISSED;
            break;
        case DOSING_RESULT_UNSCHEDULED_REMOVAL:
            *status = REPORT_STATUS_UNSCHEDULED_REMOVAL;
            *index = REPORT_MESSAGE_NO_INTAKE;
            break;
        case DOSING_RESULT_UNEXPECTED_INCREASE:
            /* Transition until the protocol has an own status. */
            *status = REPORT_STATUS_WRONG_AMOUNT;
            *index = 0U;
            break;
        default:
            /* Day-end results are reported by the day-end sequence. */
            *status = REPORT_STATUS_TAKEN;
            report = false;
            break;
    }
    return report;
}

/*
 * Evaluate one stable weight against the current row and request the LED
 * and the RESULT report when they change.
 * Design Document, Chapter 3, and Chapter 6, Section 6.1, Requirements 1.8,
 * 2.12 and 2.13.
 */
static void dose_monitor_evaluate(dose_monitor_t *monitor,
                                  uint32_t seconds,
                                  int32_t weight_milligrams,
                                  dose_monitor_actions_t *actions)
{
    dosing_result_t result = DOSING_RESULT_TAKEN;
    dose_monitor_led_t led;
    report_status_t status = REPORT_STATUS_TAKEN;
    uint8_t index = REPORT_MESSAGE_NO_INTAKE;

    if (dosing_evaluate(&monitor->table, seconds, weight_milligrams, &result) != 0)
    {
        return;
    }
    led = dose_monitor_led_for(result);
    if ((!monitor->led_known) || (led != monitor->last_led))
    {
        monitor->led_known = true;
        monitor->last_led = led;
        actions->set_led = true;
        actions->led = led;
    }
    if (dose_monitor_report_for(result, dose_monitor_intake_index(&monitor->table, seconds),
                                &status, &index) &&
        ((!monitor->report_known) || (status != monitor->last_status) ||
         (index != monitor->last_intake_index)))
    {
        monitor->report_known = true;
        monitor->last_status = status;
        monitor->last_intake_index = index;
        actions->report_result = true;
        actions->result_status = status;
        actions->intake_index = index;
    }
}

/*
 * Clear the "no time" indication if it is active.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.3.
 */
static void dose_monitor_clear_no_time(dose_monitor_t *monitor, dose_monitor_actions_t *actions)
{
    if (monitor->no_time_active)
    {
        monitor->no_time_active = false;
        actions->no_time_changed = true;
        actions->no_time_active = false;
    }
}

/*
 * Start waiting for the schedule. Design Document, Chapter 3.
 */
void dose_monitor_init(dose_monitor_t *monitor)
{
    if (monitor != NULL)
    {
        (void)memset(monitor, 0, sizeof(*monitor));
        monitor->state = DOSE_MONITOR_WAIT_SCHEDULE;
        monitor->last_led = DOSE_MONITOR_LED_OFF;
        monitor->last_status = REPORT_STATUS_TAKEN;
        monitor->last_intake_index = REPORT_MESSAGE_NO_INTAKE;
    }
}

/*
 * Build the table from the schedule; the filling check follows.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.5 and 2.11.
 */
bool dose_monitor_set_schedule(dose_monitor_t *monitor, const startup_daily_schedule_t *schedule)
{
    bool accepted = false;

    if ((monitor != NULL) && (schedule != NULL) &&
        (monitor->state == DOSE_MONITOR_WAIT_SCHEDULE) &&
        (dosing_table_create(schedule, &monitor->table) == 0))
    {
        monitor->state = DOSE_MONITOR_FILLING_CHECK;
        monitor->filling_checked = false;
        accepted = true;
    }
    return accepted;
}

/*
 * Process one stable weight. Design Document, Chapter 3, and Chapter 6,
 * Section 6.1, Requirements 1.6 to 1.8, 2.9 to 2.13 and 3.3.
 */
void dose_monitor_on_weight(dose_monitor_t *monitor,
                            uint64_t now_ms,
                            int32_t weight_milligrams,
                            const dose_monitor_clock_t *clock,
                            dose_monitor_actions_t *actions)
{
    if ((monitor == NULL) || (clock == NULL) || (actions == NULL))
    {
        return;
    }
    dose_monitor_clear_actions(actions);

    if (monitor->state == DOSE_MONITOR_FILLING_CHECK)
    {
        dose_monitor_check_filling(monitor, now_ms, weight_milligrams, actions);
    }
    else if (monitor->state == DOSE_MONITOR_EVALUATING)
    {
        if (clock->row_status == WALL_CLOCK_ROW_FOUND)
        {
            dose_monitor_clear_no_time(monitor, actions);
            dose_monitor_evaluate(monitor, clock->seconds_since_local_midnight,
                                  weight_milligrams, actions);
        }
        else if (clock->row_status == WALL_CLOCK_ROW_DAY_ENDED)
        {
            if (day_end_evaluate(&monitor->table, weight_milligrams, &actions->day_end_outcome))
            {
                dose_monitor_clear_no_time(monitor, actions);
                monitor->state = DOSE_MONITOR_DAY_ENDED;
                actions->day_ended = true;
            }
        }
        else if (clock->row_status == WALL_CLOCK_ROW_NO_TIME)
        {
            /* No valid time: suspend the evaluation, flash red (Table 1). */
            if (!monitor->no_time_active)
            {
                monitor->no_time_active = true;
                actions->no_time_changed = true;
                actions->no_time_active = true;
            }
        }
        else
        {
            /* WALL_CLOCK_ROW_NO_TABLE: registration still pending. */
        }
    }
    else
    {
        /* Waiting for the schedule or day ended: nothing to evaluate. */
    }
}

/*
 * The table of expected weights. Design Document, Chapter 6, Section 6.1,
 * Requirement 2.11.
 */
const dosing_table_t *dose_monitor_table(const dose_monitor_t *monitor)
{
    return (monitor != NULL) ? &monitor->table : NULL;
}

/*
 * Current state. Design Document, Chapter 3 (ESP32 flowchart).
 */
dose_monitor_state_t dose_monitor_state(const dose_monitor_t *monitor)
{
    return (monitor != NULL) ? monitor->state : DOSE_MONITOR_WAIT_SCHEDULE;
}

/*
 * Intake index a result at this time refers to: count the window rows up
 * to the current row. Design Document, Chapter 3 (Table 6), and Chapter 6,
 * Section 6.1, Requirement 2.13.
 */
uint8_t dose_monitor_intake_index(const dosing_table_t *table, uint32_t seconds_since_midnight)
{
    const dosing_row_t *row = dosing_table_find_row(table, seconds_since_midnight);
    uint8_t index = REPORT_MESSAGE_NO_INTAKE;

    if (row != NULL)
    {
        uint32_t windows = 0U;
        size_t position;
        bool done = false;

        for (position = 0U; (position < table->row_count) && (!done); position++)
        {
            if (table->rows[position].phase == DOSING_PHASE_INTAKE_WINDOW)
            {
                windows++;
            }
            done = (table->rows[position].from_seconds == row->from_seconds);
        }
        if ((windows > 0U) && (windows <= DOSING_MAX_INTAKES))
        {
            index = (uint8_t)(windows - 1U);
        }
    }
    return index;
}
