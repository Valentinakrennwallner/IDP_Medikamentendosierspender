# Notifications module

`telegram_send_message()` posts a text reminder or alert to the Telegram Bot
API over HTTPS. It verifies the peer and hostname, pins certificate validity
checking to the supplied trusted epoch, restricts the URL to HTTPS, uses a
bounded request timeout, and requires a successful Telegram API response.
`telegram_send_message_with_time()` obtains certificate time from the
time-sync service: current NTP time when synchronized, otherwise the saved
last-valid epoch (Design Document, Chapter 2, Section 2.1, and Chapter 6,
Section 6.2, Requirement 4.10).
The gateway does not call these functions directly from the BLE or time
threads: it queues the texts in `notifier` (below), whose thread calls
`telegram_send_message()`. The warning texts, including "dispenser not
reachable" for the heartbeat timeout (Requirement 3.5), come from
`alerts.c`. HTTPS only is set with `CURLOPT_PROTOCOLS_STR` (libcurl 7.85 or
newer; the older `CURLOPT_PROTOCOLS` is deprecated).

Deviation (name only, behaviour as specified): Design Document, Chapter 2,
Section 2.1 names `telegram_send()`; the implementation is
`telegram_send_message()` (and `telegram_send_message_with_time()`). The
function was not renamed.

Example call:

```c
telegram_result_t result = telegram_send_message_with_time(
    bot_token, chat_id, reminder_text, &time_sync);
if (result != TELEGRAM_RESULT_OK) {
    /* Handle/report the failure without logging message contents or secrets. */
}
```

Provide the bot token and chat ID from the protected device configuration.
Never log these values or the message body. Build only the minimum reminder
or warning text required (Chapter 6, Sections 6.1–6.2, Requirements 1.2,
1.10–1.11, 2.6, 2.10, 2.13, 3.5, and 4.5).

The request URL and the POST body are built without `<stdio.h>` and
without heap memory (MISRA C:2012 Rules 21.6 and 21.3):
`telegram_build_url()` and `telegram_build_post_fields()` concatenate the
parts with `bounded_text_append()` (`src/text`) into fixed buffers sized for
the longest accepted token (128 characters), chat id (128) and message
(4096 bytes, URL-encoded up to three bytes each). A request that does not
fit is not sent (`TELEGRAM_RESULT_REQUEST_FAILED`, as before). Both buffers
are wiped with `OPENSSL_cleanse()` after the request, since they hold the
token and the text. The two builders are public only for the host tests
(`telegram_tests`).

Stack use: the two buffers are local arrays of `telegram_send_message()`,
192 bytes (`TELEGRAM_URL_CAPACITY`) and 12704 bytes
(`TELEGRAM_POST_CAPACITY`), together about 12.6 KiB. The function runs in
the sending thread of `notifier`, which `notifier_start()` creates with
default attributes (`pthread_create(..., NULL, ...)`, no
`pthread_attr_setstacksize()`). With glibc the default thread stack is the
`RLIMIT_STACK` soft limit, 8 MiB on Ubuntu (`ulimit -s` = 8192), so the
buffers use well under 1 % of it, plus what libcurl and OpenSSL need. If a
custom stack size is ever set for this thread, it must stay far above
these 12.6 KiB, or the buffers must be moved to static storage.

This implementation requires libcurl built with the OpenSSL TLS backend so
the certificate verification epoch can be set. It returns an explicit error
when the backend is unavailable. The application must load the saved time
before its first HTTPS request and surface any non-success result.

## Sending thread with queue and retries (`notifier`, task 27, step 3)

`notifier.c` sends the Telegram texts (reminders and warnings) in its own
thread, so the BLE thread, the time thread and `main()` never wait for an
HTTPS request (up to 20 s):

- `notifier_post()` copies the text into a fixed queue of 16 texts (at most
  767 characters each) and returns at once. If the queue is full, the oldest
  text is dropped and counted, so the newest warning is kept.
- The thread sends the texts in order. A failed send is repeated after 10 s,
  20 s, 40 s ... up to 5 min between attempts, without an attempt limit,
  until the Telegram API is reachable again, so a network or Telegram outage
  does not lose a warning (Extended Security Document, Threat D3). Later
  texts wait in the queue in order; failed attempts are counted.
- `notifier_stop()` wakes the thread at once (a send in progress is
  finished first); texts still queued are discarded and counted.
- The send function is passed in (`notifier_config_t`): the gateway passes
  one that reads the certificate time from `time_service` and calls
  `telegram_send_message()`. Texts are never logged; only the counters may be
  logged.
- No memory is allocated; the queue is part of `notifier_t` (about 12 KiB).
