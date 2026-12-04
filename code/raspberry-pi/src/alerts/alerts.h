#ifndef ALERTS_H
#define ALERTS_H

#include "../../../protocol/include/report_message.h"

#include <stdbool.h>

/*
 * Events of the system that are sent to the patient as a Telegram warning
 * (Design Document, Chapter 6, Section 6.1, Requirements 1.2, 1.6, 1.10,
 * 2.6, 2.10, 2.13 and 3.5). The texts contain no weights, times, medication
 * names or quantities (Requirement 4.5).
 */
typedef enum
{
    /* No warning for this event (for example a dose that was taken). */
    ALERT_NONE = 0,
    /* No valid time after three NTP attempts; operation stopped (1.2). */
    ALERT_NO_VALID_TIME,
    /* Configuration file missing or invalid; no schedule sent (1.10). */
    ALERT_INVALID_CONFIG,
    /* Sensor fault reported by the ESP32; no evaluation (2.6). */
    ALERT_SENSOR_FAULT,
    /* Container filled with the wrong amount at start-up (2.10). */
    ALERT_FILLING_ERROR,
    /* Wrong amount removed inside an intake window (2.13). */
    ALERT_WRONG_AMOUNT,
    /* Removal outside an intake window (2.13). */
    ALERT_UNSCHEDULED_REMOVAL,
    /* Intake window ended without the dose being taken (1.6, 2.13). */
    ALERT_MISSED_DOSE,
    /* No heartbeat from the ESP32 for 2 min (3.5). */
    ALERT_DEVICE_UNREACHABLE,
    /* ESP32 reports that it has no schedule and time (3.3). */
    ALERT_DISPENSER_WITHOUT_SCHEDULE,
    /* Number of values; not an alert. */
    ALERT_COUNT
} alert_t;

/*
 * Map the status of a RESULT report (message_dispatch on_result or
 * on_report_unassigned) to the warning to send. Taken and not yet taken need
 * no warning; a status that is not a RESULT status returns ALERT_NONE.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.6 and 2.13.
 */
alert_t alert_from_result(report_status_t status);

/*
 * Map a FAULT report (message_dispatch on_fault) to the warning to send.
 * Only an active fault is warned about; a cleared fault and a status that is
 * not a FAULT status return ALERT_NONE.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6, 2.10 and 3.3.
 */
alert_t alert_from_fault(report_status_t status,
                         report_fault_state_t fault_state);

/*
 * Return the fixed Telegram text for an alert, or NULL for ALERT_NONE and
 * values outside the enumeration. The text is a string constant of static
 * storage duration, plain ASCII, without digits or '%', and must not be
 * logged.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.5.
 */
const char *alert_text(alert_t alert);

#endif
