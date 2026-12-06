#include "reminder_tracker.h"

#include "wall_clock.h"

/*
 * Forget the previous check, so the next valid time only sets the starting
 * point. Design Document, Chapter 6, Section 6.1, Requirement 1.2.
 */
void reminder_tracker_reset(reminder_tracker_t *tracker)
{
    if (tracker != NULL)
    {
        tracker->active = false;
        tracker->local_day = 0U;
        tracker->previous_seconds = 0U;
    }
}

/*
 * Seconds from the local time now back to the previous check, or 0 if now
 * is not before it. Design Document, Chapter 6, Section 6.1,
 * Requirement 1.11.
 */
static int64_t reminder_tracker_seconds_back(const reminder_tracker_t *tracker,
                                             const wall_clock_time_t *now)
{
    int64_t previous = ((int64_t)tracker->local_day * (int64_t)SCHEDULE_SECONDS_PER_DAY) +
                       (int64_t)tracker->previous_seconds;
    int64_t current = ((int64_t)now->local_day * (int64_t)SCHEDULE_SECONDS_PER_DAY) +
                      (int64_t)now->seconds_since_local_midnight;

    return (current < previous) ? (previous - current) : 0;
}

/*
 * True if the interval from the previous check to now can be searched for
 * due intakes: the same local day, or the next local day with now before
 * the previous time of day (passing midnight, less than one day).
 * Design Document, Chapter 6, Section 6.1, Requirement 1.11.
 */
static bool reminder_tracker_interval_valid(const reminder_tracker_t *tracker,
                                            const wall_clock_time_t *now)
{
    bool same_day = (now->local_day == tracker->local_day);
    bool next_day = (tracker->local_day < UINT32_MAX) &&
                    (now->local_day == (tracker->local_day + 1U)) &&
                    (now->seconds_since_local_midnight < tracker->previous_seconds);

    return same_day || next_day;
}

/*
 * Find the first intake (in time order) whose time lies in
 * [from_seconds, to_seconds]. Returns false if there is none.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.11.
 */
static bool reminder_tracker_find(const schedule_t *schedule, uint32_t from_seconds,
                                  uint32_t to_seconds, size_t *intake_index)
{
    bool found = false;
    size_t index;

    for (index = 0U; (index < schedule->intake_count) && !found; index++)
    {
        uint32_t intake_seconds = schedule->intakes[index].time_seconds;

        if ((intake_seconds >= from_seconds) && (intake_seconds <= to_seconds))
        {
            *intake_index = index;
            found = true;
        }
    }

    return found;
}

/*
 * Report the next due intake once and move the previous check forward:
 * to the intake time if one is due, otherwise to now. Past midnight, the
 * rest of the previous day is checked before the new day.
 * Design Document, Chapter 3 (Raspberry Pi flowchart, "Intake time
 * reached?"), and Chapter 6, Section 6.1, Requirements 1.2 and 1.11.
 */
bool reminder_tracker_next_due(reminder_tracker_t *tracker, const schedule_t *schedule,
                               int64_t now_unix, size_t *intake_index)
{
    wall_clock_time_t now;
    bool due = false;

    if ((tracker == NULL) || (schedule == NULL) || (intake_index == NULL))
    {
        /* Nothing to check. */
    }
    else if (!wall_clock_local_time(now_unix, &now))
    {
        reminder_tracker_reset(tracker);
    }
    else if (tracker->active && (reminder_tracker_seconds_back(tracker, &now) > 0) &&
             (reminder_tracker_seconds_back(tracker, &now) <=
              (int64_t)SCHEDULE_SECONDS_PER_DAY))
    {
        /* Time ran back (NTP correction): wait until it passes the previous
         * check again, so no reminder is repeated. */
    }
    else if (!tracker->active || !reminder_tracker_interval_valid(tracker, &now))
    {
        /* Start, or a jump of more than a day. */
        tracker->active = true;
        tracker->local_day = now.local_day;
        tracker->previous_seconds = now.seconds_since_local_midnight;
    }
    else if ((now.local_day != tracker->local_day) &&
             reminder_tracker_find(schedule, tracker->previous_seconds + 1U,
                                   SCHEDULE_SECONDS_PER_DAY - 1U, intake_index))
    {
        /* Rest of the previous day. */
        tracker->previous_seconds = schedule->intakes[*intake_index].time_seconds;
        due = true;
    }
    else
    {
        uint32_t from_seconds = (now.local_day != tracker->local_day)
                                    ? 0U
                                    : (tracker->previous_seconds + 1U);

        tracker->local_day = now.local_day;
        if (reminder_tracker_find(schedule, from_seconds, now.seconds_since_local_midnight,
                                  intake_index))
        {
            tracker->previous_seconds = schedule->intakes[*intake_index].time_seconds;
            due = true;
        }
        else
        {
            tracker->previous_seconds = now.seconds_since_local_midnight;
        }
    }

    return due;
}
