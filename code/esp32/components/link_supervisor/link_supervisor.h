#ifndef LINK_SUPERVISOR_H
#define LINK_SUPERVISOR_H

/*
 * Supervision of the BLE connection to the Raspberry Pi (task 19) as pure
 * logic with an injected monotonic millisecond time, unit-tested on the
 * host. It builds on heartbeat_client (30 s heartbeat, 2 min without
 * acknowledgement) and adds the rules of the application:
 *
 * - Heartbeats start on each connection only after a valid STARTUP message
 *   (Chapter 3, ESP32 flowchart: "Heartbeat thread (after schedule
 *   received)").
 * - Heartbeats stop for good once DAY_END has been handed to the transport:
 *   the Raspberry Pi stops monitoring after DAY_END and would close the
 *   connection on a further heartbeat.
 * - 2 min without acknowledgement: disconnect and autonomous mode
 *   (Requirement 3.2). A disconnect by the BLE stack also starts the
 *   autonomous mode.
 * - The buffered reports are sent at every tick while an authenticated
 *   connection exists (Requirement 3.2: buffered results after a reconnect;
 *   Requirement 2.13: each new result once, without waiting for the next
 *   connection).
 *
 * The caller (main/app_ble.c, BLE thread, priority "medium") sends the
 * heartbeat through the callback passed to link_supervisor_tick() and
 * carries out the other actions. The ESP32 is a BLE peripheral and
 * advertises continuously; "reconnect every 5 s" (Requirement 3.2) is done
 * by the Raspberry Pi, the heartbeat_client reconnect step needs no action.
 *
 * Design Document, Chapter 2, Section 2.3 (Table 2), Chapter 3 (ESP32
 * flowchart), Chapter 4, Section 4.1 (Hazard 3), and Chapter 6,
 * Section 6.1, Requirements 3.2, 3.4 and 3.5.
 */

#include <stdbool.h>
#include <stdint.h>

#include "heartbeat_client.h"

/*
 * Send one heartbeat: return 0 if sent, HEARTBEAT_SEND_BUSY if the
 * transport sent nothing (retried at the next tick), any other value on a
 * failure (the connection is treated as lost).
 */
typedef int (*link_supervisor_send_fn)(void *context);

/* Actions the caller must carry out after a call (all false = nothing). */
typedef struct
{
    /* Send the buffered reports now (report_buffer_service_flush()). */
    bool flush_reports;
    /* End the connection (2 min without acknowledgement, Req. 3.2). */
    bool disconnect;
    /* The autonomous mode has started (connection lost, Req. 3.2). */
    bool autonomous_entered;
} link_supervisor_actions_t;

typedef struct
{
    heartbeat_client_t heartbeat;
    /* An authenticated connection exists. */
    bool authenticated;
    /* The heartbeat runs on this connection (after a valid STARTUP). */
    bool heartbeat_running;
    /* DAY_END has been handed to the transport: no more heartbeats. */
    bool day_end_sent;
} link_supervisor_t;

/*
 * Start without a connection. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.2.
 */
void link_supervisor_init(link_supervisor_t *supervisor);

/*
 * The PSK-authenticated handshake has completed (no heartbeat yet).
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
void link_supervisor_on_authenticated(link_supervisor_t *supervisor);

/*
 * A valid STARTUP message arrived on this connection (schedule at
 * start-up, time on a reconnect): start the heartbeat, unless DAY_END was
 * sent or the heartbeat already runs. Design Document, Chapter 3 (ESP32
 * flowchart), and Chapter 6, Section 6.1, Requirement 3.4.
 */
void link_supervisor_on_startup_valid(link_supervisor_t *supervisor, uint64_t now_ms);

/*
 * An authenticated acknowledgement arrived. Returns 0 if it was expected
 * (heartbeat running and sent), -1 otherwise (ignored).
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
int link_supervisor_on_acknowledgement(link_supervisor_t *supervisor, uint64_t now_ms);

/*
 * The authenticated connection has ended (by either side). Sets
 * autonomous_entered if the heartbeat was running and the connection loss
 * was not already detected by the acknowledgement timeout.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
void link_supervisor_on_disconnected(link_supervisor_t *supervisor,
                                     uint64_t now_ms,
                                     link_supervisor_actions_t *actions);

/*
 * DAY_END has been handed to the transport: stop the heartbeat for good.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.7 and 3.5.
 */
void link_supervisor_on_day_end_sent(link_supervisor_t *supervisor);

/*
 * Periodic step (about once per second): flush while connected and reports
 * are waiting, send the heartbeat when due (through send), detect 2 min
 * without acknowledgement. Design Document, Chapter 6, Section 6.1,
 * Requirements 3.2 and 3.4.
 */
void link_supervisor_tick(link_supervisor_t *supervisor,
                          uint64_t now_ms,
                          uint32_t pending_reports,
                          link_supervisor_send_fn send,
                          void *send_context,
                          link_supervisor_actions_t *actions);

/*
 * True while the heartbeat runs on the current connection.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.4.
 */
bool link_supervisor_heartbeat_running(const link_supervisor_t *supervisor);

#endif
