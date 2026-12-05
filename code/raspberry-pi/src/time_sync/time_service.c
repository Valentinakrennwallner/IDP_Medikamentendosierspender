/*
 * _POSIX_C_SOURCE is set by CMake (target_compile_definitions) for
 * clock_gettime() and pthread_condattr_setclock(), so this file needs no
 * reserved-macro #define (MISRA C:2012 Rule 21.1). <time.h> is used under
 * the record "Required deviation: Rule 21.10" in docs/misra-deviations.md.
 */
#include "time_service.h"

#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

#define TIME_SERVICE_NANOSECONDS_PER_SECOND 1000000000L

/*
 * Save the last valid time if one is known. A failed save is not fatal:
 * the next successful synchronisation or the stop tries again.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
static void time_service_save_locked(const time_service_t *service)
{
    if (service->sync.has_last_valid_time)
    {
        (void)time_sync_save_last_valid_time(&service->sync, service->last_valid_path);
    }
}

/*
 * Prepare lock, condition variable (monotonic clock, so a time correction
 * by NTP does not change the waiting time) and synchronisation state.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.1, and Section 6.2,
 * Requirement 4.10.
 */
int time_service_init(time_service_t *service, const time_sync_ops_t *ops,
                      const char *last_valid_path)
{
    pthread_condattr_t attributes;
    int result = -1;

    if ((service != NULL) && (ops != NULL) && (last_valid_path != NULL) &&
        (last_valid_path[0] != '\0') &&
        (strlen(last_valid_path) < TIME_SERVICE_PATH_CAPACITY))
    {
        (void)memset(service, 0, sizeof(*service));
        (void)memcpy(service->last_valid_path, last_valid_path, strlen(last_valid_path) + 1U);
        if ((time_sync_init(&service->sync, ops) == 0) &&
            (pthread_condattr_init(&attributes) == 0))
        {
            if ((pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) == 0) &&
                (pthread_cond_init(&service->wake, &attributes) == 0))
            {
                if (pthread_mutex_init(&service->lock, NULL) == 0)
                {
                    /* A missing file only means that no time was saved yet. */
                    (void)time_sync_load_last_valid_time(&service->sync, last_valid_path);
                    service->initialised = true;
                    result = 0;
                }
                else
                {
                    (void)pthread_cond_destroy(&service->wake);
                }
            }
            (void)pthread_condattr_destroy(&attributes);
        }
    }

    return result;
}

/*
 * One synchronisation attempt under the lock; the last valid time is saved
 * after every successful one, so it survives a power loss.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.3, and
 * Section 6.2, Requirement 4.10.
 */
int time_service_step(time_service_t *service, uint32_t *next_delay_seconds)
{
    uint32_t delay = 0U;
    int result = -1;

    if ((service != NULL) && service->initialised)
    {
        (void)pthread_mutex_lock(&service->lock);
        result = time_sync_step(&service->sync, &delay);
        if (service->sync.has_synchronized_time && !service->sync.operation_stopped)
        {
            time_service_save_locked(service);
        }
        service->next_delay_seconds = delay;
        service->completed_steps++;
        (void)pthread_mutex_unlock(&service->lock);
        if (next_delay_seconds != NULL)
        {
            *next_delay_seconds = delay;
        }
    }

    return result;
}

/*
 * Thread body: one attempt, then wait for the returned delay or a stop
 * request, measured on the monotonic clock.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.3.
 */
static void *time_service_thread(void *argument)
{
    time_service_t *service = argument;
    bool stop = false;

    while (!stop)
    {
        uint32_t delay = TIME_SYNC_RETRY_SECONDS;
        struct timespec deadline = {0};

        (void)time_service_step(service, &delay);
        (void)pthread_mutex_lock(&service->lock);
        if (clock_gettime(CLOCK_MONOTONIC, &deadline) == 0)
        {
            int wait_result = 0;

            deadline.tv_sec += (time_t)delay;
            while (!service->stop_requested && (wait_result != ETIMEDOUT))
            {
                wait_result = pthread_cond_timedwait(&service->wake, &service->lock, &deadline);
                if ((wait_result != 0) && (wait_result != ETIMEDOUT))
                {
                    /* Unexpected wait error: try again after the delay. */
                    wait_result = ETIMEDOUT;
                }
            }
        }
        else
        {
            /* No monotonic clock: never spin, wait for the stop request. */
            while (!service->stop_requested)
            {
                (void)pthread_cond_wait(&service->wake, &service->lock);
            }
        }
        stop = service->stop_requested;
        (void)pthread_mutex_unlock(&service->lock);
    }

    return NULL;
}

/*
 * Start the synchronisation thread.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.3.
 */
int time_service_start(time_service_t *service)
{
    int result = -1;

    if ((service != NULL) && service->initialised && !service->thread_running)
    {
        service->stop_requested = false;
        if (pthread_create(&service->thread, NULL, time_service_thread, service) == 0)
        {
            service->thread_running = true;
            result = 0;
        }
    }

    return result;
}

/*
 * Stop the thread at once and save the last valid time for the next start.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
void time_service_stop(time_service_t *service)
{
    if ((service != NULL) && service->initialised)
    {
        (void)pthread_mutex_lock(&service->lock);
        service->stop_requested = true;
        (void)pthread_cond_signal(&service->wake);
        (void)pthread_mutex_unlock(&service->lock);
        if (service->thread_running)
        {
            (void)pthread_join(service->thread, NULL);
            service->thread_running = false;
        }
        (void)pthread_mutex_lock(&service->lock);
        time_service_save_locked(service);
        (void)pthread_mutex_unlock(&service->lock);
    }
}

/*
 * Release the synchronisation objects; call after time_service_stop().
 */
void time_service_destroy(time_service_t *service)
{
    if ((service != NULL) && service->initialised && !service->thread_running)
    {
        (void)pthread_cond_destroy(&service->wake);
        (void)pthread_mutex_destroy(&service->lock);
        service->initialised = false;
    }
}

/*
 * Locked read of the synchronised time; false while there is no valid time
 * or operation is stopped.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.2 and 1.4.
 */
bool time_service_get_time(time_service_t *service, int64_t *unix_time)
{
    int64_t current_time = 0;
    bool valid = false;

    if ((service != NULL) && service->initialised)
    {
        (void)pthread_mutex_lock(&service->lock);
        valid = (time_sync_get_current_time(&service->sync, &current_time) == 0);
        (void)pthread_mutex_unlock(&service->lock);
        if (valid && (unix_time != NULL))
        {
            *unix_time = current_time;
        }
    }

    return valid;
}

/*
 * Locked read of the certificate verification time.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
int time_service_get_certificate_time(time_service_t *service, int64_t *unix_time)
{
    int result = -1;

    if ((service != NULL) && service->initialised && (unix_time != NULL))
    {
        (void)pthread_mutex_lock(&service->lock);
        result = time_sync_get_certificate_verification_time(&service->sync, unix_time);
        (void)pthread_mutex_unlock(&service->lock);
    }

    return result;
}

/* Locked read of the number of completed attempts. */
uint32_t time_service_completed_steps(time_service_t *service)
{
    uint32_t steps = 0U;

    if ((service != NULL) && service->initialised)
    {
        (void)pthread_mutex_lock(&service->lock);
        steps = service->completed_steps;
        (void)pthread_mutex_unlock(&service->lock);
    }

    return steps;
}
