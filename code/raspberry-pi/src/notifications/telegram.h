#ifndef TELEGRAM_H
#define TELEGRAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../time_sync/time_sync.h"

typedef enum
{
    TELEGRAM_RESULT_OK = 0,
    TELEGRAM_RESULT_INVALID_ARGUMENT,
    TELEGRAM_RESULT_TRUSTED_TIME_UNAVAILABLE,
    TELEGRAM_RESULT_INITIALIZATION_FAILED,
    TELEGRAM_RESULT_TLS_BACKEND_UNSUPPORTED,
    TELEGRAM_RESULT_REQUEST_FAILED,
    TELEGRAM_RESULT_API_REJECTED
} telegram_result_t;

/*
 * Send one minimal Telegram Bot API text message over HTTPS. The supplied
 * epoch is used for certificate validity checks; use the last saved valid
 * epoch until NTP is synchronized.
 */
telegram_result_t telegram_send_message(const char *bot_token,
                                        const char *chat_id,
                                        const char *message,
                                        int64_t certificate_time_unix);

/*
 * Build the request URL "https://api.telegram.org/bot<token>/sendMessage".
 * Returns false and an empty text if an argument is NULL or it does not
 * fit. Used by telegram_send_message(); public for the host tests.
 */
bool telegram_build_url(const char *bot_token, char *url, size_t capacity);

/*
 * Build the POST body "chat_id=<id>&text=<text>" from the URL-encoded chat
 * id and message. Returns false and an empty text if an argument is NULL or
 * it does not fit. Used by telegram_send_message(); public for the host
 * tests.
 */
bool telegram_build_post_fields(const char *encoded_chat_id,
                                const char *encoded_message,
                                char *post_fields,
                                size_t capacity);

/* Select synchronized or persisted certificate time, then send the message. */
telegram_result_t telegram_send_message_with_time(
    const char *bot_token,
    const char *chat_id,
    const char *message,
    const time_sync_service_t *time_sync);

#endif
