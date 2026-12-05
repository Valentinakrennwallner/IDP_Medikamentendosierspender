#include "../src/gateway/gateway_events.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Report a failed check with its line number and return 1. */
static int check_failed(int line)
{
    (void)fprintf(stderr, "gateway_events_test: check failed at line %d\n", line);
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

#define MAX_RECORDED 16U

/* Fake Telegram: records every text it is asked to send. */
typedef struct
{
    pthread_mutex_t lock;
    unsigned int recorded;
    char texts[MAX_RECORDED][NOTIFIER_TEXT_CAPACITY];
} fake_telegram_t;

static fake_telegram_t fake;
static notifier_t notifier;

static int fake_send(void *context, const char *text)
{
    fake_telegram_t *telegram = context;

    (void)pthread_mutex_lock(&telegram->lock);
    if (telegram->recorded < MAX_RECORDED)
    {
        (void)snprintf(telegram->texts[telegram->recorded], NOTIFIER_TEXT_CAPACITY, "%s", text);
        telegram->recorded++;
    }
    (void)pthread_mutex_unlock(&telegram->lock);
    return 0;
}

/* Wait (at most 5 s) until the queue is empty and the last send is done. */
static unsigned int wait_sent(unsigned int expected)
{
    struct timespec pause = {0, 2000000L};
    unsigned int recorded = 0U;
    int rounds;

    for (rounds = 0; rounds < 2500; ++rounds)
    {
        (void)pthread_mutex_lock(&fake.lock);
        recorded = fake.recorded;
        (void)pthread_mutex_unlock(&fake.lock);
        if (recorded >= expected)
        {
            break;
        }
        (void)nanosleep(&pause, NULL);
    }
    /* Give a wrongly queued extra text the chance to show up. */
    pause.tv_nsec = 50000000L;
    (void)nanosleep(&pause, NULL);
    (void)pthread_mutex_lock(&fake.lock);
    recorded = fake.recorded;
    (void)pthread_mutex_unlock(&fake.lock);
    return recorded;
}

static int start(gateway_events_t *events)
{
    notifier_config_t config;

    (void)memset(&fake, 0, sizeof(fake));
    (void)pthread_mutex_init(&fake.lock, NULL);
    config.send = fake_send;
    config.context = &fake;
    config.first_retry_ms = 5U;
    config.max_retry_ms = 20U;
    events->notifier = &notifier;
    CHECK(notifier_init(&notifier, &config) == 0);
    CHECK(notifier_start(&notifier) == 0);
    return 0;
}

static void finish(void)
{
    notifier_stop(&notifier);
    notifier_destroy(&notifier);
    (void)pthread_mutex_destroy(&fake.lock);
}

/* Requirements 1.6 and 2.13: deviations of RESULT reports become warnings. */
static int test_results(void)
{
    gateway_events_t events;

    CHECK(start(&events) == 0);
    gateway_events_on_result(&events, REPORT_STATUS_TAKEN, 0U);
    gateway_events_on_result(&events, REPORT_STATUS_NOT_YET_TAKEN, 1U);
    gateway_events_on_result(&events, REPORT_STATUS_WRONG_AMOUNT, 0U);
    gateway_events_on_result(&events, REPORT_STATUS_MISSED, 2U);
    gateway_events_on_result(&events, REPORT_STATUS_UNSCHEDULED_REMOVAL, 0xFFU);
    gateway_events_on_unassigned(&events, REPORT_STATUS_MISSED);
    gateway_events_on_unassigned(&events, REPORT_STATUS_TAKEN);
    CHECK(wait_sent(4U) == 4U);
    CHECK(strcmp(fake.texts[0], alert_text(ALERT_WRONG_AMOUNT)) == 0);
    CHECK(strcmp(fake.texts[1], alert_text(ALERT_MISSED_DOSE)) == 0);
    CHECK(strcmp(fake.texts[2], alert_text(ALERT_UNSCHEDULED_REMOVAL)) == 0);
    CHECK(strcmp(fake.texts[3], alert_text(ALERT_MISSED_DOSE)) == 0);
    finish();
    return 0;
}

/* Requirements 2.6, 2.10 and 3.3: only an active fault is warned about. */
static int test_faults_and_day_end(void)
{
    gateway_events_t events;

    CHECK(start(&events) == 0);
    gateway_events_on_fault(&events, REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_ACTIVE);
    gateway_events_on_fault(&events, REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_CLEARED);
    gateway_events_on_fault(&events, REPORT_STATUS_FILLING_ERROR, REPORT_FAULT_ACTIVE);
    gateway_events_on_day_end(&events);
    CHECK(wait_sent(2U) == 2U);
    CHECK(strcmp(fake.texts[0], alert_text(ALERT_SENSOR_FAULT)) == 0);
    CHECK(strcmp(fake.texts[1], alert_text(ALERT_FILLING_ERROR)) == 0);
    finish();
    return 0;
}

/* Requirements 1.2 and 3.5: alerts of the time thread and the BLE thread. */
static int test_thread_alerts(void)
{
    gateway_events_t events;

    CHECK(start(&events) == 0);
    CHECK(gateway_events_on_heartbeat_timeout(&events) == 0);
    CHECK(gateway_events_on_time_unavailable(&events) == 0);
    CHECK(gateway_events_post_alert(&events, ALERT_INVALID_CONFIG) == 0);
    CHECK(gateway_events_post_alert(&events, ALERT_NONE) == 0);
    CHECK(wait_sent(3U) == 3U);
    CHECK(strcmp(fake.texts[0], alert_text(ALERT_DEVICE_UNREACHABLE)) == 0);
    CHECK(strcmp(fake.texts[1], alert_text(ALERT_NO_VALID_TIME)) == 0);
    CHECK(strcmp(fake.texts[2], alert_text(ALERT_INVALID_CONFIG)) == 0);
    finish();
    return 0;
}

/* Missing notifier or invalid alert values are reported as errors. */
static int test_invalid(void)
{
    gateway_events_t events = {NULL};

    CHECK(gateway_events_post_alert(NULL, ALERT_SENSOR_FAULT) != 0);
    CHECK(gateway_events_post_alert(&events, ALERT_SENSOR_FAULT) != 0);
    CHECK(gateway_events_post_alert(&events, ALERT_COUNT) != 0);
    CHECK(gateway_events_on_heartbeat_timeout(NULL) != 0);
    CHECK(gateway_events_on_time_unavailable(&events) != 0);
    CHECK(gateway_events_post_alert(NULL, ALERT_NONE) == 0);
    return 0;
}

/* Run the gateway event tests on the host. */
int main(void)
{
    if ((test_results() != 0) || (test_faults_and_day_end() != 0) ||
        (test_thread_alerts() != 0) || (test_invalid() != 0))
    {
        (void)fputs("gateway events tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("gateway events tests passed");
    return EXIT_SUCCESS;
}
