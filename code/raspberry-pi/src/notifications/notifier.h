#ifndef NOTIFIER_H
#define NOTIFIER_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Sends Telegram texts (reminders and warnings) in its own thread from a
 * fixed-size queue, so that no other thread waits for an HTTPS request (up
 * to 20 s). A failed send is repeated with a growing pause until the
 * Telegram API is reachable again, so a network or Telegram outage does not
 * lose a warning (Extended Security Document, Threat D3).
 * Design Document, Chapter 2, Section 2.1 (Telegram connection), and
 * Chapter 6, Section 6.1, Requirements 1.2, 1.6, 1.11, 2.6, 2.10, 2.13 and
 * 3.5, and Section 6.2, Requirement 4.5.
 *
 * notifier_post() never blocks on the network, so it may be called from the
 * BLE thread, from the time thread (with its lock held) and from main().
 * Texts are copied; they are never logged.
 */

/* Number of texts waiting to be sent. */
#define NOTIFIER_QUEUE_CAPACITY 16U
/* Longest text including NUL (a reminder lists up to 8 medication names). */
#define NOTIFIER_TEXT_CAPACITY 768U

/*
 * Sends one text; returns 0 on success and nonzero if it should be tried
 * again later. Runs on the notifier thread only.
 */
typedef int (*notifier_send_fn)(void *context, const char *text);

typedef struct
{
    notifier_send_fn send;
    void *context;
    /* Pause after the first failed attempt; doubled after each failure. */
    uint32_t first_retry_ms;
    /* Longest pause between two attempts; repeated without limit. */
    uint32_t max_retry_ms;
} notifier_config_t;

/* Values used by the gateway: 10 s, doubling up to 5 min, no attempt limit. */
#define NOTIFIER_FIRST_RETRY_MS 10000U
#define NOTIFIER_MAX_RETRY_MS 300000U

typedef struct
{
    uint32_t sent;
    /* Failed send attempts (each one is repeated; no text is given up). */
    uint32_t failed;
    /* Texts dropped because the queue was full (the oldest is dropped). */
    uint32_t dropped;
    /* Texts still queued when the notifier was stopped. */
    uint32_t discarded;
} notifier_counters_t;

typedef struct
{
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    notifier_config_t config;
    char texts[NOTIFIER_QUEUE_CAPACITY][NOTIFIER_TEXT_CAPACITY];
    size_t head;
    size_t count;
    notifier_counters_t counters;
    bool initialised;
    bool thread_running;
    bool stop_requested;
} notifier_t;

/*
 * Prepare an empty queue. Returns 0 on success, -1 if the configuration is
 * incomplete (send function, retry times > 0, first <= max)
 * or the lock cannot be created.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
int notifier_init(notifier_t *notifier, const notifier_config_t *config);

/*
 * Start the sending thread. Returns 0 on success.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
int notifier_start(notifier_t *notifier);

/*
 * Copy a text into the queue and wake the thread; never waits for the
 * network. If the queue is full the oldest text is dropped (counted), so
 * the newest warning is kept. Returns 0 if queued, -1 for a NULL, empty or
 * too long text (not queued).
 * Design Document, Chapter 6, Section 6.2, Requirement 4.5.
 */
int notifier_post(notifier_t *notifier, const char *text);

/*
 * Stop and join the thread; it is woken at once, but a send that is in
 * progress is completed first. Texts still queued are discarded (counted).
 */
void notifier_stop(notifier_t *notifier);

/* Release the lock and condition variable after notifier_stop(). */
void notifier_destroy(notifier_t *notifier);

/* Locked copy of the counters (for status logging and tests). */
notifier_counters_t notifier_get_counters(notifier_t *notifier);

/* Number of texts in the queue (for tests). */
size_t notifier_pending(notifier_t *notifier);

#endif
