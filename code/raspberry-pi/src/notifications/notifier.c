/*
 * _POSIX_C_SOURCE is set by CMake (target_compile_definitions) for
 * clock_gettime() and pthread_condattr_setclock(), so this file needs no
 * reserved-macro #define (MISRA C:2012 Rule 21.1). <time.h> is used under
 * the record "Required deviation: Rule 21.10" in docs/misra-deviations.md.
 */
#include "notifier.h"

#include <errno.h>
#include <string.h>
#include <time.h>

#define NOTIFIER_MS_PER_SECOND 1000U
#define NOTIFIER_NS_PER_MS 1000000L
#define NOTIFIER_NS_PER_SECOND 1000000000L

/*
 * Wait up to delay_ms on the monotonic clock or until a stop request; the
 * lock must be held. Returns true if a stop was requested.
 */
static bool notifier_wait_locked(notifier_t *notifier, uint32_t delay_ms)
{
    struct timespec deadline = {0};

    if (clock_gettime(CLOCK_MONOTONIC, &deadline) == 0)
    {
        int wait_result = 0;
        uint32_t seconds = delay_ms / NOTIFIER_MS_PER_SECOND;
        uint32_t milliseconds = delay_ms % NOTIFIER_MS_PER_SECOND;

        deadline.tv_sec += (time_t)seconds;
        deadline.tv_nsec += (long)milliseconds * NOTIFIER_NS_PER_MS;
        if (deadline.tv_nsec >= NOTIFIER_NS_PER_SECOND)
        {
            deadline.tv_sec += 1;
            deadline.tv_nsec -= NOTIFIER_NS_PER_SECOND;
        }
        while (!notifier->stop_requested && (wait_result != ETIMEDOUT))
        {
            wait_result = pthread_cond_timedwait(&notifier->wake, &notifier->lock, &deadline);
            if ((wait_result != 0) && (wait_result != ETIMEDOUT))
            {
                /* Unexpected wait error: end this wait. */
                wait_result = ETIMEDOUT;
            }
        }
    }
    else
    {
        /* No monotonic clock: never spin, wait for the stop request. */
        while (!notifier->stop_requested)
        {
            (void)pthread_cond_wait(&notifier->wake, &notifier->lock);
        }
    }

    return notifier->stop_requested;
}

/*
 * Take the oldest text out of the queue into text; the lock must be held
 * and the queue must not be empty.
 */
static void notifier_pop_locked(notifier_t *notifier, char text[NOTIFIER_TEXT_CAPACITY])
{
    (void)memcpy(text, notifier->texts[notifier->head], NOTIFIER_TEXT_CAPACITY);
    (void)memset(notifier->texts[notifier->head], 0, NOTIFIER_TEXT_CAPACITY);
    notifier->head = (notifier->head + 1U) % NOTIFIER_QUEUE_CAPACITY;
    notifier->count--;
}

/*
 * Send one text, repeating it after 10 s, 20 s, 40 s ... (at most the
 * configured maximum) until it is sent or a stop is requested; there is no
 * attempt limit (Extended Security Document, Threat D3). The lock is not
 * held while sending.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
static void notifier_deliver(notifier_t *notifier, const char *text)
{
    uint32_t delay_ms = notifier->config.first_retry_ms;
    bool finished = false;

    while (!finished)
    {
        int result = notifier->config.send(notifier->config.context, text);

        (void)pthread_mutex_lock(&notifier->lock);
        if (result == 0)
        {
            notifier->counters.sent++;
            finished = true;
        }
        else
        {
            notifier->counters.failed++;
        }

        if (finished)
        {
            /* Sent; take the next text. */
        }
        else if (notifier_wait_locked(notifier, delay_ms))
        {
            notifier->counters.discarded++;
            finished = true;
        }
        else
        {
            delay_ms = ((delay_ms * 2U) > notifier->config.max_retry_ms)
                           ? notifier->config.max_retry_ms
                           : (delay_ms * 2U);
        }
        (void)pthread_mutex_unlock(&notifier->lock);
    }
}

/*
 * Thread body: wait for a text, take it out of the queue and deliver it.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
static void *notifier_thread(void *argument)
{
    notifier_t *notifier = argument;
    char text[NOTIFIER_TEXT_CAPACITY];
    bool stop = false;

    while (!stop)
    {
        (void)pthread_mutex_lock(&notifier->lock);
        while ((notifier->count == 0U) && !notifier->stop_requested)
        {
            (void)pthread_cond_wait(&notifier->wake, &notifier->lock);
        }
        stop = notifier->stop_requested;
        if (!stop)
        {
            notifier_pop_locked(notifier, text);
        }
        (void)pthread_mutex_unlock(&notifier->lock);
        if (!stop)
        {
            notifier_deliver(notifier, text);
            (void)memset(text, 0, sizeof(text));
        }
    }

    return NULL;
}

/*
 * Check the configuration and prepare lock, condition variable (monotonic
 * clock for the pauses) and an empty queue.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
int notifier_init(notifier_t *notifier, const notifier_config_t *config)
{
    pthread_condattr_t attributes;
    int result = -1;

    if ((notifier != NULL) && (config != NULL) && (config->send != NULL) &&
        (config->first_retry_ms > 0U) && (config->max_retry_ms >= config->first_retry_ms))
    {
        (void)memset(notifier, 0, sizeof(*notifier));
        notifier->config = *config;
        if (pthread_condattr_init(&attributes) == 0)
        {
            if ((pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) == 0) &&
                (pthread_cond_init(&notifier->wake, &attributes) == 0))
            {
                if (pthread_mutex_init(&notifier->lock, NULL) == 0)
                {
                    notifier->initialised = true;
                    result = 0;
                }
                else
                {
                    (void)pthread_cond_destroy(&notifier->wake);
                }
            }
            (void)pthread_condattr_destroy(&attributes);
        }
    }

    return result;
}

/*
 * Start the sending thread.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
int notifier_start(notifier_t *notifier)
{
    int result = -1;

    if ((notifier != NULL) && notifier->initialised && !notifier->thread_running)
    {
        notifier->stop_requested = false;
        if (pthread_create(&notifier->thread, NULL, notifier_thread, notifier) == 0)
        {
            notifier->thread_running = true;
            result = 0;
        }
    }

    return result;
}

/*
 * Queue a copy of the text; when the queue is full the oldest text is
 * dropped so that the newest warning is kept.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.5.
 */
int notifier_post(notifier_t *notifier, const char *text)
{
    size_t length = 0U;
    int result = -1;

    if ((notifier != NULL) && notifier->initialised && (text != NULL))
    {
        length = strnlen(text, NOTIFIER_TEXT_CAPACITY);
    }
    if ((length > 0U) && (length < NOTIFIER_TEXT_CAPACITY))
    {
        size_t tail;

        (void)pthread_mutex_lock(&notifier->lock);
        if (notifier->count == NOTIFIER_QUEUE_CAPACITY)
        {
            (void)memset(notifier->texts[notifier->head], 0, NOTIFIER_TEXT_CAPACITY);
            notifier->head = (notifier->head + 1U) % NOTIFIER_QUEUE_CAPACITY;
            notifier->count--;
            notifier->counters.dropped++;
        }
        tail = (notifier->head + notifier->count) % NOTIFIER_QUEUE_CAPACITY;
        (void)memcpy(notifier->texts[tail], text, length + 1U);
        notifier->count++;
        (void)pthread_cond_signal(&notifier->wake);
        (void)pthread_mutex_unlock(&notifier->lock);
        result = 0;
    }

    return result;
}

/*
 * Wake and join the thread; discard and count what is still queued.
 */
void notifier_stop(notifier_t *notifier)
{
    if ((notifier != NULL) && notifier->initialised)
    {
        (void)pthread_mutex_lock(&notifier->lock);
        notifier->stop_requested = true;
        (void)pthread_cond_broadcast(&notifier->wake);
        (void)pthread_mutex_unlock(&notifier->lock);
        if (notifier->thread_running)
        {
            (void)pthread_join(notifier->thread, NULL);
            notifier->thread_running = false;
        }
        (void)pthread_mutex_lock(&notifier->lock);
        notifier->counters.discarded += (uint32_t)notifier->count;
        (void)memset(notifier->texts, 0, sizeof(notifier->texts));
        notifier->head = 0U;
        notifier->count = 0U;
        (void)pthread_mutex_unlock(&notifier->lock);
    }
}

/* Release the synchronisation objects; call after notifier_stop(). */
void notifier_destroy(notifier_t *notifier)
{
    if ((notifier != NULL) && notifier->initialised && !notifier->thread_running)
    {
        (void)pthread_cond_destroy(&notifier->wake);
        (void)pthread_mutex_destroy(&notifier->lock);
        notifier->initialised = false;
    }
}

/* Locked copy of the counters. */
notifier_counters_t notifier_get_counters(notifier_t *notifier)
{
    notifier_counters_t counters = {0U, 0U, 0U, 0U};

    if ((notifier != NULL) && notifier->initialised)
    {
        (void)pthread_mutex_lock(&notifier->lock);
        counters = notifier->counters;
        (void)pthread_mutex_unlock(&notifier->lock);
    }

    return counters;
}

/* Locked number of queued texts. */
size_t notifier_pending(notifier_t *notifier)
{
    size_t pending = 0U;

    if ((notifier != NULL) && notifier->initialised)
    {
        (void)pthread_mutex_lock(&notifier->lock);
        pending = notifier->count;
        (void)pthread_mutex_unlock(&notifier->lock);
    }

    return pending;
}
