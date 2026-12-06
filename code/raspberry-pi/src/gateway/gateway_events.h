#ifndef GATEWAY_EVENTS_H
#define GATEWAY_EVENTS_H

#include <stdint.h>

#include "../alerts/alerts.h"
#include "../notifications/notifier.h"
#include "../../../protocol/include/report_message.h"

/*
 * Turns events of the gateway threads into Telegram warnings: reports of
 * the ESP32 (message_dispatch callbacks), the heartbeat timeout of the BLE
 * thread and the "no valid time" alert of the time thread. Each callback
 * only queues the fixed text of alerts.c in the notifier (never blocks on
 * the network) and writes a log line without health data.
 * Design Document, Chapter 3 (Raspberry Pi flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.2, 1.6, 2.6, 2.10, 2.13 and 3.5, and
 * Section 6.2, Requirements 4.4 and 4.5.
 */
typedef struct
{
    notifier_t *notifier;
} gateway_events_t;

/*
 * Queue the Telegram text of an alert; ALERT_NONE queues nothing. Returns 0
 * if the text was queued or nothing was to be sent.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.5.
 */
int gateway_events_post_alert(gateway_events_t *events, alert_t alert);

/*
 * message_dispatch on_result: warn about a deviation of an assigned report.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.6 and 2.13.
 */
void gateway_events_on_result(void *context, report_status_t status, uint8_t intake_index);

/*
 * message_dispatch on_report_unassigned: a report that does not belong to
 * the schedule sent today is still warned about (never lose a warning).
 * Design Document, Chapter 6, Section 6.1, Requirement 2.13.
 */
void gateway_events_on_unassigned(void *context, report_status_t status);

/*
 * message_dispatch on_fault: warn about an active sensor, filling or time
 * fault; a cleared fault is only logged.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6, 2.10 and 3.3.
 */
void gateway_events_on_fault(void *context, report_status_t status,
                             report_fault_state_t fault_state);

/*
 * message_dispatch on_day_end: log the end of the day of the ESP32.
 * Design Document, Chapter 3 (Raspberry Pi flowchart, "day ended").
 */
void gateway_events_on_day_end(void *context);

/*
 * Heartbeat timeout of ble_central: "dispenser not reachable" (once per
 * timeout; reconnecting continues in the BLE thread). Returns 0 if queued.
 * context must be the gateway_events_t; ble_central passes its shared
 * callback_context (the dispatcher), so main() wraps this function.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.5.
 */
int gateway_events_on_heartbeat_timeout(void *context);

/*
 * time_sync send_unavailable_alert: "no valid time". Runs with the lock of
 * the time thread held, so it only queues. Returns 0 if queued.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.2.
 */
int gateway_events_on_time_unavailable(void *context);

#endif
