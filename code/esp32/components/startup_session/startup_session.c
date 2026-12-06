#include "startup_session.h"

#include <string.h>

#include "startup_receiver.h"
#include "wall_clock.h"

/*
 * Reset all actions to "nothing to do".
 * Design Document, Chapter 6, Section 6.1, Requirement 3.3.
 */
static void startup_session_clear_actions(startup_session_actions_t *actions)
{
    actions->set_time = false;
    actions->unix_seconds = 0;
    actions->show_no_schedule = false;
    actions->clear_no_schedule = false;
    actions->report_no_time_active = false;
    actions->report_no_time_cleared = false;
    actions->disconnect = false;
}

/*
 * True if at least duration_ms have passed since reference_ms; a monotonic
 * time before the reference counts as expired (fail closed).
 * Design Document, Chapter 6, Section 6.1, Requirements 3.1 and 3.3.
 */
static bool startup_session_expired(uint64_t reference_ms, uint64_t now_ms, uint32_t duration_ms)
{
    return (now_ms < reference_ms) || ((now_ms - reference_ms) >= (uint64_t)duration_ms);
}

/*
 * A STARTUP before the first valid one was missing or invalid: report
 * FAULT "no time" once (until it is cleared) and disconnect, so that the
 * Raspberry Pi reconnects and sends it again. On a reconnect (schedule
 * already present) only disconnect: the clock is still valid.
 * Design Document, Chapter 6, Section 6.1, Requirements 3.2 and 3.3.
 */
static void startup_session_fail_startup(startup_session_t *session,
                                         startup_session_actions_t *actions)
{
    session->awaiting_startup = false;
    if ((!session->has_schedule) && (!session->no_time_fault_active))
    {
        session->no_time_fault_active = true;
        actions->report_no_time_active = true;
    }
    actions->disconnect = true;
}

/*
 * Start without schedule and time. Design Document, Chapter 6, Section 6.1,
 * Requirements 3.1 and 3.3.
 */
void startup_session_init(startup_session_t *session, uint64_t now_ms)
{
    if (session != NULL)
    {
        (void)memset(session, 0, sizeof(*session));
        session->started_ms = now_ms;
    }
}

/*
 * Handshake completed: wait at most 10 s for the STARTUP.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.4 and 3.1.
 */
void startup_session_on_connected(startup_session_t *session, uint64_t now_ms)
{
    if (session != NULL)
    {
        session->connected = true;
        session->awaiting_startup = true;
        session->connected_ms = now_ms;
    }
}

/*
 * Connection ended: no STARTUP is expected any more.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
void startup_session_on_disconnected(startup_session_t *session)
{
    if (session != NULL)
    {
        session->connected = false;
        session->awaiting_startup = false;
    }
}

/*
 * Accept the first valid STARTUP (time in the accepted clock range,
 * schedule fits the table of expected weights) or, after that, only take
 * the time; reject anything else. Design Document, Chapter 6, Section 6.1,
 * Requirements 1.4, 1.5, 2.11, 3.2 and 3.3.
 */
startup_session_result_t startup_session_on_startup(startup_session_t *session,
                                                    const uint8_t *payload,
                                                    size_t payload_size,
                                                    startup_session_actions_t *actions)
{
    startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
    startup_received_data_t received;
    startup_daily_schedule_t schedule;
    startup_session_result_t result = STARTUP_SESSION_REJECTED;
    bool readable = false;

    if ((session == NULL) || (actions == NULL))
    {
        return STARTUP_SESSION_REJECTED;
    }
    startup_session_clear_actions(actions);

    received.entries = entries;
    received.entry_capacity = DOSING_MAX_INTAKES;
    received.entry_count = 0U;
    received.current_unix_time = 0;
    received.has_valid_startup_data = false;
    if ((payload != NULL) && (payload_size <= STARTUP_SESSION_MAX_PAYLOAD_SIZE) &&
        (ble_startup_receiver_accept_authenticated_payload(&received, payload, payload_size) ==
         0) &&
        (received.current_unix_time >= WALL_CLOCK_MINIMUM_UNIX_SECONDS) &&
        (received.current_unix_time <= WALL_CLOCK_MAXIMUM_UNIX_SECONDS))
    {
        readable = true;
    }

    if (readable && session->has_schedule)
    {
        /* Reconnect: only the time (Requirement 3.2). */
        result = STARTUP_SESSION_TIME_UPDATED;
    }
    else if (readable)
    {
        schedule.entries = entries;
        schedule.entry_count = received.entry_count;
        if (dosing_table_create(&schedule, &session->check_table) == 0)
        {
            (void)memcpy(session->entries, entries, received.entry_count * sizeof(entries[0]));
            session->entry_count = received.entry_count;
            session->has_schedule = true;
            result = STARTUP_SESSION_SCHEDULE_ACCEPTED;
        }
    }
    else
    {
        /* Not readable or time outside the accepted range: rejected. */
    }

    if (result == STARTUP_SESSION_REJECTED)
    {
        startup_session_fail_startup(session, actions);
    }
    else
    {
        session->awaiting_startup = false;
        actions->set_time = true;
        actions->unix_seconds = received.current_unix_time;
        if (session->no_schedule_shown)
        {
            session->no_schedule_shown = false;
            actions->clear_no_schedule = true;
        }
        if (session->no_time_fault_active)
        {
            session->no_time_fault_active = false;
            actions->report_no_time_cleared = true;
        }
    }
    (void)memset(entries, 0, sizeof(entries));
    return result;
}

/*
 * Periodic check: "no schedule" after 3 attempts of 5 s, and the 10 s
 * STARTUP timeout. Design Document, Chapter 6, Section 6.1, Requirements
 * 3.1 and 3.3.
 */
void startup_session_tick(startup_session_t *session,
                          uint64_t now_ms,
                          startup_session_actions_t *actions)
{
    if ((session == NULL) || (actions == NULL))
    {
        return;
    }
    startup_session_clear_actions(actions);

    if ((!session->has_schedule) && (!session->no_schedule_shown) &&
        startup_session_expired(session->started_ms, now_ms,
                                STARTUP_SESSION_NO_SCHEDULE_DELAY_MS))
    {
        session->no_schedule_shown = true;
        actions->show_no_schedule = true;
    }
    if (session->connected && session->awaiting_startup &&
        startup_session_expired(session->connected_ms, now_ms,
                                STARTUP_SESSION_STARTUP_TIMEOUT_MS))
    {
        startup_session_fail_startup(session, actions);
    }
}

/*
 * True once a valid STARTUP has been accepted. Design Document, Chapter 6,
 * Section 6.1, Requirement 3.3.
 */
bool startup_session_has_schedule(const startup_session_t *session)
{
    return (session != NULL) && session->has_schedule;
}

/*
 * Copy the accepted schedule. Design Document, Chapter 6, Section 6.1,
 * Requirements 1.5 and 2.11.
 */
bool startup_session_get_schedule(const startup_session_t *session,
                                  startup_schedule_entry_t *entries,
                                  size_t entry_capacity,
                                  size_t *entry_count)
{
    bool copied = false;

    if ((session != NULL) && (entries != NULL) && (entry_count != NULL) &&
        session->has_schedule && (session->entry_count <= entry_capacity))
    {
        (void)memcpy(entries, session->entries, session->entry_count * sizeof(entries[0]));
        *entry_count = session->entry_count;
        copied = true;
    }
    return copied;
}
