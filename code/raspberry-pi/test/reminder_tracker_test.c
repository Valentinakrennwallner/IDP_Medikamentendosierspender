#include "../src/gateway/reminder_tracker.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Report a failed check with its line number and return 1. */
static int check_failed(int line)
{
    (void)fprintf(stderr, "reminder_tracker_test: check failed at line %d\n", line);
    return 1;
}

#define CHECK(condition)                    \
    do                                      \
    {                                       \
        if (!(condition))                   \
        {                                   \
            return check_failed(__LINE__);  \
        }                                   \
    } while (0)

/* Local midnight (Austria) of 2026-01-15 (CET, UTC+1) and 2026-07-15 (CEST, UTC+2). */
#define WINTER_DAY INT64_C(1768431600)
#define SUMMER_DAY INT64_C(1784066400)
#define DAY_SECONDS INT64_C(86400)

static int64_t at(int64_t day, int64_t hours, int64_t minutes, int64_t seconds)
{
    return day + (hours * INT64_C(3600)) + (minutes * INT64_C(60)) + seconds;
}

/* A schedule with the given intake times (only times matter here). */
static void make_schedule(schedule_t *schedule, const uint32_t *times, size_t count)
{
    size_t index;

    (void)memset(schedule, 0, sizeof(*schedule));
    for (index = 0U; index < count; index++)
    {
        schedule->intakes[index].time_seconds = times[index];
    }
    schedule->intake_count = count;
}

/* Number of reminders due at now; the indices are written in order. */
static size_t collect(reminder_tracker_t *tracker, const schedule_t *schedule, int64_t now,
                      size_t *indices, size_t capacity)
{
    size_t count = 0U;
    size_t index = 0U;

    while ((count < capacity) && reminder_tracker_next_due(tracker, schedule, now, &index))
    {
        indices[count] = index;
        count++;
    }
    return count;
}

/* Requirement 1.11: each intake time is reported once when it is passed. */
static int test_reminder_once_at_intake_time(void)
{
    static const uint32_t times[] = {8U * 3600U, 20U * 3600U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 2U);
    reminder_tracker_reset(&tracker);
    /* The first valid time only sets the starting point. */
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 59, 58), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 59, 59), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 8, 0, 0), indices, 4U) == 1U);
    CHECK(indices[0] == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 8, 0, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 8, 0, 1), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 19, 59, 59), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 20, 0, 3), indices, 4U) == 1U);
    CHECK(indices[0] == 1U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 23, 0, 0), indices, 4U) == 0U);
    /* Next day: the first intake again. */
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 8, 0, 0), indices, 4U) ==
          1U);
    CHECK(indices[0] == 0U);
    return 0;
}

/* Several intakes passed in one step are each reported once, in order. */
static int test_several_due_in_order(void)
{
    static const uint32_t times[] = {8U * 3600U, (8U * 3600U) + 1U, 9U * 3600U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 3U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 0, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 9, 30, 0), indices, 4U) == 3U);
    CHECK((indices[0] == 0U) && (indices[1] == 1U) && (indices[2] == 2U));
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 9, 30, 0), indices, 4U) == 0U);
    return 0;
}

/* Passing midnight: the rest of the old day first, then the new day. */
static int test_midnight_order(void)
{
    static const uint32_t times[] = {(0U * 3600U) + 300U, (23U * 3600U) + 1800U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 2U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 23, 0, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 10, 0), indices, 4U) ==
          2U);
    CHECK((indices[0] == 1U) && (indices[1] == 0U));
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 10, 1), indices, 4U) ==
          0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 23, 30, 0), indices, 4U) ==
          1U);
    CHECK(indices[0] == 1U);
    /* An intake exactly at midnight; NTP then moves the time back across it. */
    {
        static const uint32_t midnight[] = {0U, 60U};

        make_schedule(&schedule, midnight, 2U);
        reminder_tracker_reset(&tracker);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 23, 59, 59), indices, 4U) == 0U);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 0, 0), indices,
                      4U) == 1U);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 0, 10), indices,
                      4U) == 0U);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 23, 59, 55), indices, 4U) == 0U);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 0, 5), indices,
                      4U) == 0U);
        CHECK(collect(&tracker, &schedule, at(WINTER_DAY + DAY_SECONDS, 0, 1, 0), indices,
                      4U) == 1U);
        CHECK(indices[0] == 1U);
    }
    return 0;
}

/* NTP moves the time back: a reminder is never repeated. */
static int test_time_back_no_repeat(void)
{
    static const uint32_t times[] = {8U * 3600U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 1U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 59, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 8, 0, 30), indices, 4U) == 1U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 59, 50), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 8, 0, 10), indices, 4U) == 0U);
    /* Back across midnight to the previous day. */
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY - DAY_SECONDS, 7, 59, 0), indices, 4U) ==
          0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY - DAY_SECONDS, 8, 0, 0), indices, 4U) ==
          1U);
    return 0;
}

/*
 * Requirement 1.2: without valid time there are no reminders, and no
 * reminder that fell into the gap is sent late. A jump of more than a day
 * also restarts.
 */
static int test_gap_without_time(void)
{
    static const uint32_t times[] = {8U * 3600U, 12U * 3600U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 2U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 7, 0, 0), indices, 4U) == 0U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 9, 0, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 12, 0, 0), indices, 4U) == 1U);
    CHECK(indices[0] == 1U);
    /* A time before 2026 cannot be converted: reset. */
    CHECK(collect(&tracker, &schedule, INT64_C(1000), indices, 4U) == 0U);
    CHECK(!tracker.active);
    /* More than a day later: restart, nothing late. */
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY, 13, 0, 0), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + (2 * DAY_SECONDS), 13, 0, 0), indices,
                  4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + (2 * DAY_SECONDS), 13, 0, 1), indices,
                  4U) == 0U);
    /* Just over one day later (next day, later time of day): also restart. */
    CHECK(collect(&tracker, &schedule, at(WINTER_DAY + (3 * DAY_SECONDS), 14, 0, 0), indices,
                  4U) == 0U);
    return 0;
}

/* The intake times are Austrian local time, also in summer (CEST). */
static int test_local_time_summer(void)
{
    static const uint32_t times[] = {8U * 3600U};
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t indices[4];

    make_schedule(&schedule, times, 1U);
    reminder_tracker_reset(&tracker);
    CHECK(collect(&tracker, &schedule, at(SUMMER_DAY, 7, 59, 59), indices, 4U) == 0U);
    CHECK(collect(&tracker, &schedule, at(SUMMER_DAY, 8, 0, 0), indices, 4U) == 1U);
    return 0;
}

/* Missing arguments and an empty schedule report nothing. */
static int test_invalid_arguments(void)
{
    schedule_t schedule;
    reminder_tracker_t tracker;
    size_t index = 0U;

    make_schedule(&schedule, NULL, 0U);
    reminder_tracker_reset(&tracker);
    reminder_tracker_reset(NULL);
    CHECK(!reminder_tracker_next_due(NULL, &schedule, at(WINTER_DAY, 8, 0, 0), &index));
    CHECK(!reminder_tracker_next_due(&tracker, NULL, at(WINTER_DAY, 8, 0, 0), &index));
    CHECK(!reminder_tracker_next_due(&tracker, &schedule, at(WINTER_DAY, 8, 0, 0), NULL));
    CHECK(!reminder_tracker_next_due(&tracker, &schedule, at(WINTER_DAY, 8, 0, 0), &index));
    CHECK(!reminder_tracker_next_due(&tracker, &schedule, at(WINTER_DAY, 9, 0, 0), &index));
    return 0;
}

/* Run the reminder tracker tests on the host. */
int main(void)
{
    if ((test_reminder_once_at_intake_time() != 0) || (test_several_due_in_order() != 0) ||
        (test_midnight_order() != 0) || (test_time_back_no_repeat() != 0) ||
        (test_gap_without_time() != 0) || (test_local_time_summer() != 0) ||
        (test_invalid_arguments() != 0))
    {
        (void)fputs("reminder tracker tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("reminder tracker tests passed");
    return EXIT_SUCCESS;
}
