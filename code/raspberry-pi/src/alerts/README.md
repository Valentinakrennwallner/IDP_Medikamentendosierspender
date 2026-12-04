# Alerts module

Maps the events of the system to the fixed Telegram warnings sent to the
patient (Design Document, Chapter 6, Section 6.1, Requirements 1.2, 1.6,
1.10, 2.6, 2.10, 2.13 and 3.5; Section 6.2, Requirement 4.5). The module is
pure logic without libraries, so it is tested on the host (`alerts_tests`).

| Event | Source | Alert |
|---|---|---|
| No valid time after three NTP attempts | `time_sync` (`send_unavailable_alert`) | `ALERT_NO_VALID_TIME` |
| Configuration file missing or invalid | `schedule_load()` fails | `ALERT_INVALID_CONFIG` |
| RESULT wrong amount | `on_result` / `on_report_unassigned` | `ALERT_WRONG_AMOUNT` |
| RESULT unscheduled removal | `on_result` | `ALERT_UNSCHEDULED_REMOVAL` |
| RESULT missed dose (also at day end) | `on_result` | `ALERT_MISSED_DOSE` |
| RESULT taken, not yet taken | `on_result` | none |
| FAULT sensor fault, active | `on_fault` | `ALERT_SENSOR_FAULT` |
| FAULT filling error, active | `on_fault` | `ALERT_FILLING_ERROR` |
| FAULT no time, active | `on_fault` | `ALERT_DISPENSER_WITHOUT_SCHEDULE` |
| FAULT cleared | `on_fault` | none |
| No heartbeat for 2 min | heartbeat monitor | `ALERT_DEVICE_UNREACHABLE` |

`alert_from_result()` and `alert_from_fault()` map the dispatcher callbacks
of `ble/message_dispatch.h`; `alert_text()` returns the text to pass to
`telegram_send_message_with_time()`. It returns `NULL` for `ALERT_NONE`, so
the caller sends nothing.

Texts:

- German, like the reminder text of the schedule module.
- Plain ASCII (no umlauts or sharp s), so that the source contains no
  implementation-defined characters (MISRA C).
- No digits and no `%`: no weight, time, quantity or intake index can appear
  in a warning, and the texts pass the health-data filter of the logging
  module. The texts must still not be logged.
- No medication names: the warning tells that something is wrong, the
  details are visible on the LED of the dispenser.

Not part of this module: sending, repeating failed messages, and suppressing
repeated warnings. They belong to the gateway main program (task 27 of
`docs/tasklist.md`).

Known difference: `telegram_heartbeat_timeout_alert()` in `notifications/`
still sends its own English text "Dispenser not reachable". When the gateway
is wired in task 27, the heartbeat monitor should use
`alert_text(ALERT_DEVICE_UNREACHABLE)` instead, so that all warnings have the
same language.
