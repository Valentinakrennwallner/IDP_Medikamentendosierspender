#ifndef NTP_CLOCK_H
#define NTP_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Platform callbacks of time_sync for the Raspberry Pi: the system clock is
 * kept synchronised by the NTP service of the operating system (chrony on
 * Ubuntu Server); this module only asks the Linux kernel whether the clock
 * is synchronised, the same source that `timedatectl` shows as
 * "System clock synchronized".
 * Design Document, Chapter 2, Section 2.1 (intake schedule and time
 * control) and Chapter 6, Section 6.1, Requirements 1.1-1.3.
 */

/* Earliest accepted time: 2026-01-01T00:00:00Z (same as the ESP32). */
#define NTP_CLOCK_MINIMUM_UNIX_SECONDS INT64_C(1767225600)
/*
 * Largest accepted maximum error. The kernel reports 16 s (NTP_PHASE_LIMIT)
 * when no NTP service has set the clock; an NTP service keeps it far below.
 */
#define NTP_CLOCK_MAXIMUM_ERROR_MICROSECONDS 16000000L

/* State of the kernel clock as returned by ntp_adjtime() and clock_gettime(). */
typedef struct
{
    /* Return value of ntp_adjtime() (TIME_OK ... TIME_ERROR, or -1). */
    int clock_state;
    /* struct timex member status (STA_* flags). */
    int status_flags;
    /* struct timex member maxerror in microseconds. */
    long maximum_error_microseconds;
    /* CLOCK_REALTIME in seconds. */
    int64_t realtime_seconds;
} ntp_clock_sample_t;

/*
 * Decide from a sample whether the clock is NTP-synchronised: no error
 * state, STA_UNSYNC cleared, maximum error below the limit and a plausible
 * time. Writes the time on success. Pure function for the host tests.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1.
 */
bool ntp_clock_evaluate(const ntp_clock_sample_t *sample, int64_t *unix_time);

/*
 * time_sync_ops_t.request_sync: the NTP service of the operating system
 * synchronises continuously, so an attempt is the check made by
 * ntp_clock_read_synchronized_time(); always returns 0. context is unused.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1.
 */
int ntp_clock_request_sync(void *context);

/*
 * time_sync_ops_t.read_synchronized_time: read the kernel clock state and
 * the system time; returns 0 and the time only if the clock is synchronised.
 * context is unused.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1 and 1.4.
 */
int ntp_clock_read_synchronized_time(void *context, int64_t *unix_time);

#endif
