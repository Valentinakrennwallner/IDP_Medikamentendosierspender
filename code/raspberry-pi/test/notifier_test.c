#include "../src/notifications/notifier.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * Host tests for the Telegram sending thread with queue and retries.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection), and
 * Chapter 6, Section 6.2, Requirement 4.5; Extended Security Document,
 * Threat D3.
 */

#define MAX_RECORDED 64U

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "notifier_test: check failed at line %d\n", line);
    return 1;
}

#define CHECK(condition)           \
    do                             \
    {                              \
        if (!(condition))          \
        {                          \
            return fail(__LINE__); \
        }                          \
    } while (0)

/* Fake Telegram: fails a number of times, can block, records what it sent. */
typedef struct
{
    pthread_mutex_t lock;
    pthread_cond_t changed;
    int failures_left;
    int always_fail;
    int blocked;
    int in_send;
    unsigned int attempts;
    unsigned int recorded;
    char texts[MAX_RECORDED][32];
} fake_telegram_t;

static int fake_send(void *context, const char *text)
{
    fake_telegram_t *fake = context;
    int result = 0;

    (void)pthread_mutex_lock(&fake->lock);
    fake->in_send = 1;
    (void)pthread_cond_broadcast(&fake->changed);
    while (fake->blocked != 0)
    {
        (void)pthread_cond_wait(&fake->changed, &fake->lock);
    }
    fake->attempts++;
    if ((fake->always_fail != 0) || (fake->failures_left > 0))
    {
        fake->failures_left--;
        result = -1;
    }
    else if (fake->recorded < MAX_RECORDED)
    {
        (void)snprintf(fake->texts[fake->recorded], sizeof(fake->texts[0]), "%s", text);
        fake->recorded++;
    }
    else
    {
        /* Nothing more to record. */
    }
    fake->in_send = 0;
    (void)pthread_cond_broadcast(&fake->changed);
    (void)pthread_mutex_unlock(&fake->lock);
    return result;
}

static void fake_init(fake_telegram_t *fake)
{
    (void)memset(fake, 0, sizeof(*fake));
    (void)pthread_mutex_init(&fake->lock, NULL);
    (void)pthread_cond_init(&fake->changed, NULL);
}

static void fake_destroy(fake_telegram_t *fake)
{
    (void)pthread_cond_destroy(&fake->changed);
    (void)pthread_mutex_destroy(&fake->lock);
}

static void fake_set_blocked(fake_telegram_t *fake, int blocked)
{
    (void)pthread_mutex_lock(&fake->lock);
    fake->blocked = blocked;
    (void)pthread_cond_broadcast(&fake->changed);
    (void)pthread_mutex_unlock(&fake->lock);
}

/* Wait (at most 5 s) until the fake has recorded count texts. */
static int wait_recorded(fake_telegram_t *fake, unsigned int count)
{
    struct timespec pause = {0, 2000000L};
    int rounds;
    unsigned int recorded = 0U;

    for (rounds = 0; rounds < 2500; ++rounds)
    {
        (void)pthread_mutex_lock(&fake->lock);
        recorded = fake->recorded;
        (void)pthread_mutex_unlock(&fake->lock);
        if (recorded >= count)
        {
            break;
        }
        (void)nanosleep(&pause, NULL);
    }
    return (recorded >= count) ? 0 : -1;
}

/* Wait (at most 5 s) until the fake has been called count times. */
static int wait_attempts(fake_telegram_t *fake, unsigned int count)
{
    struct timespec pause = {0, 2000000L};
    int rounds;
    unsigned int attempts = 0U;

    for (rounds = 0; rounds < 2500; ++rounds)
    {
        (void)pthread_mutex_lock(&fake->lock);
        attempts = fake->attempts;
        (void)pthread_mutex_unlock(&fake->lock);
        if (attempts >= count)
        {
            break;
        }
        (void)nanosleep(&pause, NULL);
    }
    return (attempts >= count) ? 0 : -1;
}

/* Wait (at most 5 s) until the notifier thread is inside send. */
static void wait_in_send(fake_telegram_t *fake)
{
    struct timespec limit = {0};

    (void)clock_gettime(CLOCK_REALTIME, &limit);
    limit.tv_sec += 5;
    (void)pthread_mutex_lock(&fake->lock);
    while (fake->in_send == 0)
    {
        if (pthread_cond_timedwait(&fake->changed, &fake->lock, &limit) != 0)
        {
            break;
        }
    }
    (void)pthread_mutex_unlock(&fake->lock);
}

static notifier_config_t fast_config(fake_telegram_t *fake)
{
    notifier_config_t config;

    config.send = fake_send;
    config.context = fake;
    config.first_retry_ms = 5U;
    config.max_retry_ms = 20U;
    return config;
}

static notifier_t notifier;

/* Texts are sent in the order they were posted. */
static int test_sends_in_order(void)
{
    fake_telegram_t fake;
    notifier_config_t config;

    fake_init(&fake);
    config = fast_config(&fake);
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    CHECK(notifier_post(&notifier, "first") == 0);
    CHECK(notifier_post(&notifier, "second") == 0);
    CHECK(notifier_post(&notifier, "third") == 0);
    CHECK(wait_recorded(&fake, 3U) == 0);
    CHECK(strcmp(fake.texts[0], "first") == 0);
    CHECK(strcmp(fake.texts[1], "second") == 0);
    CHECK(strcmp(fake.texts[2], "third") == 0);
    notifier_stop(&notifier);
    CHECK(notifier_get_counters(&notifier).sent == 3U);
    CHECK(notifier_get_counters(&notifier).discarded == 0U);
    notifier_destroy(&notifier);
    fake_destroy(&fake);
    return 0;
}

/* Threat D3: a failed send is repeated until it succeeds. */
static int test_retries_until_sent(void)
{
    fake_telegram_t fake;
    notifier_config_t config;

    fake_init(&fake);
    fake.failures_left = 3;
    config = fast_config(&fake);
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    CHECK(notifier_post(&notifier, "warning") == 0);
    CHECK(wait_recorded(&fake, 1U) == 0);
    CHECK(fake.attempts == 4U);
    CHECK(strcmp(fake.texts[0], "warning") == 0);
    notifier_stop(&notifier);
    CHECK(notifier_get_counters(&notifier).sent == 1U);
    CHECK(notifier_get_counters(&notifier).failed == 3U);
    notifier_destroy(&notifier);
    fake_destroy(&fake);
    return 0;
}

/*
 * Threat D3: a text is never given up. During a long outage it is repeated
 * far beyond any fixed limit, later texts wait in order, and all are sent
 * once Telegram is reachable again.
 */
static int test_never_gives_up(void)
{
    fake_telegram_t fake;
    notifier_config_t config;
    unsigned int attempts = 0U;

    fake_init(&fake);
    fake.always_fail = 1;
    config = fast_config(&fake);
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    CHECK(notifier_post(&notifier, "first") == 0);
    CHECK(notifier_post(&notifier, "second") == 0);
    CHECK(wait_attempts(&fake, 40U) == 0);
    CHECK(notifier_pending(&notifier) == 1U);
    (void)pthread_mutex_lock(&fake.lock);
    attempts = fake.attempts;
    fake.always_fail = 0;
    fake.failures_left = 0;
    (void)pthread_mutex_unlock(&fake.lock);
    CHECK(wait_recorded(&fake, 2U) == 0);
    CHECK(strcmp(fake.texts[0], "first") == 0);
    CHECK(strcmp(fake.texts[1], "second") == 0);
    notifier_stop(&notifier);
    CHECK(notifier_get_counters(&notifier).sent == 2U);
    CHECK(notifier_get_counters(&notifier).failed >= attempts);
    CHECK(notifier_get_counters(&notifier).discarded == 0U);
    notifier_destroy(&notifier);
    fake_destroy(&fake);
    return 0;
}

/*
 * While a send hangs, posting never blocks; a full queue drops the oldest
 * queued text and keeps the newest ones in order.
 */
static int test_full_queue_drops_oldest(void)
{
    fake_telegram_t fake;
    notifier_config_t config;
    char text[16];
    unsigned int index;

    fake_init(&fake);
    fake.blocked = 1;
    config = fast_config(&fake);
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    CHECK(notifier_post(&notifier, "t0") == 0);
    wait_in_send(&fake);
    for (index = 1U; index <= (NOTIFIER_QUEUE_CAPACITY + 2U); ++index)
    {
        (void)snprintf(text, sizeof(text), "t%u", index);
        CHECK(notifier_post(&notifier, text) == 0);
    }
    CHECK(notifier_pending(&notifier) == NOTIFIER_QUEUE_CAPACITY);
    CHECK(notifier_get_counters(&notifier).dropped == 2U);
    fake_set_blocked(&fake, 0);
    CHECK(wait_recorded(&fake, NOTIFIER_QUEUE_CAPACITY + 1U) == 0);
    CHECK(strcmp(fake.texts[0], "t0") == 0);
    CHECK(strcmp(fake.texts[1], "t3") == 0);
    CHECK(strcmp(fake.texts[NOTIFIER_QUEUE_CAPACITY], "t18") == 0);
    notifier_stop(&notifier);
    notifier_destroy(&notifier);
    fake_destroy(&fake);
    return 0;
}

/* Stop ends a long retry pause at once; queued texts are discarded. */
static int test_stop_during_retry_pause(void)
{
    fake_telegram_t fake;
    notifier_config_t config;
    struct timespec before = {0};
    struct timespec after = {0};
    struct timespec pause = {0, 20000000L};

    fake_init(&fake);
    fake.always_fail = 1;
    config = fast_config(&fake);
    config.first_retry_ms = 60000U;
    config.max_retry_ms = 60000U;
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    CHECK(notifier_post(&notifier, "in pause") == 0);
    CHECK(notifier_post(&notifier, "queued") == 0);
    (void)nanosleep(&pause, NULL);
    (void)clock_gettime(CLOCK_MONOTONIC, &before);
    notifier_stop(&notifier);
    (void)clock_gettime(CLOCK_MONOTONIC, &after);
    CHECK((after.tv_sec - before.tv_sec) < 2);
    CHECK(fake.attempts == 1U);
    CHECK(notifier_get_counters(&notifier).discarded == 2U);
    CHECK(notifier_pending(&notifier) == 0U);
    notifier_destroy(&notifier);
    fake_destroy(&fake);
    return 0;
}

/* Requirement 4.5 limits: empty, NULL and too long texts are not queued. */
static int test_invalid_texts_and_config(void)
{
    static char long_text[NOTIFIER_TEXT_CAPACITY + 1U];
    fake_telegram_t fake;
    notifier_config_t config;
    notifier_config_t bad;

    fake_init(&fake);
    config = fast_config(&fake);
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_post(&notifier, NULL) != 0);
    CHECK(notifier_post(&notifier, "") != 0);
    (void)memset(long_text, 'a', NOTIFIER_TEXT_CAPACITY);
    long_text[NOTIFIER_TEXT_CAPACITY] = '\0';
    CHECK(notifier_post(&notifier, long_text) != 0);
    long_text[NOTIFIER_TEXT_CAPACITY - 1U] = '\0';
    CHECK(notifier_post(&notifier, long_text) == 0);
    CHECK(notifier_pending(&notifier) == 1U);
    notifier_stop(&notifier);
    CHECK(notifier_get_counters(&notifier).discarded == 1U);
    notifier_destroy(&notifier);

    bad = config;
    bad.send = NULL;
    CHECK(notifier_init(&notifier, &bad) != 0);
    bad = config;
    bad.first_retry_ms = 0U;
    CHECK(notifier_init(&notifier, &bad) != 0);
    bad = config;
    bad.max_retry_ms = config.first_retry_ms - 1U;
    CHECK(notifier_init(&notifier, &bad) != 0);
    CHECK(notifier_init(NULL, &config) != 0);
    CHECK(notifier_init(&notifier, NULL) != 0);
    CHECK(notifier_post(NULL, "x") != 0);
    CHECK(notifier_start(NULL) != 0);
    notifier_stop(NULL);
    notifier_destroy(NULL);
    fake_destroy(&fake);
    return 0;
}

/* Run the notifier tests on the host. */
int main(void)
{
    if ((test_sends_in_order() != 0) || (test_retries_until_sent() != 0) ||
        (test_never_gives_up() != 0) || (test_full_queue_drops_oldest() != 0) ||
        (test_stop_during_retry_pause() != 0) || (test_invalid_texts_and_config() != 0))
    {
        (void)fputs("notifier tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("notifier tests passed");
    return EXIT_SUCCESS;
}
