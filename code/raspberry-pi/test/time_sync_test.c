#include "../src/time_sync/time_sync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    int sync_result;
    int clock_result;
    int alert_result;
    int alert_count;
    int64_t unix_time;
} fake_time_backend_t;

/* Simulate an NTP request for the time-sync unit tests. */
static int fake_request_sync(void *context)
{
    fake_time_backend_t *backend = context;
    return backend->sync_result;
}

/* Provide the fake system clock when synchronization has succeeded. */
static int fake_read_synchronized_time(void *context, int64_t *unix_time)
{
    fake_time_backend_t *backend = context;

    if (backend->clock_result != 0)
    {
        return backend->clock_result;
    }

    *unix_time = backend->unix_time;
    return 0;
}

/* Count simulated Telegram alerts and return the configured result. */
static int fake_send_unavailable_alert(void *context)
{
    fake_time_backend_t *backend = context;
    backend->alert_count++;
    return backend->alert_result;
}

/* Verify retries occur at 30 seconds and three failures stop operation. */
static int test_startup_retry_and_stop(void)
{
    fake_time_backend_t backend = {1, 0, 0, 0, 1700000000};
    time_sync_ops_t ops = {
        fake_request_sync,
        fake_read_synchronized_time,
        fake_send_unavailable_alert,
        &backend};
    time_sync_service_t service;
    uint32_t next_delay = 0U;

    if (time_sync_init(&service, &ops) != 0)
    {
        return 1;
    }

    if ((time_sync_step(&service, &next_delay) != 0) ||
        (next_delay != TIME_SYNC_RETRY_SECONDS) ||
        (service.consecutive_failures != 1U))
    {
        return 1;
    }

    if ((time_sync_step(&service, &next_delay) != 0) ||
        (next_delay != TIME_SYNC_RETRY_SECONDS) ||
        (service.consecutive_failures != 2U))
    {
        return 1;
    }

    if ((time_sync_step(&service, &next_delay) != 0) ||
        (next_delay != TIME_SYNC_OPERATIONAL_RETRY_SECONDS) ||
        !service.operation_stopped || (backend.alert_count != 1))
    {
        return 1;
    }

    if ((time_sync_step(&service, &next_delay) != 0) ||
        (next_delay != TIME_SYNC_OPERATIONAL_RETRY_SECONDS) ||
        (backend.alert_count != 1))
    {
        return 1;
    }

    return 0;
}

/* Verify successful retry resumes operation and schedules hourly sync. */
static int test_recovery_and_hourly_sync(void)
{
    fake_time_backend_t backend = {0, 0, 0, 0, 1700000100};
    time_sync_ops_t ops = {
        fake_request_sync,
        fake_read_synchronized_time,
        fake_send_unavailable_alert,
        &backend};
    time_sync_service_t service;
    uint32_t next_delay = 0U;
    int64_t certificate_time = 0;

    if (time_sync_init(&service, &ops) != 0)
    {
        return 1;
    }

    service.operation_stopped = true;
    service.consecutive_failures = TIME_SYNC_FAILURE_LIMIT;

    if ((time_sync_step(&service, &next_delay) != 0) ||
        (next_delay != TIME_SYNC_INTERVAL_SECONDS) ||
        service.operation_stopped || (service.consecutive_failures != 0U) ||
        !service.has_synchronized_time ||
        !service.has_last_valid_time ||
        (service.last_valid_unix_time != backend.unix_time) ||
        (time_sync_get_certificate_verification_time(
             &service, &certificate_time) != 0) ||
        (certificate_time != backend.unix_time))
    {
        return 1;
    }

    return 0;
}

/* Verify an alert-delivery failure is reported by the time service. */
static int test_alert_errors_are_reported(void)
{
    fake_time_backend_t backend = {1, 0, 1, 0, 1700000200};
    time_sync_ops_t ops = {
        fake_request_sync,
        fake_read_synchronized_time,
        fake_send_unavailable_alert,
        &backend};
    time_sync_service_t service;
    uint32_t next_delay = 0U;

    if (time_sync_init(&service, &ops) != 0)
    {
        return 1;
    }

    (void)time_sync_step(&service, &next_delay);
    (void)time_sync_step(&service, &next_delay);
    if ((time_sync_step(&service, &next_delay) == 0) ||
        !service.operation_stopped || (backend.alert_count != 1))
    {
        return 1;
    }

    return 0;
}

/* Verify the last valid epoch can be saved and loaded. */
static int test_last_valid_time_persistence(void)
{
    const char *path = "time_sync_last_time_test.tmp";
    fake_time_backend_t backend = {0, 0, 0, 0, 1700000300};
    time_sync_ops_t ops = {
        fake_request_sync,
        fake_read_synchronized_time,
        fake_send_unavailable_alert,
        &backend};
    time_sync_service_t service;
    time_sync_service_t restored_service;
    uint32_t next_delay = 0U;
    int64_t certificate_time = 0;
    int result = 1;

    (void)remove(path);
    if ((time_sync_init(&service, &ops) != 0) ||
        (time_sync_init(&restored_service, &ops) != 0) ||
        (time_sync_step(&service, &next_delay) != 0) ||
        (time_sync_save_last_valid_time(&service, path) != 0) ||
        (time_sync_load_last_valid_time(&restored_service, path) != 0) ||
        !restored_service.has_last_valid_time ||
        (restored_service.last_valid_unix_time != backend.unix_time) ||
        (time_sync_get_certificate_verification_time(
             &restored_service, &certificate_time) != 0) ||
        (certificate_time != backend.unix_time))
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    if (remove(path) != 0)
    {
        result = 1;
    }
    return result;
}

/* Write raw content to the file at path; returns nonzero on failure. */
static int write_raw(const char *path, const char *content, size_t length)
{
    FILE *file = fopen(path, "wb");
    int failed = 0;

    if (file == NULL)
    {
        return 1;
    }
    if ((length > 0U) && (fwrite(content, 1U, length, file) != length))
    {
        failed = 1;
    }
    if (fclose(file) != 0)
    {
        failed = 1;
    }
    return failed;
}

/* Read the file at path into buffer (NUL-terminated); returns the length. */
static size_t read_raw(const char *path, char *buffer, size_t capacity)
{
    FILE *file = fopen(path, "rb");
    size_t length = 0U;

    if (file != NULL)
    {
        length = fread(buffer, 1U, capacity - 1U, file);
        (void)fclose(file);
    }
    buffer[length] = '\0';
    return length;
}

/*
 * Requirement 4.10: file format of the last valid time (decimal number and
 * newline, unchanged), round trip of small and large values, missing file,
 * corrupt content, negative and out-of-range values. A rejected file leaves
 * the service unchanged.
 */
static int test_last_valid_time_file_format(void)
{
    static const struct
    {
        const char *content;
        int64_t expected;
    } accepted[] = {
        {"1700000300\n", 1700000300},
        {"1700000300", 1700000300},
        {"1\n", 1},
        {"0001700000300\n", 1700000300},
        {"9223372036854775807\n", INT64_MAX},
    };
    static const char *const rejected[] = {
        "",
        "\n",
        "0\n",
        "-1700000300\n",
        "+1700000300\n",
        " 1700000300\n",
        "1700000300 \n",
        "1700000300\n\n",
        "1700000300\r\n",
        "17000x0300\n",
        "9223372036854775808\n",
        "99999999999999999999\n",
        "1700000300\n1700000400\n",
        "00000000000000000000000000001700000300\n",
    };
    static const int64_t round_trip[] = {1, 9, 10, 1700000300, INT64_MAX};
    const char *path = "time_sync_format_test.tmp";
    fake_time_backend_t backend = {0, 0, 0, 0, 1700000300};
    time_sync_ops_t ops = {
        fake_request_sync,
        fake_read_synchronized_time,
        fake_send_unavailable_alert,
        &backend};
    time_sync_service_t service;
    char text[64];
    size_t index;
    int result = 1;

    if (time_sync_init(&service, &ops) != 0)
    {
        return 1;
    }
    for (index = 0U; index < (sizeof(accepted) / sizeof(accepted[0])); index++)
    {
        if ((write_raw(path, accepted[index].content, strlen(accepted[index].content)) != 0) ||
            (time_sync_load_last_valid_time(&service, path) != 0) ||
            !service.has_last_valid_time ||
            (service.last_valid_unix_time != accepted[index].expected))
        {
            (void)printf("  accepted content %u failed\n", (unsigned int)index);
            goto cleanup;
        }
    }
    for (index = 0U; index < (sizeof(rejected) / sizeof(rejected[0])); index++)
    {
        service.last_valid_unix_time = 42;
        if ((write_raw(path, rejected[index], strlen(rejected[index])) != 0) ||
            (time_sync_load_last_valid_time(&service, path) == 0) ||
            (service.last_valid_unix_time != 42))
        {
            (void)printf("  rejected content %u accepted\n", (unsigned int)index);
            goto cleanup;
        }
    }
    /* Saved text is the decimal number and a newline, and loads again. */
    for (index = 0U; index < (sizeof(round_trip) / sizeof(round_trip[0])); index++)
    {
        char expected_text[32];

        service.has_last_valid_time = true;
        (void)snprintf(expected_text, sizeof(expected_text), "%lld\n",
                       (long long)round_trip[index]);
        service.last_valid_unix_time = round_trip[index];
        if ((time_sync_save_last_valid_time(&service, path) != 0) ||
            (read_raw(path, text, sizeof(text)) != strlen(expected_text)) ||
            (strcmp(text, expected_text) != 0))
        {
            (void)printf("  saved text for value %u wrong\n", (unsigned int)index);
            goto cleanup;
        }
        service.last_valid_unix_time = 0;
        if ((time_sync_load_last_valid_time(&service, path) != 0) ||
            (service.last_valid_unix_time != round_trip[index]))
        {
            goto cleanup;
        }
    }
    /* Saving a shorter value truncates the old content. */
    service.last_valid_unix_time = 5;
    if ((time_sync_save_last_valid_time(&service, path) != 0) ||
        (read_raw(path, text, sizeof(text)) != 2U) || (strcmp(text, "5\n") != 0))
    {
        goto cleanup;
    }
    /* Nothing is saved without a valid time, and invalid arguments fail. */
    service.last_valid_unix_time = -5;
    if ((time_sync_save_last_valid_time(&service, path) == 0) ||
        (time_sync_save_last_valid_time(NULL, path) == 0) ||
        (time_sync_save_last_valid_time(&service, NULL) == 0) ||
        (time_sync_load_last_valid_time(NULL, path) == 0) ||
        (time_sync_load_last_valid_time(&service, NULL) == 0))
    {
        goto cleanup;
    }
    service.has_last_valid_time = false;
    service.last_valid_unix_time = 1700000300;
    if (time_sync_save_last_valid_time(&service, path) == 0)
    {
        goto cleanup;
    }
    /* Missing file and a path into a missing directory. */
    (void)remove(path);
    if ((time_sync_load_last_valid_time(&service, path) == 0) ||
        service.has_last_valid_time ||
        (time_sync_save_last_valid_time(&service, "/nonexistent/dir/time.tmp") == 0))
    {
        goto cleanup;
    }
    service.has_last_valid_time = true;
    if (time_sync_save_last_valid_time(&service, "/nonexistent/dir/time.tmp") == 0)
    {
        goto cleanup;
    }
    result = 0;

cleanup:
    (void)remove(path);
    return result;
}

/* Run the time synchronization unit tests. */
int main(void)
{
    if ((test_startup_retry_and_stop() != 0) ||
        (test_recovery_and_hourly_sync() != 0) ||
        (test_alert_errors_are_reported() != 0) ||
        (test_last_valid_time_persistence() != 0) ||
        (test_last_valid_time_file_format() != 0))
    {
        (void)fputs("time_sync tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("time_sync tests passed");
    return EXIT_SUCCESS;
}
