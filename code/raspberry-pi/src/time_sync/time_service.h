#ifndef TIME_SERVICE_H
#define TIME_SERVICE_H

#include "time_sync.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Runs the time synchronisation policy of time_sync in its own thread
 * (start-up, every 60 min, retries after 30 s and 5 min, alert after three
 * failures) and gives other threads a locked view of the time. The last
 * valid time is loaded at start, saved after every successful
 * synchronisation and at stop (Requirement 4.10).
 * Design Document, Chapter 2, Section 2.1 (intake schedule and time
 * control, Telegram connection), Chapter 6, Section 6.1, Requirements
 * 1.1-1.4, and Section 6.2, Requirement 4.10.
 *
 * The ops of time_sync are called with the internal lock held: the alert
 * callback (send_unavailable_alert) must not block and must not call a
 * time_service function (it should only queue the Telegram warning).
 */

/* Longest path of the last-valid-time file, including NUL. */
#define TIME_SERVICE_PATH_CAPACITY 256U

typedef struct
{
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    time_sync_service_t sync;
    char last_valid_path[TIME_SERVICE_PATH_CAPACITY];
    uint32_t next_delay_seconds;
    uint32_t completed_steps;
    bool initialised;
    bool thread_running;
    bool stop_requested;
} time_service_t;

/*
 * Prepare the service with the platform callbacks (ntp_clock and the alert)
 * and the path of the last-valid-time file, and load that file if it
 * exists (a missing file is not an error: there is no saved time yet).
 * Returns 0 on success, -1 on invalid arguments or if the lock cannot be
 * created.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1, and Section 6.2,
 * Requirement 4.10.
 */
int time_service_init(time_service_t *service, const time_sync_ops_t *ops,
                      const char *last_valid_path);

/*
 * Run one synchronisation attempt now (also used by the thread) and save
 * the last valid time after a successful one. *next_delay_seconds (may be
 * NULL) receives the delay before the next attempt. Returns the result of
 * time_sync_step().
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.3.
 */
int time_service_step(time_service_t *service, uint32_t *next_delay_seconds);

/*
 * Start the thread that calls time_service_step() at once and then after
 * each returned delay. Returns 0 on success.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.3.
 */
int time_service_start(time_service_t *service);

/*
 * Stop and join the thread (wakes it from its wait at once) and save the
 * last valid time. Safe to call if the thread was never started.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
void time_service_stop(time_service_t *service);

/*
 * Release the lock and condition variable after time_service_stop().
 */
void time_service_destroy(time_service_t *service);

/*
 * True while the time is synchronised and operation is not stopped; the
 * gateway must not send a schedule or reminders otherwise (Requirement 1.2).
 * Writes the current time when true (unix_time may be NULL).
 * Design Document, Chapter 6, Section 6.1, Requirements 1.2 and 1.4.
 */
bool time_service_get_time(time_service_t *service, int64_t *unix_time);

/*
 * Time for the Telegram certificate check: the synchronised time, or the
 * last valid time before the first synchronisation. Returns 0 on success.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
int time_service_get_certificate_time(time_service_t *service, int64_t *unix_time);

/* Number of completed synchronisation attempts (for tests and status). */
uint32_t time_service_completed_steps(time_service_t *service);

#endif
