#include "day_end.h"

#include <math.h>
#include <stddef.h>

/*
 * Convert a stable weight in grams into milligrams, rounded to the nearest
 * milligram; false for a non-finite or implausible value.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.6 and 2.3.
 */
bool day_end_grams_to_milligrams(float weight_grams, int32_t *milligrams)
{
    bool converted = false;

    if ((milligrams != NULL) && (isfinite(weight_grams) != 0))
    {
        float scaled = weight_grams * 1000.0F;

        if ((scaled >= (float)DAY_END_MINIMUM_MILLIGRAMS) &&
            (scaled <= (float)DAY_END_MAXIMUM_MILLIGRAMS))
        {
            /* Within +-100000, so the rounded value fits into int32_t. */
            *milligrams = (int32_t)roundf(scaled);
            converted = true;
        }
    }
    return converted;
}

/*
 * Count the intake-window rows of the table; the last intake has the index
 * count - 1. Returns false unless the table ends with an intake window and
 * holds 1 to DOSING_MAX_INTAKES windows (as built by dosing_table_create()).
 * Design Document, Chapter 3 (Table 6), and Chapter 6, Section 6.1,
 * Requirement 2.11.
 */
static bool day_end_last_intake_index(const dosing_table_t *table, uint8_t *index)
{
    bool found = false;

    if ((table->row_count > 0U) && (table->row_count <= DOSING_MAX_ROWS) &&
        (table->rows[table->row_count - 1U].phase == DOSING_PHASE_INTAKE_WINDOW))
    {
        size_t row;
        uint32_t window_count = 0U;

        for (row = 0U; row < table->row_count; row++)
        {
            if (table->rows[row].phase == DOSING_PHASE_INTAKE_WINDOW)
            {
                window_count++;
            }
        }
        if ((window_count > 0U) && (window_count <= DOSING_MAX_INTAKES))
        {
            *index = (uint8_t)(window_count - 1U);
            found = true;
        }
    }
    return found;
}

/*
 * Check of the last intake window at the day end: dosing_evaluate() at
 * day_end_seconds compares the weight with W_after of the last window
 * (DOSING_RESULT_DAY_ENDED_OK or DOSING_RESULT_DAY_ENDED_MISSED). The day
 * end is passed explicitly, because the day may also have ended by a change
 * to a later local day (time after midnight). Design Document, Chapter 3
 * (ESP32 flowchart), and Chapter 6, Section 6.1, Requirement 1.6.
 */
bool day_end_evaluate(const dosing_table_t *table,
                      int32_t weight_milligrams,
                      day_end_outcome_t *outcome)
{
    dosing_result_t result = DOSING_RESULT_DAY_ENDED_MISSED;
    uint8_t index = 0U;
    bool evaluated = false;

    if ((table != NULL) && (outcome != NULL) && table->valid &&
        day_end_last_intake_index(table, &index) &&
        (dosing_evaluate(table, table->day_end_seconds, weight_milligrams, &result) == 0))
    {
        if ((result == DOSING_RESULT_DAY_ENDED_OK) || (result == DOSING_RESULT_DAY_ENDED_MISSED))
        {
            outcome->missed_dose = (result == DOSING_RESULT_DAY_ENDED_MISSED);
            outcome->last_intake_index = index;
            evaluated = true;
        }
    }
    return evaluated;
}

/*
 * Decide whether to keep waiting for the buffered reports before deep
 * sleep (all sent, timeout expired, or wait). Design Document, Chapter 6,
 * Section 6.1, Requirements 1.7, 3.2 and 3.5.
 */
day_end_flush_status_t day_end_flush_status(uint32_t pending_reports,
                                            uint64_t started_ms,
                                            uint64_t now_ms)
{
    day_end_flush_status_t status;

    if (pending_reports == 0U)
    {
        status = DAY_END_FLUSH_DONE;
    }
    else if ((now_ms < started_ms) ||
             ((now_ms - started_ms) >= (uint64_t)DAY_END_FLUSH_TIMEOUT_MS))
    {
        status = DAY_END_FLUSH_TIMED_OUT;
    }
    else
    {
        status = DAY_END_FLUSH_WAIT;
    }
    return status;
}
