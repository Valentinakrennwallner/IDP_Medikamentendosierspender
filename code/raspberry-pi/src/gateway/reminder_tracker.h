#ifndef REMINDER_TRACKER_H
#define REMINDER_TRACKER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../schedule/schedule.h"

/*
 * Decides when a Telegram reminder is due (Requirement 1.11). The gateway
 * passes the synchronised Unix time about once per second; the tracker
 * converts it into Austrian local time (CET/CEST, the same rule as the
 * ESP32, wall_clock_local_time()) and reports each intake time exactly once
 * when the local time passes it.
 * - The first time after a start or after a period without valid time only
 *   sets the starting point: reminders that fell into the gap are not sent
 *   late (no reminders without valid time, Requirement 1.2).
 * - The time running back by up to one day (NTP correction) never repeats
 *   a reminder: the tracker waits until the time has passed the previous
 *   check again.
 * - A jump of more than one day (forwards or back) restarts the tracking.
 * Design Document, Chapter 3 (Raspberry Pi flowchart, "Intake time
 * reached?"), and Chapter 6, Section 6.1, Requirements 1.2 and 1.11.
 */
typedef struct
{
    bool active;
    /* Local day (days since 1970-01-01) of previous_seconds. */
    uint32_t local_day;
    /* Local time of day of the previous check, 0 ... 86399. */
    uint32_t previous_seconds;
} reminder_tracker_t;

/*
 * Forget the previous check (start, or time no longer valid).
 * Design Document, Chapter 6, Section 6.1, Requirement 1.2.
 */
void reminder_tracker_reset(reminder_tracker_t *tracker);

/*
 * Report the next intake whose time lies after the previous check and not
 * after now_unix. Returns true and *intake_index for one due intake; call
 * again with the same time until it returns false, so several intakes
 * passed at once are each reported once, in time order. A time that cannot
 * be converted resets the tracker and returns false.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.11.
 */
bool reminder_tracker_next_due(reminder_tracker_t *tracker, const schedule_t *schedule,
                               int64_t now_unix, size_t *intake_index);

#endif
