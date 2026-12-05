/*
 * _POSIX_C_SOURCE is set by CMake (target_compile_definitions) for
 * clock_gettime(), so this file needs no reserved-macro #define
 * (MISRA C:2012 Rule 21.1). <time.h> is used under the record
 * "Required deviation: Rule 21.10" in docs/misra-deviations.md.
 */
#include "ntp_clock.h"

#include <stddef.h>
#include <sys/timex.h>
#include <time.h>

/*
 * Accept the clock only if the kernel reports no error state, the NTP
 * service has cleared STA_UNSYNC, the maximum error is below the limit and
 * the time is not before 2026.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1.
 */
bool ntp_clock_evaluate(const ntp_clock_sample_t *sample, int64_t *unix_time)
{
    bool synchronised = false;

    if ((sample != NULL) && (unix_time != NULL))
    {
        synchronised = (sample->clock_state >= 0) && (sample->clock_state != TIME_ERROR) &&
                       ((sample->status_flags & STA_UNSYNC) == 0) &&
                       (sample->maximum_error_microseconds >= 0L) &&
                       (sample->maximum_error_microseconds < NTP_CLOCK_MAXIMUM_ERROR_MICROSECONDS) &&
                       (sample->realtime_seconds >= NTP_CLOCK_MINIMUM_UNIX_SECONDS);
        if (synchronised)
        {
            *unix_time = sample->realtime_seconds;
        }
    }

    return synchronised;
}

/*
 * The NTP service runs on its own; there is nothing to start here.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1.
 */
int ntp_clock_request_sync(void *context)
{
    (void)context;
    return 0;
}

/*
 * Query the kernel with ntp_adjtime() (modes 0: read only, nothing is
 * changed) and read CLOCK_REALTIME, then evaluate the sample.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1 and 1.4.
 */
int ntp_clock_read_synchronized_time(void *context, int64_t *unix_time)
{
    struct timex kernel_clock = {0};
    struct timespec now = {0};
    ntp_clock_sample_t sample;
    int result = -1;

    (void)context;
    if (unix_time != NULL)
    {
        kernel_clock.modes = 0U;
        sample.clock_state = ntp_adjtime(&kernel_clock);
        sample.status_flags = kernel_clock.status;
        sample.maximum_error_microseconds = kernel_clock.maxerror;
        if (clock_gettime(CLOCK_REALTIME, &now) == 0)
        {
            sample.realtime_seconds = (int64_t)now.tv_sec;
            if (ntp_clock_evaluate(&sample, unix_time))
            {
                result = 0;
            }
        }
    }

    return result;
}
