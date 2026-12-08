#include "../src/notifications/telegram.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Provide callbacks so tests can create a valid time-sync service. */
static int test_request_sync(void *context)
{
    (void)context;
    return 0;
}

/* Return a positive test epoch as the synchronized wall clock. */
static int test_read_synchronized_time(void *context, int64_t *unix_time)
{
    (void)context;
    *unix_time = INT64_C(1700000000);
    return 0;
}

/* Accept the callback shape without making an actual Telegram request. */
static int test_send_time_alert(void *context)
{
    (void)context;
    return 0;
}

/* Ensure invalid Telegram inputs fail before any HTTPS request is made. */
static int test_rejects_invalid_inputs(void)
{
    if (telegram_send_message(NULL, "12345", "Reminder", INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (telegram_send_message("123:token", "", "Reminder", INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (telegram_send_message("123:token", "12345", "", INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (telegram_send_message("123/token", "12345", "Reminder",
                              INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (telegram_send_message("not-a-token", "12345", "Reminder",
                              INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (telegram_send_message("123:token", "12345", "Reminder", 0) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }

    return 0;
}

/* Ensure HTTPS delivery refuses to run when no trusted certificate time exists. */
static int test_requires_trusted_certificate_time(void)
{
    time_sync_ops_t ops = {
        test_request_sync,
        test_read_synchronized_time,
        test_send_time_alert,
        NULL};
    time_sync_service_t time_sync;
    int64_t certificate_time = 0;

    if ((time_sync_init(&time_sync, &ops) != 0) ||
        (time_sync_get_certificate_verification_time(
             &time_sync, &certificate_time) == 0))
    {
        return 1;
    }

    if (telegram_send_message_with_time("123:token", "12345", "Reminder",
                                        &time_sync) !=
        TELEGRAM_RESULT_TRUSTED_TIME_UNAVAILABLE)
    {
        return 1;
    }

    return 0;
}

/*
 * The request URL and POST body are built without snprintf(): exact text,
 * exact buffer boundary, truncation and NULL arguments return false with an
 * empty text (the request is then not sent).
 */
static int test_build_request(void)
{
    static const char url_text[] = "https://api.telegram.org/bot123:token/sendMessage";
    static const char body_text[] = "chat_id=-100&text=Erinnerung%3A%20Bitte";
    char url[sizeof(url_text)];
    char body[sizeof(body_text)];
    char long_token[200];

    if (!telegram_build_url("123:token", url, sizeof(url)) || (strcmp(url, url_text) != 0) ||
        telegram_build_url("123:token", url, sizeof(url) - 1U) || (url[0] != '\0') ||
        telegram_build_url(NULL, url, sizeof(url)) || (url[0] != '\0') ||
        telegram_build_url("123:token", NULL, sizeof(url)) ||
        telegram_build_url("123:token", url, 0U))
    {
        return 1;
    }
    if (!telegram_build_post_fields("-100", "Erinnerung%3A%20Bitte", body, sizeof(body)) ||
        (strcmp(body, body_text) != 0) ||
        telegram_build_post_fields("-100", "Erinnerung%3A%20Bitte", body, sizeof(body) - 1U) ||
        (body[0] != '\0') ||
        telegram_build_post_fields(NULL, "x", body, sizeof(body)) ||
        telegram_build_post_fields("-100", NULL, body, sizeof(body)) ||
        telegram_build_post_fields("-100", "x", NULL, sizeof(body)))
    {
        return 1;
    }
    /* A token longer than the accepted maximum is refused before any request. */
    (void)memset(long_token, '1', sizeof(long_token));
    long_token[100] = ':';
    long_token[sizeof(long_token) - 1U] = '\0';
    if (telegram_send_message(long_token, "12345", "Reminder", INT64_C(1700000000)) !=
        TELEGRAM_RESULT_INVALID_ARGUMENT)
    {
        return 1;
    }
    return 0;
}

/* Run notification input and trusted-time checks without contacting Telegram. */
int main(void)
{
    if ((test_rejects_invalid_inputs() != 0) ||
        (test_requires_trusted_certificate_time() != 0) ||
        (test_build_request() != 0))
    {
        (void)fputs("telegram tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("telegram tests passed");
    return EXIT_SUCCESS;
}
