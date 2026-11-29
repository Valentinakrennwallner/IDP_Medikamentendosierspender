# Dose-monitor component

Dose evaluation and intake monitoring of the ESP32 (task 21; Design
Document, Chapter 2, Section 2.1, safety module 2; Chapter 3, ESP32
flowchart; Chapter 6, Section 6.1, Requirements 1.6 to 1.8 and 2.9 to 2.13).
Pure logic with injected monotonic time, stable weight and clock state,
unit-tested on the host (`dose_monitor_tests`). The dose-evaluation thread
`main/dose_task.c` (priority "high", Table 2) feeds it and carries out the
requested actions (`dose_monitor_actions_t`).

## Sequence

1. **Wait for the schedule** of the first valid STARTUP message (task 18,
   `app_ble_get_startup_schedule()`); the table of expected weights is built
   (`dosing_table_create()`).
2. **Filling check** (Requirements 2.9, 2.10) with the first stable weight:
   weight = sum of the day's target weights within the tolerance (50 mg).
   Incorrect: flashing red and FAULT "filling error" active (reported once),
   next check 10 s later. Correct: FAULT cleared (if it was reported), the
   table is registered with the clock (`wall_clock_service_set_table()`).
3. **Evaluation** of every stable weight against the current row
   (`dosing_evaluate()`). The LED colour and the RESULT report are passed on
   only when they change ("each new result once", Requirement 2.13).
4. **Day end** (Requirements 1.6, 1.7): when the clock reports
   `WALL_CLOCK_ROW_DAY_ENDED`, `day_end_evaluate()` checks the weight; the
   thread stops the measurement (`weight_task_stop()`) and runs the
   end-of-day sequence.

During a sensor fault no stable weight arrives, so the evaluation is
suspended (Requirement 2.6). Without a valid time during the evaluation
(`WALL_CLOCK_ROW_NO_TIME`, e.g. time set back across midnight) the
evaluation is suspended and the red LED flashes (Table 1: "missing valid
schedule or time") until a row is found again.

## Results, LED and reports

| `dosing_result_t` | LED | RESULT report (status, intake index) |
|---|---|---|
| `TAKEN` before the first window | green | none (no intake due yet) |
| `TAKEN` in a window or gap | green | taken, intake of the window / of the previous window |
| `NOT_YET_TAKEN` | off | not yet taken, intake of the window |
| `WRONG_AMOUNT_SMALL` | blue | wrong amount, intake of the window |
| `WRONG_AMOUNT` | red | wrong amount, intake of the window |
| `MISSED` | red | missed, intake of the previous window |
| `UNSCHEDULED_REMOVAL` | red | unscheduled removal, `0xFF` |
| `UNEXPECTED_INCREASE` | red | wrong amount, intake 0 (transition, see below) |

A report is queued when status or intake index differs from the last
report (blue followed by red in the same window is one "wrong amount"
report). The intake index is the position in the schedule
(`dose_monitor_intake_index()`).

The LED is shown through `main/app_led.c`: a fault indication (sensor
fault, no schedule, incorrect filling, no valid time) flashes red and hides
the result colour; when all faults are cleared the last result colour is
shown again.

## Group decisions and Design Document deviations

- **Filling check strictly as in the Design Document** (Requirement 2.9):
  always against the sum of the whole day. **System limit:** after a
  restart during the day (e.g. power failure after the morning dose) the
  filling is reported as incorrect and no evaluation runs for the rest of
  the day; the device must be refilled and restarted with the full day's
  medication.
- **"Not yet taken" is reported** when it changes (status 2, no warning on
  the Raspberry Pi).
- **"Taken" before the first window is not reported**, because no intake is
  due yet; the LED is green (correctly filled).
- **Unexpected increase before the first window** has no own status in the
  protocol (`code/protocol/SECURE_CHANNEL.md`). As a transition it is
  reported as "wrong amount" for intake 0, so that the Raspberry Pi warns.
  An own status needs a protocol change agreed with the team.
- **No valid time during the evaluation:** suspend and flash red.
- **Logging:** results are health data (Requirement 4.4). Only "Dose result
  changed: reported" is logged, never the status, the weight or the time.
- The evaluation compares with the target value W_after of the table (as
  in the Design Document); the alternative "change since the last stable
  measurement" is still open (task 1). Blue uses
  `DOSING_MIN_TABLET_WEIGHT_MILLIGRAMS` (100 mg).
