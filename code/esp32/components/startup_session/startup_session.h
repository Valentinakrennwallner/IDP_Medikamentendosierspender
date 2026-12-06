#ifndef STARTUP_SESSION_H
#define STARTUP_SESSION_H

/*
 * Start-up connection logic of the ESP32 (task 18, step B) as pure logic
 * with an injected monotonic millisecond time, unit-tested on the host:
 *
 * - "Connected" in the sense of Requirements 3.1 and 3.3 means: a valid
 *   STARTUP message (schedule and time) has been received.
 * - The ESP32 is a BLE peripheral and advertises continuously; one
 *   "attempt" is a 5 s advertising window. After 3 windows (15 s) without a
 *   valid STARTUP the red LED flashes (no schedule, no evaluation) until a
 *   valid STARTUP arrives.
 * - After the handshake the STARTUP must arrive within 10 s. A missing or
 *   invalid STARTUP before the first valid one: FAULT "no time" (reported
 *   only on change: once active, once cleared) and disconnect; the Raspberry
 *   Pi reconnects after 5 s.
 * - The first valid STARTUP sets the time and keeps a copy of the schedule.
 *   Its schedule must also fit the table of expected weights
 *   (dosing_table_create()); the table itself is not registered here.
 * - On a reconnect only the time is taken (Requirement 3.2); the schedule
 *   part is ignored. A missing or unreadable STARTUP then only disconnects,
 *   without FAULT, because the clock is still valid.
 *
 * The caller (main/app_ble.c) performs the requested actions: set the
 * clock, LED, FAULT reports and disconnect.
 *
 * Design Document, Chapter 3 (ESP32 flowchart), Chapter 4, Section 4.1
 * (Hazard 3), and Chapter 6, Section 6.1, Requirements 1.4, 1.5, 3.1, 3.2
 * and 3.3.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dosing.h"
#include "startup_message.h"

/* One connection attempt = one 5 s advertising window (Requirement 3.1). */
#define STARTUP_SESSION_ATTEMPT_INTERVAL_MS UINT32_C(5000)
#define STARTUP_SESSION_ATTEMPTS 3U
/* Flashing red after 3 attempts without a valid STARTUP (Requirement 3.3). */
#define STARTUP_SESSION_NO_SCHEDULE_DELAY_MS \
    (STARTUP_SESSION_ATTEMPT_INTERVAL_MS * STARTUP_SESSION_ATTEMPTS)
/* Longest wait for STARTUP after the handshake (group decision: 10 s). */
#define STARTUP_SESSION_STARTUP_TIMEOUT_MS UINT32_C(10000)
/* Largest STARTUP payload the ESP32 can use (DOSING_MAX_INTAKES entries). */
#define STARTUP_SESSION_MAX_PAYLOAD_SIZE \
    (STARTUP_MESSAGE_HEADER_SIZE + (DOSING_MAX_INTAKES * STARTUP_MESSAGE_ENTRY_SIZE))

/* Result of startup_session_on_startup(). */
typedef enum
{
    /* First valid STARTUP: time set, schedule copied. */
    STARTUP_SESSION_SCHEDULE_ACCEPTED = 0,
    /* Reconnect: only the time was taken. */
    STARTUP_SESSION_TIME_UPDATED = 1,
    /* Invalid STARTUP: nothing taken, disconnect requested. */
    STARTUP_SESSION_REJECTED = 2
} startup_session_result_t;

/* Actions the caller must carry out after a call (all false = nothing). */
typedef struct
{
    /* Set the ESP32 clock to unix_seconds (Requirements 1.4, 3.2). */
    bool set_time;
    int64_t unix_seconds;
    /* Start flashing red: no schedule after 3 attempts (Requirement 3.3). */
    bool show_no_schedule;
    /* Stop the "no schedule" indication: a valid STARTUP arrived. */
    bool clear_no_schedule;
    /* Queue FAULT "no time" active or cleared (REPORT_STATUS_NO_TIME). */
    bool report_no_time_active;
    bool report_no_time_cleared;
    /* Terminate the current connection (keep advertising). */
    bool disconnect;
} startup_session_actions_t;

typedef struct
{
    uint64_t started_ms;
    bool has_schedule;
    bool no_schedule_shown;
    bool connected;
    bool awaiting_startup;
    uint64_t connected_ms;
    bool no_time_fault_active;
    startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
    size_t entry_count;
    /* Scratch for the table-limit check (Requirement 2.11); not registered. */
    dosing_table_t check_table;
} startup_session_t;

/*
 * Start without schedule and time at the start of BLE (first attempt).
 * Design Document, Chapter 6, Section 6.1, Requirements 3.1 and 3.3.
 */
void startup_session_init(startup_session_t *session, uint64_t now_ms);

/*
 * The PSK-authenticated handshake has completed: the STARTUP must follow
 * within STARTUP_SESSION_STARTUP_TIMEOUT_MS. Design Document, Chapter 6,
 * Section 6.1, Requirements 1.4 and 3.1.
 */
void startup_session_on_connected(startup_session_t *session, uint64_t now_ms);

/*
 * The authenticated connection has ended. Design Document, Chapter 6,
 * Section 6.1, Requirement 3.2.
 */
void startup_session_on_disconnected(startup_session_t *session);

/*
 * Process an authenticated STARTUP payload and fill *actions (see the
 * header comment for the rules). A payload larger than
 * STARTUP_SESSION_MAX_PAYLOAD_SIZE or a missing argument counts as invalid.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.4, 1.5, 2.11,
 * 3.2 and 3.3.
 */
startup_session_result_t startup_session_on_startup(startup_session_t *session,
                                                    const uint8_t *payload,
                                                    size_t payload_size,
                                                    startup_session_actions_t *actions);

/*
 * Periodic check (about once per second): "no schedule" after 15 s, and the
 * 10 s STARTUP timeout of the current connection. A monotonic time before
 * the reference point counts as expired (fail closed). Design Document,
 * Chapter 6, Section 6.1, Requirements 3.1 and 3.3.
 */
void startup_session_tick(startup_session_t *session,
                          uint64_t now_ms,
                          startup_session_actions_t *actions);

/*
 * True once the first valid STARTUP has been accepted. Design Document,
 * Chapter 6, Section 6.1, Requirement 3.3.
 */
bool startup_session_has_schedule(const startup_session_t *session);

/*
 * Copy the accepted schedule (entry order of the STARTUP message) to
 * entries. Returns false and writes nothing without a schedule, with too
 * little capacity or on a missing argument. Design Document, Chapter 6,
 * Section 6.1, Requirements 1.5 and 2.11.
 */
bool startup_session_get_schedule(const startup_session_t *session,
                                  startup_schedule_entry_t *entries,
                                  size_t entry_capacity,
                                  size_t *entry_count);

#endif
