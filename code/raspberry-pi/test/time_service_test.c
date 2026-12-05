#include "../src/time_sync/ntp_clock.h"
#include "../src/time_sync/time_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timex.h>
#include <time.h>
#include <unistd.h>

/*
 * Host tests for the kernel clock check (ntp_clock) and the time thread
 * (time_service).
 * Design Document, Chapter 6, Section 6.1, Requirements 1.1-1.4, and
 * Section 6.2, Requirement 4.10.
 */

#define TEST_TIME INT64_C(1796470000)

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "time_service_test: check failed at line %d\n", line);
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

/* Controllable NTP backend; the alert only counts (must not block). */
typedef struct
{
    int synchronised;
    int alert_count;
    int request_count;
    int64_t unix_time;
} fake_clock_t;

static int fake_request(void *context)
{
    fake_clock_t *clock = context;

    clock->request_count++;
    return 0;
}

static int fake_read(void *context, int64_t *unix_time)
{
    const fake_clock_t *clock = context;
    int result = -1;

    if (clock->synchronised != 0)
    {
        *unix_time = clock->unix_time;
        result = 0;
    }
    return result;
}

static int fake_alert(void *context)
{
    fake_clock_t *clock = context;

    clock->alert_count++;
    return 0;
}

/* A synchronised kernel sample. */
static ntp_clock_sample_t good_sample(void)
{
    ntp_clock_sample_t sample;

    sample.clock_state = TIME_OK;
    sample.status_flags = STA_PLL;
    sample.maximum_error_microseconds = 12000L;
    sample.realtime_seconds = TEST_TIME;
    return sample;
}

/* Requirement 1.1: only a synchronised, plausible kernel clock is accepted. */
static int test_ntp_clock_evaluate(void)
{
    ntp_clock_sample_t sample = good_sample();
    int64_t unix_time = 0;

    CHECK(ntp_clock_evaluate(&sample, &unix_time));
    CHECK(unix_time == TEST_TIME);

    sample = good_sample();
    sample.clock_state = TIME_ERROR;
    unix_time = 0;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));
    CHECK(unix_time == 0);

    sample = good_sample();
    sample.clock_state = -1;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));

    sample = good_sample();
    sample.status_flags = STA_PLL | STA_UNSYNC;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));

    sample = good_sample();
    sample.maximum_error_microseconds = NTP_CLOCK_MAXIMUM_ERROR_MICROSECONDS;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));
    sample.maximum_error_microseconds = NTP_CLOCK_MAXIMUM_ERROR_MICROSECONDS - 1L;
    CHECK(ntp_clock_evaluate(&sample, &unix_time));
    sample.maximum_error_microseconds = -1L;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));

    sample = good_sample();
    sample.realtime_seconds = NTP_CLOCK_MINIMUM_UNIX_SECONDS - 1;
    CHECK(!ntp_clock_evaluate(&sample, &unix_time));
    sample.realtime_seconds = NTP_CLOCK_MINIMUM_UNIX_SECONDS;
    CHECK(ntp_clock_evaluate(&sample, &unix_time));

    CHECK(!ntp_clock_evaluate(NULL, &unix_time));
    CHECK(!ntp_clock_evaluate(&sample, NULL));
    return 0;
}

/* The real kernel query runs without error; the result depends on the host. */
static int test_ntp_clock_real_system(void)
{
    int64_t unix_time = 0;
    int result = ntp_clock_read_synchronized_time(NULL, &unix_time);

    CHECK(ntp_clock_request_sync(NULL) == 0);
    CHECK((result == 0) || (result == -1));
    CHECK((result != 0) || (unix_time >= NTP_CLOCK_MINIMUM_UNIX_SECONDS));
    CHECK(ntp_clock_read_synchronized_time(NULL, NULL) == -1);
    return 0;
}

/* Create an empty temporary directory and the last-valid-time path in it. */
static int make_paths(char *directory, char *path, size_t capacity)
{
    if (mkdtemp(directory) == NULL)
    {
        return -1;
    }
    (void)snprintf(path, capacity, "%s/last_valid_time", directory);
    return 0;
}

/* Read the saved time as a number; returns -1 if missing. */
static int64_t read_saved(const char *path)
{
    long long value = -1;
    FILE *file = fopen(path, "r");

    if (file != NULL)
    {
        if (fscanf(file, "%lld", &value) != 1)
        {
            value = -1;
        }
        (void)fclose(file);
    }
    return (int64_t)value;
}

/*
 * Requirements 1.1, 1.4, 4.10: a successful attempt makes the time valid
 * and saves it; the next attempt follows after 60 min.
 */
static int test_successful_sync_saves_time(void)
{
    char directory[] = "/tmp/time_service_testXXXXXX";
    char path[128];
    fake_clock_t clock = {1, 0, 0, TEST_TIME};
    time_sync_ops_t ops = {fake_request, fake_read, fake_alert, &clock};
    time_service_t service;
    uint32_t delay = 0U;
    int64_t unix_time = 0;

    CHECK(make_paths(directory, path, sizeof(path)) == 0);
    CHECK(time_service_init(&service, &ops, path) == 0);
    CHECK(!time_service_get_time(&service, &unix_time));
    CHECK(time_service_get_certificate_time(&service, &unix_time) != 0);

    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_INTERVAL_SECONDS);
    CHECK(time_service_get_time(&service, &unix_time));
    CHECK(unix_time == TEST_TIME);
    CHECK(read_saved(path) == TEST_TIME);
    CHECK(time_service_completed_steps(&service) == 1U);

    /* Requirement 1.4: the kernel losing sync makes the time invalid at once. */
    clock.synchronised = 0;
    CHECK(!time_service_get_time(&service, &unix_time));

    time_service_stop(&service);
    time_service_destroy(&service);
    CHECK(unlink(path) == 0);
    CHECK(rmdir(directory) == 0);
    return 0;
}

/*
 * Requirements 1.2, 1.3: three failed attempts (30 s apart) stop operation
 * and alert once; later attempts every 5 min do not alert again; a later
 * success resumes operation.
 */
static int test_failures_stop_and_alert_once(void)
{
    char directory[] = "/tmp/time_service_testXXXXXX";
    char path[128];
    fake_clock_t clock = {0, 0, 0, TEST_TIME};
    time_sync_ops_t ops = {fake_request, fake_read, fake_alert, &clock};
    time_service_t service;
    uint32_t delay = 0U;
    int64_t unix_time = 0;

    CHECK(make_paths(directory, path, sizeof(path)) == 0);
    CHECK(time_service_init(&service, &ops, path) == 0);
    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_RETRY_SECONDS);
    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_RETRY_SECONDS);
    CHECK(clock.alert_count == 0);
    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_OPERATIONAL_RETRY_SECONDS);
    CHECK(clock.alert_count == 1);
    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_OPERATIONAL_RETRY_SECONDS);
    CHECK(clock.alert_count == 1);
    CHECK(!time_service_get_time(&service, &unix_time));
    CHECK(read_saved(path) == -1);

    clock.synchronised = 1;
    CHECK(time_service_step(&service, &delay) == 0);
    CHECK(delay == TIME_SYNC_INTERVAL_SECONDS);
    CHECK(time_service_get_time(&service, &unix_time));

    time_service_stop(&service);
    time_service_destroy(&service);
    CHECK(unlink(path) == 0);
    CHECK(rmdir(directory) == 0);
    return 0;
}

/*
 * Requirement 4.10: a saved time is loaded at init and used for the
 * certificate check before the first synchronisation; operation stays
 * stopped until NTP is synchronised.
 */
static int test_saved_time_before_sync(void)
{
    char directory[] = "/tmp/time_service_testXXXXXX";
    char path[128];
    fake_clock_t clock = {0, 0, 0, TEST_TIME};
    time_sync_ops_t ops = {fake_request, fake_read, fake_alert, &clock};
    time_service_t service;
    int64_t unix_time = 0;
    FILE *file;

    CHECK(make_paths(directory, path, sizeof(path)) == 0);
    file = fopen(path, "w");
    CHECK(file != NULL);
    (void)fputs("1790000000\n", file);
    (void)fclose(file);

    CHECK(time_service_init(&service, &ops, path) == 0);
    CHECK(time_service_get_certificate_time(&service, &unix_time) == 0);
    CHECK(unix_time == INT64_C(1790000000));
    CHECK(!time_service_get_time(&service, &unix_time));

    time_service_stop(&service);
    time_service_destroy(&service);
    CHECK(read_saved(path) == INT64_C(1790000000));
    CHECK(unlink(path) == 0);
    CHECK(rmdir(directory) == 0);
    return 0;
}

/*
 * The thread makes the first attempt at once and stops at once, although it
 * waits 60 min for the next attempt; stop saves the last valid time.
 */
static int test_thread_start_and_stop(void)
{
    char directory[] = "/tmp/time_service_testXXXXXX";
    char path[128];
    fake_clock_t clock = {1, 0, 0, TEST_TIME};
    time_sync_ops_t ops = {fake_request, fake_read, fake_alert, &clock};
    time_service_t service;
    struct timespec pause = {0, 10000000L};
    struct timespec before = {0};
    struct timespec after = {0};
    int waited = 0;

    CHECK(make_paths(directory, path, sizeof(path)) == 0);
    CHECK(time_service_init(&service, &ops, path) == 0);
    CHECK(time_service_start(&service) == 0);
    CHECK(time_service_start(&service) != 0);
    while ((time_service_completed_steps(&service) == 0U) && (waited < 500))
    {
        (void)nanosleep(&pause, NULL);
        waited++;
    }
    CHECK(time_service_completed_steps(&service) == 1U);
    CHECK(time_service_get_time(&service, NULL));
    CHECK(unlink(path) == 0);

    (void)clock_gettime(CLOCK_MONOTONIC, &before);
    time_service_stop(&service);
    (void)clock_gettime(CLOCK_MONOTONIC, &after);
    CHECK((after.tv_sec - before.tv_sec) < 2);
    CHECK(time_service_completed_steps(&service) == 1U);
    CHECK(read_saved(path) == TEST_TIME);

    time_service_destroy(&service);
    CHECK(unlink(path) == 0);
    CHECK(rmdir(directory) == 0);
    return 0;
}

/* Invalid arguments are rejected; calls on a NULL service are harmless. */
static int test_invalid_arguments(void)
{
    fake_clock_t clock = {1, 0, 0, TEST_TIME};
    time_sync_ops_t ops = {fake_request, fake_read, fake_alert, &clock};
    time_sync_ops_t missing = {fake_request, NULL, fake_alert, &clock};
    time_service_t service;
    char long_path[TIME_SERVICE_PATH_CAPACITY + 1U];
    int64_t unix_time = 0;

    (void)memset(long_path, 'a', sizeof(long_path) - 1U);
    long_path[sizeof(long_path) - 1U] = '\0';
    CHECK(time_service_init(NULL, &ops, "/tmp/x") != 0);
    CHECK(time_service_init(&service, NULL, "/tmp/x") != 0);
    CHECK(time_service_init(&service, &ops, NULL) != 0);
    CHECK(time_service_init(&service, &ops, "") != 0);
    CHECK(time_service_init(&service, &ops, long_path) != 0);
    CHECK(time_service_init(&service, &missing, "/tmp/x") != 0);
    CHECK(time_service_step(NULL, NULL) != 0);
    CHECK(time_service_start(NULL) != 0);
    CHECK(!time_service_get_time(NULL, &unix_time));
    CHECK(time_service_get_certificate_time(NULL, &unix_time) != 0);
    time_service_stop(NULL);
    time_service_destroy(NULL);
    return 0;
}

/* Run the time service tests on the host. */
int main(void)
{
    if ((test_ntp_clock_evaluate() != 0) || (test_ntp_clock_real_system() != 0) ||
        (test_successful_sync_saves_time() != 0) ||
        (test_failures_stop_and_alert_once() != 0) || (test_saved_time_before_sync() != 0) ||
        (test_thread_start_and_stop() != 0) || (test_invalid_arguments() != 0))
    {
        (void)fputs("time service tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("time service tests passed");
    return EXIT_SUCCESS;
}
