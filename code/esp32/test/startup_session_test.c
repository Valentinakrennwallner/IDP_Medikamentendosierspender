#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "startup_session.h"

/*
 * Host tests for the start-up connection logic (components/startup_session)
 * with an injected millisecond clock. STARTUP payloads are built with the
 * shared encoder (code/protocol). Design Document, Chapter 3 (ESP32
 * flowchart), and Chapter 6, Section 6.1, Requirements 1.4, 1.5, 2.11,
 * 3.1, 3.2 and 3.3.
 */

#define HOURS(h) ((uint32_t)(h) * 3600U)
/* 2026-11-29 10:00 local time (CET); inside the accepted clock range. */
#define TEST_UNIX INT64_C(1795942800)
/* 2025-01-01T00:00:00Z: before the accepted clock range. */
#define TOO_EARLY_UNIX INT64_C(1735689600)
#define PAYLOAD_CAPACITY (STARTUP_MESSAGE_HEADER_SIZE + (20U * STARTUP_MESSAGE_ENTRY_SIZE))

typedef struct
{
    uint8_t bytes[PAYLOAD_CAPACITY];
    size_t size;
} payload_t;

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "startup_session_test: check failed at line %d\n", line);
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

/* Three intakes as in Design Document, Chapter 3, Table 6. */
static const startup_schedule_entry_t table6_entries[] = {
    {HOURS(7), 100U},
    {HOURS(12), 200U},
    {HOURS(18), 100U},
};
static const startup_daily_schedule_t table6_schedule = {table6_entries, 3U};

/* A different schedule, used to show that a reconnect ignores it. */
static const startup_schedule_entry_t other_entries[] = {
    {HOURS(9), 500U},
};
static const startup_daily_schedule_t other_schedule = {other_entries, 1U};

/* Readable but overlapping 1 h windows: rejected by dosing_table_create(). */
static const startup_schedule_entry_t overlap_entries[] = {
    {HOURS(7), 100U},
    {HOURS(7) + 1800U, 100U},
};
static const startup_daily_schedule_t overlap_schedule = {overlap_entries, 2U};

/* Encode a STARTUP payload; returns false on failure. */
static bool make_payload(const startup_daily_schedule_t *schedule, int64_t unix_seconds,
                         payload_t *payload)
{
    return startup_message_encode(schedule, unix_seconds, payload->bytes,
                                  sizeof(payload->bytes), &payload->size) == 0;
}

/* True if no action is requested. */
static bool no_actions(const startup_session_actions_t *actions)
{
    return !actions->set_time && !actions->show_no_schedule && !actions->clear_no_schedule &&
           !actions->report_no_time_active && !actions->report_no_time_cleared &&
           !actions->disconnect;
}

/* Requirements 3.1 and 3.3: flashing red after 3 x 5 s without STARTUP, once. */
static int test_no_schedule_after_three_attempts(void)
{
    startup_session_t session;
    startup_session_actions_t actions;

    CHECK(STARTUP_SESSION_NO_SCHEDULE_DELAY_MS == UINT32_C(15000));
    startup_session_init(&session, 1000U);
    startup_session_tick(&session, 1000U + 14999U, &actions);
    CHECK(no_actions(&actions));
    startup_session_tick(&session, 1000U + 15000U, &actions);
    CHECK(actions.show_no_schedule);
    CHECK(!actions.disconnect && !actions.report_no_time_active);
    startup_session_tick(&session, 30000U, &actions);
    CHECK(no_actions(&actions));
    CHECK(!startup_session_has_schedule(&session));
    return 0;
}

/* Requirements 1.4, 1.5: first valid STARTUP sets time and keeps the schedule. */
static int test_valid_startup_before_timeout(void)
{
    startup_session_t session;
    startup_session_actions_t actions;
    startup_schedule_entry_t copy[DOSING_MAX_INTAKES];
    size_t count = 0U;
    payload_t payload;

    startup_session_init(&session, 0U);
    startup_session_on_connected(&session, 3000U);
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_SCHEDULE_ACCEPTED);
    CHECK(actions.set_time && (actions.unix_seconds == TEST_UNIX));
    CHECK(!actions.clear_no_schedule && !actions.report_no_time_cleared && !actions.disconnect);
    CHECK(startup_session_has_schedule(&session));
    CHECK(startup_session_get_schedule(&session, copy, DOSING_MAX_INTAKES, &count));
    CHECK(count == 3U);
    CHECK(memcmp(copy, table6_entries, sizeof(table6_entries)) == 0);

    /* No flashing and no STARTUP timeout afterwards. */
    startup_session_tick(&session, 60000U, &actions);
    CHECK(no_actions(&actions));
    return 0;
}

/* Requirement 3.3: a STARTUP after the flashing started stops it. */
static int test_valid_startup_after_flashing(void)
{
    startup_session_t session;
    startup_session_actions_t actions;
    payload_t payload;

    startup_session_init(&session, 0U);
    startup_session_tick(&session, 15000U, &actions);
    CHECK(actions.show_no_schedule);
    startup_session_on_connected(&session, 40000U);
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_SCHEDULE_ACCEPTED);
    CHECK(actions.clear_no_schedule && actions.set_time);
    CHECK(!actions.report_no_time_cleared);
    return 0;
}

/* Decision 4A: missing STARTUP 10 s after the handshake, FAULT only on change. */
static int test_missing_startup(void)
{
    startup_session_t session;
    startup_session_actions_t actions;
    payload_t payload;

    startup_session_init(&session, 0U);
    startup_session_on_connected(&session, 2000U);
    startup_session_tick(&session, 2000U + 9999U, &actions);
    CHECK(no_actions(&actions));
    startup_session_tick(&session, 2000U + 10000U, &actions);
    CHECK(actions.report_no_time_active && actions.disconnect);
    /* Not repeated on the same connection. */
    startup_session_tick(&session, 13000U, &actions);
    CHECK(!actions.disconnect && !actions.report_no_time_active);
    startup_session_on_disconnected(&session);

    /* Second connection, again no STARTUP: disconnect, but no new FAULT. */
    startup_session_on_connected(&session, 20000U);
    startup_session_tick(&session, 30000U, &actions);
    CHECK(actions.disconnect && !actions.report_no_time_active);
    startup_session_on_disconnected(&session);

    /* Third connection with a valid STARTUP: FAULT cleared once, LED back. */
    startup_session_on_connected(&session, 40000U);
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_SCHEDULE_ACCEPTED);
    CHECK(actions.report_no_time_cleared && actions.clear_no_schedule && actions.set_time);
    CHECK(!actions.disconnect);
    return 0;
}

/* A disconnect before the timeout stops the STARTUP wait. */
static int test_disconnect_before_timeout(void)
{
    startup_session_t session;
    startup_session_actions_t actions;

    startup_session_init(&session, 0U);
    startup_session_on_connected(&session, 1000U);
    startup_session_on_disconnected(&session);
    startup_session_tick(&session, 12000U, &actions);
    CHECK(!actions.disconnect && !actions.report_no_time_active);
    return 0;
}

/* Check that a payload is rejected before the first schedule. */
static int expect_rejected(startup_session_t *session, const uint8_t *bytes, size_t size,
                           bool fault_expected)
{
    startup_session_actions_t actions;

    CHECK(startup_session_on_startup(session, bytes, size, &actions) ==
          STARTUP_SESSION_REJECTED);
    CHECK(actions.disconnect && !actions.set_time);
    CHECK(actions.report_no_time_active == fault_expected);
    CHECK(!startup_session_has_schedule(session));
    return 0;
}

/* Decisions 4A and 5A: invalid STARTUP payloads before the first schedule. */
static int test_invalid_startup(void)
{
    startup_session_t session;
    payload_t payload;
    startup_schedule_entry_t many[DOSING_MAX_INTAKES + 1U];
    startup_daily_schedule_t many_schedule = {many, DOSING_MAX_INTAKES + 1U};
    const startup_schedule_entry_t heavy[] = {{HOURS(7), 60000U}, {HOURS(12), 50000U}};
    const startup_daily_schedule_t heavy_schedule = {heavy, 2U};
    uint32_t index;
    int failures = 0;

    for (index = 0U; index < (DOSING_MAX_INTAKES + 1U); index++)
    {
        many[index].intake_time_seconds = HOURS(index) + 60U;
        many[index].target_weight_milligrams = 100U;
    }

    startup_session_init(&session, 0U);
    startup_session_on_connected(&session, 0U);

    /* First invalid payload reports FAULT "no time", later ones do not. */
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    payload.bytes[0] = 2U; /* unsupported version */
    failures += expect_rejected(&session, payload.bytes, payload.size, true);

    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    failures += expect_rejected(&session, payload.bytes, payload.size - 1U, false);
    failures += expect_rejected(&session, payload.bytes, 0U, false);
    failures += expect_rejected(&session, NULL, payload.size, false);

    /* Time outside the accepted clock range. */
    CHECK(make_payload(&table6_schedule, TOO_EARLY_UNIX, &payload));
    failures += expect_rejected(&session, payload.bytes, payload.size, false);

    /* More intakes than the table holds (payload too large). */
    CHECK(make_payload(&many_schedule, TEST_UNIX, &payload));
    failures += expect_rejected(&session, payload.bytes, payload.size, false);

    /* Readable, but the table cannot be built: overlap, over 100 g. */
    CHECK(make_payload(&overlap_schedule, TEST_UNIX, &payload));
    failures += expect_rejected(&session, payload.bytes, payload.size, false);
    CHECK(make_payload(&heavy_schedule, TEST_UNIX, &payload));
    failures += expect_rejected(&session, payload.bytes, payload.size, false);
    return (failures != 0) ? 1 : 0;
}

/* Requirement 3.2, decision 6A: on a reconnect only the time is taken. */
static int test_reconnect(void)
{
    startup_session_t session;
    startup_session_actions_t actions;
    startup_schedule_entry_t copy[DOSING_MAX_INTAKES];
    size_t count = 0U;
    payload_t payload;

    startup_session_init(&session, 0U);
    startup_session_on_connected(&session, 0U);
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_SCHEDULE_ACCEPTED);
    startup_session_on_disconnected(&session);

    /* New time, different schedule: time taken, schedule kept. */
    startup_session_on_connected(&session, 100000U);
    CHECK(make_payload(&other_schedule, TEST_UNIX + 3600, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_TIME_UPDATED);
    CHECK(actions.set_time && (actions.unix_seconds == (TEST_UNIX + 3600)));
    CHECK(!actions.disconnect && !actions.report_no_time_active);
    CHECK(startup_session_get_schedule(&session, copy, DOSING_MAX_INTAKES, &count));
    CHECK((count == 3U) && (memcmp(copy, table6_entries, sizeof(table6_entries)) == 0));

    /* Schedule part that would not fit the table: ignored, time taken. */
    CHECK(make_payload(&overlap_schedule, TEST_UNIX + 7200, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_TIME_UPDATED);
    CHECK(actions.unix_seconds == (TEST_UNIX + 7200));
    startup_session_on_disconnected(&session);

    /* Unreadable STARTUP on a reconnect: disconnect only, no FAULT. */
    startup_session_on_connected(&session, 200000U);
    CHECK(startup_session_on_startup(&session, payload.bytes, 3U, &actions) ==
          STARTUP_SESSION_REJECTED);
    CHECK(actions.disconnect && !actions.report_no_time_active && !actions.set_time);
    startup_session_on_disconnected(&session);

    /* Missing STARTUP on a reconnect: disconnect only, no FAULT, no LED. */
    startup_session_on_connected(&session, 300000U);
    startup_session_tick(&session, 310000U, &actions);
    CHECK(actions.disconnect && !actions.report_no_time_active && !actions.show_no_schedule);
    CHECK(startup_session_has_schedule(&session));
    return 0;
}

/* A monotonic time before the reference point counts as expired. */
static int test_time_before_reference(void)
{
    startup_session_t session;
    startup_session_actions_t actions;

    startup_session_init(&session, 50000U);
    startup_session_tick(&session, 1000U, &actions);
    CHECK(actions.show_no_schedule);
    startup_session_on_connected(&session, 60000U);
    startup_session_tick(&session, 59000U, &actions);
    CHECK(actions.disconnect && actions.report_no_time_active);
    return 0;
}

/* Getter limits and missing arguments. */
static int test_arguments(void)
{
    startup_session_t session;
    startup_session_actions_t actions;
    startup_schedule_entry_t copy[2];
    size_t count = 99U;
    payload_t payload;

    startup_session_init(&session, 0U);
    CHECK(!startup_session_get_schedule(&session, copy, 2U, &count));
    CHECK(count == 99U);
    CHECK(make_payload(&table6_schedule, TEST_UNIX, &payload));
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_SCHEDULE_ACCEPTED);
    CHECK(!startup_session_get_schedule(&session, copy, 2U, &count));
    CHECK(!startup_session_get_schedule(&session, NULL, 4U, &count));
    CHECK(!startup_session_get_schedule(NULL, copy, 2U, &count));
    CHECK(startup_session_on_startup(NULL, payload.bytes, payload.size, &actions) ==
          STARTUP_SESSION_REJECTED);
    CHECK(startup_session_on_startup(&session, payload.bytes, payload.size, NULL) ==
          STARTUP_SESSION_REJECTED);
    CHECK(!startup_session_has_schedule(NULL));
    startup_session_init(NULL, 0U);
    startup_session_on_connected(NULL, 0U);
    startup_session_on_disconnected(NULL);
    startup_session_tick(NULL, 0U, &actions);
    startup_session_tick(&session, 0U, NULL);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_no_schedule_after_three_attempts();
    failures += test_valid_startup_before_timeout();
    failures += test_valid_startup_after_flashing();
    failures += test_missing_startup();
    failures += test_disconnect_before_timeout();
    failures += test_invalid_startup();
    failures += test_reconnect();
    failures += test_time_before_reference();
    failures += test_arguments();

    if (failures != 0)
    {
        (void)fprintf(stderr, "startup_session_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("startup_session_test: all tests passed\n");
    return EXIT_SUCCESS;
}
