#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dose_monitor.h"

/*
 * Host tests for the dose evaluation and intake monitoring logic
 * (components/dose_monitor) with an injected millisecond clock and clock
 * state. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.6 to 1.8, 2.9 to 2.13 and 3.3.
 */

#define HOURS(h) ((uint32_t)(h) * 3600U)
#define MINUTES(m) ((uint32_t)(m) * 60U)

/* 07:00 300 mg, 12:00 500 mg, 18:00 300 mg; total 1100 mg. Rows:
 * 00-07 1100 | 07-08 1100->800 | 08-12 800 | 12-13 800->300 | 13-18 300 |
 * 18-19 300->0. */
static const startup_schedule_entry_t entries[] = {
    {HOURS(7), 300U},
    {HOURS(12), 500U},
    {HOURS(18), 300U},
};
static const startup_daily_schedule_t schedule = {entries, 3U};

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "dose_monitor_test: check failed at line %d\n", line);
    return 1;
}

#define CHECK(condition)           \
    do                             \
    {                              \
        if (!(condition))          \
        {                          \
            return fail(__LINE__); \
        }                          \
    } while (0)

/* True if no action is requested. */
static bool no_actions(const dose_monitor_actions_t *actions)
{
    return !actions->register_table && !actions->filling_error_changed &&
           !actions->no_time_changed && !actions->set_led && !actions->report_result &&
           !actions->day_ended;
}

/* Clock state "row found" at a time of day. */
static dose_monitor_clock_t at(uint32_t seconds)
{
    dose_monitor_clock_t clock = {WALL_CLOCK_ROW_FOUND, seconds};

    return clock;
}

/* Clock state without a row. */
static dose_monitor_clock_t status_only(wall_clock_row_status_t status)
{
    dose_monitor_clock_t clock = {status, 0U};

    return clock;
}

/* Monitor that has passed the filling check and evaluates. */
static int start_evaluating(dose_monitor_t *monitor)
{
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = status_only(WALL_CLOCK_ROW_NO_TABLE);

    dose_monitor_init(monitor);
    CHECK(dose_monitor_set_schedule(monitor, &schedule));
    dose_monitor_on_weight(monitor, 0U, 1100, &clock, &actions);
    CHECK(actions.register_table);
    CHECK(dose_monitor_state(monitor) == DOSE_MONITOR_EVALUATING);
    return 0;
}

/* Check one evaluation step: LED change (or none) and report (or none). */
static int step(dose_monitor_t *monitor, uint32_t seconds, int32_t weight, bool led_expected,
                dose_monitor_led_t led, bool report_expected, report_status_t status,
                uint8_t index)
{
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = at(seconds);

    dose_monitor_on_weight(monitor, 1000U, weight, &clock, &actions);
    CHECK(actions.set_led == led_expected);
    if (led_expected)
    {
        CHECK(actions.led == led);
    }
    CHECK(actions.report_result == report_expected);
    if (report_expected)
    {
        CHECK(actions.result_status == status);
        CHECK(actions.intake_index == index);
    }
    CHECK(!actions.day_ended && !actions.register_table);
    return 0;
}

/* Waiting for the schedule; an invalid schedule is not taken. */
static int test_schedule(void)
{
    static const startup_schedule_entry_t overlap[] = {{HOURS(7), 100U}, {HOURS(7) + 60U, 100U}};
    const startup_daily_schedule_t overlap_schedule = {overlap, 2U};
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = at(HOURS(6));

    dose_monitor_init(&monitor);
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_WAIT_SCHEDULE);
    dose_monitor_on_weight(&monitor, 0U, 1100, &clock, &actions);
    CHECK(no_actions(&actions));
    CHECK(!dose_monitor_set_schedule(&monitor, &overlap_schedule));
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_WAIT_SCHEDULE);
    CHECK(dose_monitor_set_schedule(&monitor, &schedule));
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_FILLING_CHECK);
    CHECK(dose_monitor_table(&monitor)->valid);
    CHECK(dose_monitor_table(&monitor)->total_milligrams == 1100);
    /* Only once. */
    CHECK(!dose_monitor_set_schedule(&monitor, &schedule));
    return 0;
}

/* Requirement 2.9: correct filling within the tolerance, table registered. */
static int test_filling_correct(void)
{
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = status_only(WALL_CLOCK_ROW_NO_TABLE);

    dose_monitor_init(&monitor);
    CHECK(dose_monitor_set_schedule(&monitor, &schedule));
    dose_monitor_on_weight(&monitor, 0U, 1100 + DOSING_TOLERANCE_MILLIGRAMS, &clock, &actions);
    CHECK(actions.register_table && !actions.filling_error_changed);
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_EVALUATING);
    return 0;
}

/* Requirement 2.10: incorrect filling, reported once, recheck every 10 s. */
static int test_filling_incorrect(void)
{
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = status_only(WALL_CLOCK_ROW_NO_TABLE);

    dose_monitor_init(&monitor);
    CHECK(dose_monitor_set_schedule(&monitor, &schedule));
    dose_monitor_on_weight(&monitor, 1000U, 1100 + DOSING_TOLERANCE_MILLIGRAMS + 1, &clock,
                           &actions);
    CHECK(actions.filling_error_changed && actions.filling_error_active);
    CHECK(!actions.register_table);
    /* Correct weight, but the recheck is not due yet (not 1 ms early). */
    dose_monitor_on_weight(&monitor, 5000U, 1100, &clock, &actions);
    CHECK(no_actions(&actions));
    dose_monitor_on_weight(&monitor, 10999U, 1100, &clock, &actions);
    CHECK(no_actions(&actions));
    /* Recheck due, still incorrect: no second report. */
    dose_monitor_on_weight(&monitor, 11000U, 800, &clock, &actions);
    CHECK(no_actions(&actions));
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_FILLING_CHECK);
    /* Next recheck, correct: error cleared once, table registered. */
    dose_monitor_on_weight(&monitor, 21000U, 1100, &clock, &actions);
    CHECK(actions.filling_error_changed && !actions.filling_error_active);
    CHECK(actions.register_table);
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_EVALUATING);
    return 0;
}

/* Requirements 1.8, 2.12, 2.13: a day of results, each reported once. */
static int test_evaluation_day(void)
{
    dose_monitor_t monitor;
    int failures = 0;

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    /* Before the first window: green, "taken" not reported. */
    failures += step(&monitor, HOURS(6), 1100, true, DOSE_MONITOR_LED_GREEN, false,
                     REPORT_STATUS_TAKEN, 0U);
    failures += step(&monitor, HOURS(6) + 1U, 1100, false, DOSE_MONITOR_LED_OFF, false,
                     REPORT_STATUS_TAKEN, 0U);
    /* Window 1: not yet taken (off), then taken (green). */
    failures += step(&monitor, HOURS(7) + MINUTES(10), 1100, true, DOSE_MONITOR_LED_OFF, true,
                     REPORT_STATUS_NOT_YET_TAKEN, 0U);
    failures += step(&monitor, HOURS(7) + MINUTES(20), 800, true, DOSE_MONITOR_LED_GREEN, true,
                     REPORT_STATUS_TAKEN, 0U);
    /* Small deviation (blue), then large (red): one "wrong amount" report. */
    failures += step(&monitor, HOURS(7) + MINUTES(30), 728, true, DOSE_MONITOR_LED_BLUE, true,
                     REPORT_STATUS_WRONG_AMOUNT, 0U);
    failures += step(&monitor, HOURS(7) + MINUTES(31), 500, true, DOSE_MONITOR_LED_RED, false,
                     REPORT_STATUS_WRONG_AMOUNT, 0U);
    failures += step(&monitor, HOURS(7) + MINUTES(32), 800, true, DOSE_MONITOR_LED_GREEN, true,
                     REPORT_STATUS_TAKEN, 0U);
    /* Gap after window 1: still "taken" for intake 0, nothing new. */
    failures += step(&monitor, HOURS(9), 800, false, DOSE_MONITOR_LED_OFF, false,
                     REPORT_STATUS_TAKEN, 0U);
    /* Window 2: not yet taken; window ends: missed (intake 1). */
    failures += step(&monitor, HOURS(12) + MINUTES(30), 800, true, DOSE_MONITOR_LED_OFF, true,
                     REPORT_STATUS_NOT_YET_TAKEN, 1U);
    failures += step(&monitor, HOURS(13) + MINUTES(30), 800, true, DOSE_MONITOR_LED_RED, true,
                     REPORT_STATUS_MISSED, 1U);
    /* Late intake: green, taken for intake 1 (Requirement 2.12). */
    failures += step(&monitor, HOURS(14), 300, true, DOSE_MONITOR_LED_GREEN, true,
                     REPORT_STATUS_TAKEN, 1U);
    /* Unscheduled removal outside a window: red, intake 0xFF. */
    failures += step(&monitor, HOURS(15), 0, true, DOSE_MONITOR_LED_RED, true,
                     REPORT_STATUS_UNSCHEDULED_REMOVAL, REPORT_MESSAGE_NO_INTAKE);
    failures += step(&monitor, HOURS(15) + MINUTES(10), 300, true, DOSE_MONITOR_LED_GREEN, true,
                     REPORT_STATUS_TAKEN, 1U);
    return (failures != 0) ? 1 : 0;
}

/* Decision 6A: an increase before the first window is "wrong amount", 0. */
static int test_unexpected_increase(void)
{
    dose_monitor_t monitor;

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    return step(&monitor, HOURS(6), 1400, true, DOSE_MONITOR_LED_RED, true,
                REPORT_STATUS_WRONG_AMOUNT, 0U);
}

/* Requirements 1.6, 1.7: day end, taken and missed; then nothing more. */
static int test_day_end(void)
{
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t ended = status_only(WALL_CLOCK_ROW_DAY_ENDED);

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    dose_monitor_on_weight(&monitor, 1000U, 0, &ended, &actions);
    CHECK(actions.day_ended);
    CHECK(!actions.day_end_outcome.missed_dose);
    CHECK(actions.day_end_outcome.last_intake_index == 2U);
    CHECK(!actions.report_result && !actions.set_led);
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_DAY_ENDED);
    dose_monitor_on_weight(&monitor, 2000U, 0, &ended, &actions);
    CHECK(no_actions(&actions));

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    dose_monitor_on_weight(&monitor, 1000U, 300, &ended, &actions);
    CHECK(actions.day_ended && actions.day_end_outcome.missed_dose);
    return 0;
}

/* Decision 9A: no valid time suspends the evaluation and flashes, once. */
static int test_no_time(void)
{
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t no_time = status_only(WALL_CLOCK_ROW_NO_TIME);
    dose_monitor_clock_t no_table = status_only(WALL_CLOCK_ROW_NO_TABLE);
    dose_monitor_clock_t found = at(HOURS(6));

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    dose_monitor_on_weight(&monitor, 1000U, 1100, &no_table, &actions);
    CHECK(no_actions(&actions));
    dose_monitor_on_weight(&monitor, 1000U, 1100, &no_time, &actions);
    CHECK(actions.no_time_changed && actions.no_time_active);
    CHECK(!actions.set_led && !actions.report_result);
    dose_monitor_on_weight(&monitor, 2000U, 1100, &no_time, &actions);
    CHECK(no_actions(&actions));
    dose_monitor_on_weight(&monitor, 3000U, 1100, &found, &actions);
    CHECK(actions.no_time_changed && !actions.no_time_active);
    CHECK(actions.set_led && (actions.led == DOSE_MONITOR_LED_GREEN));
    return 0;
}

/* Intake index of a time: own window, previous window, none. */
static int test_intake_index(void)
{
    dose_monitor_t monitor;
    const dosing_table_t *table;

    if (start_evaluating(&monitor) != 0)
    {
        return 1;
    }
    table = dose_monitor_table(&monitor);
    CHECK(dose_monitor_intake_index(table, HOURS(6)) == REPORT_MESSAGE_NO_INTAKE);
    CHECK(dose_monitor_intake_index(table, HOURS(7)) == 0U);
    CHECK(dose_monitor_intake_index(table, HOURS(8)) == 0U);
    CHECK(dose_monitor_intake_index(table, HOURS(12)) == 1U);
    CHECK(dose_monitor_intake_index(table, HOURS(17)) == 1U);
    CHECK(dose_monitor_intake_index(table, HOURS(18) + 1U) == 2U);
    CHECK(dose_monitor_intake_index(table, HOURS(19)) == REPORT_MESSAGE_NO_INTAKE);
    CHECK(dose_monitor_intake_index(NULL, HOURS(7)) == REPORT_MESSAGE_NO_INTAKE);
    return 0;
}

/* Missing arguments change nothing. */
static int test_arguments(void)
{
    dose_monitor_t monitor;
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = at(HOURS(6));

    dose_monitor_init(NULL);
    dose_monitor_init(&monitor);
    CHECK(!dose_monitor_set_schedule(NULL, &schedule));
    CHECK(!dose_monitor_set_schedule(&monitor, NULL));
    dose_monitor_on_weight(NULL, 0U, 0, &clock, &actions);
    dose_monitor_on_weight(&monitor, 0U, 0, NULL, &actions);
    dose_monitor_on_weight(&monitor, 0U, 0, &clock, NULL);
    CHECK(dose_monitor_table(NULL) == NULL);
    CHECK(dose_monitor_state(NULL) == DOSE_MONITOR_WAIT_SCHEDULE);
    CHECK(dose_monitor_state(&monitor) == DOSE_MONITOR_WAIT_SCHEDULE);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_schedule();
    failures += test_filling_correct();
    failures += test_filling_incorrect();
    failures += test_evaluation_day();
    failures += test_unexpected_increase();
    failures += test_day_end();
    failures += test_no_time();
    failures += test_intake_index();
    failures += test_arguments();

    if (failures != 0)
    {
        (void)fprintf(stderr, "dose_monitor_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("dose_monitor_test: all tests passed\n");
    return EXIT_SUCCESS;
}
