#include "gateway_events.h"

#include <stddef.h>

#include "../logging/logging.h"

#define GATEWAY_EVENTS_LOG_MODULE "gateway"

/*
 * Queue the fixed Telegram text of an alert; ALERT_NONE queues nothing.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.4 and 4.5.
 */
int gateway_events_post_alert(gateway_events_t *events, alert_t alert)
{
    const char *text = alert_text(alert);
    int result = 0;

    if (alert == ALERT_NONE)
    {
        /* Nothing to warn about. */
    }
    else if ((events == NULL) || (text == NULL) ||
             (notifier_post(events->notifier, text) != 0))
    {
        log_error(GATEWAY_EVENTS_LOG_MODULE, "Warning could not be queued");
        result = -1;
    }
    else
    {
        log_info(GATEWAY_EVENTS_LOG_MODULE, "Warning queued for Telegram");
    }

    return result;
}

/*
 * Warn about a deviation of an assigned report; the intake index is not
 * needed for the fixed text.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.6 and 2.13.
 */
void gateway_events_on_result(void *context, report_status_t status, uint8_t intake_index)
{
    (void)intake_index;
    log_info(GATEWAY_EVENTS_LOG_MODULE, "Result received from the dispenser");
    (void)gateway_events_post_alert(context, alert_from_result(status));
}

/*
 * Warn about a deviation of a report that does not belong to today's
 * schedule. Design Document, Chapter 6, Section 6.1, Requirement 2.13.
 */
void gateway_events_on_unassigned(void *context, report_status_t status)
{
    log_warn(GATEWAY_EVENTS_LOG_MODULE, "Result not assignable to today's schedule");
    (void)gateway_events_post_alert(context, alert_from_result(status));
}

/*
 * Warn about an active fault; a cleared fault is only logged.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6, 2.10 and 3.3.
 */
void gateway_events_on_fault(void *context, report_status_t status,
                             report_fault_state_t fault_state)
{
    if (fault_state == REPORT_FAULT_ACTIVE)
    {
        log_warn(GATEWAY_EVENTS_LOG_MODULE, "Fault reported by the dispenser");
    }
    else
    {
        log_info(GATEWAY_EVENTS_LOG_MODULE, "Fault cleared by the dispenser");
    }
    (void)gateway_events_post_alert(context, alert_from_fault(status, fault_state));
}

/*
 * Log the end of the day of the ESP32.
 * Design Document, Chapter 3 (Raspberry Pi flowchart, "day ended").
 */
void gateway_events_on_day_end(void *context)
{
    (void)context;
    log_info(GATEWAY_EVENTS_LOG_MODULE, "Day end reported by the dispenser");
}

/*
 * Queue "dispenser not reachable" after the heartbeat timeout.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.5.
 */
int gateway_events_on_heartbeat_timeout(void *context)
{
    log_warn(GATEWAY_EVENTS_LOG_MODULE, "No heartbeat from the dispenser");
    return gateway_events_post_alert(context, ALERT_DEVICE_UNREACHABLE);
}

/*
 * Queue "no valid time" (the time thread stops operation).
 * Design Document, Chapter 6, Section 6.1, Requirement 1.2.
 */
int gateway_events_on_time_unavailable(void *context)
{
    log_error(GATEWAY_EVENTS_LOG_MODULE, "No valid time: operation stopped");
    return gateway_events_post_alert(context, ALERT_NO_VALID_TIME);
}
