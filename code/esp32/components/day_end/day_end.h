#ifndef DAY_END_H
#define DAY_END_H

/*
 * End of the day on the ESP32 as pure logic without hardware dependencies:
 * the check of the last intake window (Requirement 1.6) and the decision
 * how long to wait for the buffered reports before deep sleep
 * (Requirement 1.7). The ESP32 sequence that uses it (stop measuring, LED,
 * reports, BLE, deep sleep) is in main/day_end_sequence.c.
 *
 * Design Document, Chapter 1, Section 1.2, Chapter 3 (ESP32 flowchart),
 * and Chapter 6, Section 6.1, Requirements 1.6, 1.7 and 3.5.
 */

#include <stdbool.h>
#include <stdint.h>

#include "dosing.h"

/*
 * Longest wait for the buffered reports (missed dose, DAY_END and older
 * reports) to be sent before deep sleep. Not specified in the Design
 * Document; agreed by the group: 5 min. Reports still unsent afterwards are
 * lost (RAM only): the red LED keeps showing a missed dose locally, and
 * without DAY_END the Raspberry Pi alerts after 2 min (Requirement 3.5).
 */
#define DAY_END_FLUSH_TIMEOUT_MS UINT32_C(300000)

/* Plausible range of a weight for the day-end check (Requirement 2.3). */
#define DAY_END_MINIMUM_MILLIGRAMS INT32_C(-5000)
#define DAY_END_MAXIMUM_MILLIGRAMS ((int32_t)DOSING_MAX_TOTAL_MILLIGRAMS)

/* Result of the check of the last intake window. */
typedef struct
{
    /* True if the weight does not correspond to W_after of the last window. */
    bool missed_dose;
    /* Intake index (0-based) of the last intake, for the RESULT report. */
    uint8_t last_intake_index;
} day_end_outcome_t;

/* Result of day_end_flush_status(). */
typedef enum
{
    /* Reports are still waiting and the timeout has not expired. */
    DAY_END_FLUSH_WAIT = 0,
    /* All reports were sent: go to deep sleep. */
    DAY_END_FLUSH_DONE = 1,
    /* Timeout expired with unsent reports: go to deep sleep anyway. */
    DAY_END_FLUSH_TIMED_OUT = 2
} day_end_flush_status_t;

/*
 * Convert a stable weight in grams into milligrams (rounded to the nearest
 * milligram) for the comparison with the table of expected weights.
 * Returns false and leaves *milligrams unchanged for a value that is not
 * finite or lies outside DAY_END_MINIMUM/MAXIMUM_MILLIGRAMS, or on a missing
 * argument. Design Document, Chapter 6, Section 6.1, Requirements 1.6 and
 * 2.3.
 */
bool day_end_grams_to_milligrams(float weight_grams, int32_t *milligrams);

/*
 * Check of the last intake window: compare the weight with W_after of the
 * last window within DOSING_TOLERANCE_MILLIGRAMS (dosing_evaluate() at the
 * day end) and find the intake index of the last intake. Returns false and
 * leaves *outcome unchanged for a missing or invalid table or a missing
 * argument. Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirement 1.6.
 */
bool day_end_evaluate(const dosing_table_t *table,
                      int32_t weight_milligrams,
                      day_end_outcome_t *outcome);

/*
 * Decide whether to keep waiting for the buffered reports before deep
 * sleep: DONE when no report is pending, TIMED_OUT once
 * DAY_END_FLUSH_TIMEOUT_MS have passed since started_ms (also if the
 * monotonic time lies before started_ms, so the wait always ends),
 * otherwise WAIT. Design Document, Chapter 6, Section 6.1, Requirements 1.7,
 * 3.2 and 3.5.
 */
day_end_flush_status_t day_end_flush_status(uint32_t pending_reports,
                                            uint64_t started_ms,
                                            uint64_t now_ms);

#endif
