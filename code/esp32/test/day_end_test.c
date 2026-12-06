#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "day_end.h"

/*
 * Host tests for the day-end logic (components/day_end): the check of the
 * last intake window against W_after with DOSING_TOLERANCE_MILLIGRAMS, the
 * intake index of the last intake, the conversion of the stable weight to
 * milligrams, and the 5 min wait for the buffered reports before deep
 * sleep. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.6, 1.7 and 3.5.
 */

#define HOURS(h) ((uint32_t)(h) * 3600U)

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "day_end_test: check failed at line %d\n", line);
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

/* Three intakes: 07:00 300 mg, 12:00 500 mg, 18:00 250 mg (total 1050 mg). */
static const startup_schedule_entry_t three_entries[] = {
    {HOURS(7), 300U},
    {HOURS(12), 500U},
    {HOURS(18), 250U},
};
static const startup_daily_schedule_t three_schedule = {three_entries, 3U};

/* One intake at 20:00 with 5000 mg (the hardware-test schedule). */
static const startup_schedule_entry_t one_entry[] = {
    {HOURS(20), 5000U},
};
static const startup_daily_schedule_t one_schedule = {one_entry, 1U};

/* Outcome with marker values, to detect whether it was written. */
static day_end_outcome_t untouched_outcome(void)
{
    day_end_outcome_t outcome;

    outcome.missed_dose = true;
    outcome.last_intake_index = 0xAAU;
    return outcome;
}

/*
 * Requirement 1.6: W_after of the last window is 0 mg (all doses taken);
 * the boundaries of DOSING_TOLERANCE_MILLIGRAMS decide taken or missed.
 */
static int test_last_window_taken_and_missed(void)
{
    dosing_table_t table;
    day_end_outcome_t outcome;
    const int32_t tolerance = DOSING_TOLERANCE_MILLIGRAMS;

    CHECK(dosing_table_create(&three_schedule, &table) == 0);

    outcome = untouched_outcome();
    CHECK(day_end_evaluate(&table, 0, &outcome));
    CHECK(!outcome.missed_dose);
    CHECK(outcome.last_intake_index == 2U);

    outcome = untouched_outcome();
    CHECK(day_end_evaluate(&table, tolerance, &outcome));
    CHECK(!outcome.missed_dose);
    outcome = untouched_outcome();
    CHECK(day_end_evaluate(&table, -tolerance, &outcome));
    CHECK(!outcome.missed_dose);

    /* Last dose still in the container. */
    outcome = untouched_outcome();
    CHECK(day_end_evaluate(&table, 250, &outcome));
    CHECK(outcome.missed_dose);
    CHECK(outcome.last_intake_index == 2U);

    /* Just outside the tolerance, above and below. */
    CHECK(day_end_evaluate(&table, tolerance + 1, &outcome));
    CHECK(outcome.missed_dose);
    CHECK(day_end_evaluate(&table, -(tolerance + 1), &outcome));
    CHECK(outcome.missed_dose);
    return 0;
}

/* Requirement 1.6 with a single intake (index 0) and a non-zero W_before. */
static int test_single_intake(void)
{
    dosing_table_t table;
    day_end_outcome_t outcome = untouched_outcome();

    CHECK(dosing_table_create(&one_schedule, &table) == 0);
    CHECK(day_end_evaluate(&table, 0, &outcome));
    CHECK(!outcome.missed_dose);
    CHECK(outcome.last_intake_index == 0U);

    CHECK(day_end_evaluate(&table, 5000, &outcome));
    CHECK(outcome.missed_dose);
    CHECK(outcome.last_intake_index == 0U);
    return 0;
}

/* Sixteen back-to-back intakes (no gap rows): index 15. */
static int test_maximum_intakes(void)
{
    startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
    startup_daily_schedule_t schedule = {entries, DOSING_MAX_INTAKES};
    dosing_table_t table;
    day_end_outcome_t outcome = untouched_outcome();
    uint32_t index;

    for (index = 0U; index < DOSING_MAX_INTAKES; index++)
    {
        entries[index].intake_time_seconds = HOURS(6U + index);
        entries[index].target_weight_milligrams = 100U;
    }
    CHECK(dosing_table_create(&schedule, &table) == 0);
    CHECK(day_end_evaluate(&table, 0, &outcome));
    CHECK(!outcome.missed_dose);
    CHECK(outcome.last_intake_index == (uint8_t)(DOSING_MAX_INTAKES - 1U));
    return 0;
}

/* An invalid or damaged table gives no result and leaves the outcome alone. */
static int test_invalid_table(void)
{
    dosing_table_t table;
    day_end_outcome_t outcome = untouched_outcome();

    CHECK(dosing_table_create(&three_schedule, &table) == 0);
    CHECK(!day_end_evaluate(NULL, 0, &outcome));
    CHECK(!day_end_evaluate(&table, 0, NULL));

    table.valid = false;
    CHECK(!day_end_evaluate(&table, 0, &outcome));

    CHECK(dosing_table_create(&three_schedule, &table) == 0);
    table.row_count = 0U;
    CHECK(!day_end_evaluate(&table, 0, &outcome));

    CHECK(dosing_table_create(&three_schedule, &table) == 0);
    table.row_count = DOSING_MAX_ROWS + 1U;
    CHECK(!day_end_evaluate(&table, 0, &outcome));

    /* The last row must be an intake window. */
    CHECK(dosing_table_create(&three_schedule, &table) == 0);
    table.rows[table.row_count - 1U].phase = DOSING_PHASE_OUTSIDE_WINDOW;
    CHECK(!day_end_evaluate(&table, 0, &outcome));

    CHECK(outcome.missed_dose);
    CHECK(outcome.last_intake_index == 0xAAU);
    return 0;
}

/* Stable weight in grams to milligrams: rounding, range, non-finite values. */
static int test_grams_to_milligrams(void)
{
    int32_t milligrams = 12345;

    CHECK(day_end_grams_to_milligrams(0.0F, &milligrams));
    CHECK(milligrams == 0);
    CHECK(day_end_grams_to_milligrams(8.495F, &milligrams));
    CHECK(milligrams == 8495);
    CHECK(day_end_grams_to_milligrams(0.0204F, &milligrams));
    CHECK(milligrams == 20);
    CHECK(day_end_grams_to_milligrams(-0.0206F, &milligrams));
    CHECK(milligrams == -21);
    CHECK(day_end_grams_to_milligrams(-5.0F, &milligrams));
    CHECK(milligrams == -5000);
    CHECK(day_end_grams_to_milligrams(100.0F, &milligrams));
    CHECK(milligrams == 100000);

    milligrams = 12345;
    CHECK(!day_end_grams_to_milligrams(-5.01F, &milligrams));
    CHECK(!day_end_grams_to_milligrams(100.01F, &milligrams));
    CHECK(!day_end_grams_to_milligrams(NAN, &milligrams));
    CHECK(!day_end_grams_to_milligrams(INFINITY, &milligrams));
    CHECK(!day_end_grams_to_milligrams(-INFINITY, &milligrams));
    CHECK(milligrams == 12345);
    CHECK(!day_end_grams_to_milligrams(1.0F, NULL));
    return 0;
}

/* Requirements 1.7 and 3.5: wait for the reports, at most 5 min. */
static int test_flush_wait(void)
{
    const uint64_t start = UINT64_C(1000000);
    const uint64_t timeout = (uint64_t)DAY_END_FLUSH_TIMEOUT_MS;

    CHECK(DAY_END_FLUSH_TIMEOUT_MS == UINT32_C(300000));

    /* Nothing pending: sleep at once, also after the timeout. */
    CHECK(day_end_flush_status(0U, start, start) == DAY_END_FLUSH_DONE);
    CHECK(day_end_flush_status(0U, start, start + timeout + 1U) == DAY_END_FLUSH_DONE);

    /* Reports pending: wait until the timeout, not 1 ms early. */
    CHECK(day_end_flush_status(2U, start, start) == DAY_END_FLUSH_WAIT);
    CHECK(day_end_flush_status(2U, start, start + timeout - 1U) == DAY_END_FLUSH_WAIT);
    CHECK(day_end_flush_status(2U, start, start + timeout) == DAY_END_FLUSH_TIMED_OUT);
    CHECK(day_end_flush_status(1U, start, start + (10U * timeout)) == DAY_END_FLUSH_TIMED_OUT);

    /* Sent during the wait: done. */
    CHECK(day_end_flush_status(0U, start, start + 5000U) == DAY_END_FLUSH_DONE);

    /* A monotonic time before the start ends the wait (it never hangs). */
    CHECK(day_end_flush_status(1U, start, start - 1U) == DAY_END_FLUSH_TIMED_OUT);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_last_window_taken_and_missed();
    failures += test_single_intake();
    failures += test_maximum_intakes();
    failures += test_invalid_table();
    failures += test_grams_to_milligrams();
    failures += test_flush_wait();

    if (failures != 0)
    {
        (void)fprintf(stderr, "day_end_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("day_end_test: all tests passed\n");
    return EXIT_SUCCESS;
}
