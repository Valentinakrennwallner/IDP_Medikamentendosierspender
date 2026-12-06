#include <stdio.h>
#include <stdlib.h>

#include "link_supervisor.h"

/*
 * Host tests for the supervision of the BLE connection
 * (components/link_supervisor) with an injected millisecond clock and a
 * fake heartbeat sender. Design Document, Chapter 3 (ESP32 flowchart), and
 * Chapter 6, Section 6.1, Requirements 1.7, 3.2, 3.4 and 3.5.
 */

#define SECOND_MS UINT64_C(1000)

typedef struct
{
    unsigned int sent;
    unsigned int busy_left;
    int result;
} fake_sender_t;

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "link_supervisor_test: check failed at line %d\n", line);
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

/* Fake heartbeat sender: busy for busy_left calls, then result. */
static int fake_send(void *context)
{
    fake_sender_t *sender = (fake_sender_t *)context;

    if (sender->busy_left > 0U)
    {
        sender->busy_left--;
        return HEARTBEAT_SEND_BUSY;
    }
    if (sender->result == 0)
    {
        sender->sent++;
    }
    return sender->result;
}

/* One tick without pending reports. */
static void tick(link_supervisor_t *supervisor, uint64_t now_ms, fake_sender_t *sender,
                 link_supervisor_actions_t *actions)
{
    link_supervisor_tick(supervisor, now_ms, 0U, fake_send, sender, actions);
}

/* Flowchart: no heartbeat before a valid STARTUP, then every 30 s. */
static int test_heartbeat_starts_after_startup(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;
    fake_sender_t sender = {0U, 0U, 0};

    link_supervisor_init(&supervisor);
    link_supervisor_on_authenticated(&supervisor);
    tick(&supervisor, 60U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 0U);
    CHECK(!link_supervisor_heartbeat_running(&supervisor));
    /* STARTUP without an authenticated connection is ignored. */
    link_supervisor_init(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    CHECK(!link_supervisor_heartbeat_running(&supervisor));

    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 100U * SECOND_MS);
    CHECK(link_supervisor_heartbeat_running(&supervisor));
    tick(&supervisor, 129U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 0U);
    tick(&supervisor, 130U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    CHECK(link_supervisor_on_acknowledgement(&supervisor, 131U * SECOND_MS) == 0);
    tick(&supervisor, 160U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 2U);
    CHECK(!actions.disconnect && !actions.autonomous_entered);
    /* A second STARTUP on the same connection does not restart it. */
    link_supervisor_on_startup_valid(&supervisor, 161U * SECOND_MS);
    tick(&supervisor, 190U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 3U);
    return 0;
}

/* Requirement 3.2: 2 min without acknowledgement: disconnect, autonomous. */
static int test_acknowledgement_timeout(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;
    fake_sender_t sender = {0U, 0U, 0};

    link_supervisor_init(&supervisor);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    tick(&supervisor, 30U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    tick(&supervisor, 149U * SECOND_MS, &sender, &actions);
    CHECK(!actions.disconnect);
    tick(&supervisor, 150U * SECOND_MS, &sender, &actions);
    CHECK(actions.disconnect && actions.autonomous_entered);
    /* The stack reports the disconnect afterwards: no second transition. */
    link_supervisor_on_disconnected(&supervisor, 151U * SECOND_MS, &actions);
    CHECK(!actions.autonomous_entered);
    CHECK(!link_supervisor_heartbeat_running(&supervisor));
    /* No acknowledgement without a running heartbeat. */
    CHECK(link_supervisor_on_acknowledgement(&supervisor, 152U * SECOND_MS) == -1);
    return 0;
}

/* Requirement 3.2: a disconnect by the stack starts the autonomous mode. */
static int test_stack_disconnect(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;
    fake_sender_t sender = {0U, 0U, 0};

    link_supervisor_init(&supervisor);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    link_supervisor_on_disconnected(&supervisor, 10U * SECOND_MS, &actions);
    CHECK(actions.autonomous_entered && !actions.disconnect);
    tick(&supervisor, 60U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 0U);
    /* Disconnect before the heartbeat started: no autonomous transition. */
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_disconnected(&supervisor, 70U * SECOND_MS, &actions);
    CHECK(!actions.autonomous_entered);
    /* Reconnect: heartbeat again after the next valid STARTUP. */
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 80U * SECOND_MS);
    tick(&supervisor, 110U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    return 0;
}

/* Decision 3A: a busy transport retries at the next tick, no disconnect. */
static int test_busy_heartbeat(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;
    fake_sender_t sender = {0U, 2U, 0};

    link_supervisor_init(&supervisor);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    tick(&supervisor, 30U * SECOND_MS, &sender, &actions);
    tick(&supervisor, 31U * SECOND_MS, &sender, &actions);
    CHECK((sender.sent == 0U) && !actions.disconnect);
    tick(&supervisor, 32U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    /* A real send failure ends the connection. */
    sender.result = -1;
    tick(&supervisor, 62U * SECOND_MS, &sender, &actions);
    CHECK(actions.disconnect && actions.autonomous_entered);
    return 0;
}

/* Decision 4A: flush at every tick while authenticated and reports wait. */
static int test_flush_rule(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;

    link_supervisor_init(&supervisor);
    link_supervisor_tick(&supervisor, 0U, 3U, fake_send, NULL, &actions);
    CHECK(!actions.flush_reports);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_tick(&supervisor, 1000U, 0U, fake_send, NULL, &actions);
    CHECK(!actions.flush_reports);
    /* Also before STARTUP (buffered reports after a reconnect). */
    link_supervisor_tick(&supervisor, 2000U, 2U, fake_send, NULL, &actions);
    CHECK(actions.flush_reports);
    link_supervisor_on_disconnected(&supervisor, 3000U, &actions);
    link_supervisor_tick(&supervisor, 4000U, 2U, fake_send, NULL, &actions);
    CHECK(!actions.flush_reports);
    return 0;
}

/* Decision 5A: no heartbeat after DAY_END, also not after a reconnect. */
static int test_no_heartbeat_after_day_end(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;
    fake_sender_t sender = {0U, 0U, 0};

    link_supervisor_init(&supervisor);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    tick(&supervisor, 30U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    link_supervisor_on_day_end_sent(&supervisor);
    CHECK(!link_supervisor_heartbeat_running(&supervisor));
    tick(&supervisor, 300U * SECOND_MS, &sender, &actions);
    CHECK((sender.sent == 1U) && !actions.disconnect);
    /* Reconnect during the day-end wait: still no heartbeat. */
    link_supervisor_on_disconnected(&supervisor, 301U * SECOND_MS, &actions);
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 302U * SECOND_MS);
    tick(&supervisor, 400U * SECOND_MS, &sender, &actions);
    CHECK(sender.sent == 1U);
    CHECK(!link_supervisor_heartbeat_running(&supervisor));
    return 0;
}

/* Missing arguments change nothing. */
static int test_arguments(void)
{
    link_supervisor_t supervisor;
    link_supervisor_actions_t actions;

    link_supervisor_init(NULL);
    link_supervisor_on_authenticated(NULL);
    link_supervisor_on_startup_valid(NULL, 0U);
    link_supervisor_on_day_end_sent(NULL);
    link_supervisor_on_disconnected(NULL, 0U, &actions);
    link_supervisor_tick(NULL, 0U, 0U, fake_send, NULL, &actions);
    CHECK(link_supervisor_on_acknowledgement(NULL, 0U) == -1);
    CHECK(!link_supervisor_heartbeat_running(NULL));
    link_supervisor_init(&supervisor);
    link_supervisor_on_disconnected(&supervisor, 0U, NULL);
    link_supervisor_tick(&supervisor, 0U, 0U, fake_send, NULL, NULL);
    /* Heartbeat due but no sender: treated as a send failure. */
    link_supervisor_on_authenticated(&supervisor);
    link_supervisor_on_startup_valid(&supervisor, 0U);
    link_supervisor_tick(&supervisor, 30U * SECOND_MS, 0U, NULL, NULL, &actions);
    CHECK(actions.disconnect);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_heartbeat_starts_after_startup();
    failures += test_acknowledgement_timeout();
    failures += test_stack_disconnect();
    failures += test_busy_heartbeat();
    failures += test_flush_rule();
    failures += test_no_heartbeat_after_day_end();
    failures += test_arguments();

    if (failures != 0)
    {
        (void)fprintf(stderr, "link_supervisor_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("link_supervisor_test: all tests passed\n");
    return EXIT_SUCCESS;
}
