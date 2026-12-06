# Day-end component

End of the day on the ESP32 (Design Document, Chapter 1, Section 1.2;
Chapter 2, Section 2.2; Chapter 3, ESP32 flowchart; Chapter 6, Section 6.1,
Requirements 1.6, 1.7 and 3.5).

## Files

- `day_end.c` / `day_end.h`: pure logic, unit-tested on the host
  (`day_end_tests`):
  - `day_end_evaluate()`: check of the last intake window. The weight is
    compared with W_after of the last window within
    `DOSING_TOLERANCE_MILLIGRAMS` (via `dosing_evaluate()` at
    `day_end_seconds`, result `DOSING_RESULT_DAY_ENDED_OK` or
    `..._MISSED`). Also returns the intake index of the last intake for the
    RESULT report.
  - `day_end_grams_to_milligrams()`: stable weight in grams to milligrams
    (rounded, -5 g to 100 g, non-finite values rejected).
  - `day_end_flush_status()`: wait for the buffered reports, at most
    `DAY_END_FLUSH_TIMEOUT_MS` (5 min).
- The ESP32 sequence is in `main/day_end_sequence.c`; the trigger is in the
  dose-evaluation thread (`main/dose_task.c` with `components/dose_monitor`,
  task 21).

## Sequence

1. **Trigger:** the dose-evaluation thread checks, for each stable
   weight, whether the clock reports `WALL_CLOCK_ROW_DAY_ENDED` (last intake
   window over, or a later local day). The **first stable weight after the
   day end** is used for the check. Its stability window (5 measurements
   within 0.04 g) may start shortly before the day end; all its values agree
   within 0.04 g, so it stands for the weight at the day end.
2. **Sensor fault at the day end:** during a sensor fault there is no stable
   weight, so the day end waits in the 10 s recheck (Requirement 2.7) until
   valid values return. No result is invented. The FAULT report has already
   been queued, and the Raspberry Pi keeps monitoring the heartbeat.
3. The dose-evaluation thread stops the measurement with
   `weight_task_stop()` (periodic timer stopped and deleted, stable-weight
   mailbox emptied): no more measurements (Requirement 1.7).
4. **LED:** `led_status_prepare_for_deep_sleep()`: red and held during deep
   sleep for a missed dose, otherwise off (Requirement 1.6).
5. **Reports:** for a missed dose RESULT `REPORT_STATUS_MISSED` with the
   index of the last intake, then DAY_END. DAY_END is always the last report.
6. **Wait for sending:** until the BLE thread has sent every buffered report
   (`report_buffer_service_count() == 0`), at most 5 min. While connected
   the BLE thread sends them within about 1 s (flush at every tick, task 19);
   without a connection this waits for a reconnect (Requirement 3.2). Once
   DAY_END is handed to the transport the heartbeat stops, because the
   Raspberry Pi stops monitoring after DAY_END (`components/link_supervisor`).
7. **Close BLE:** `app_ble_close()` (`main/app_ble.h`): waits 500 ms so that
   DAY_END leaves the ESP32, then stops advertising for good and terminates
   the connection (`ble_secure_transport_close()`).
8. `esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL)` and
   `esp_deep_sleep_start()`: **no** timer or GPIO wake-up. Only the reset
   button (EN) starts the ESP32 again, which runs the normal start-up of a
   new day (Requirement 1.7).

Without a valid time or without a registered table (no connection at
start-up, Requirement 3.3; filling error, Requirement 2.10) the clock never
reports the day end: the ESP32 stays awake with the flashing red LED and
keeps trying to connect.

Only "Day end: last intake window checked", the number of unsent reports
and "Entering deep sleep" are logged. Whether the dose was taken or missed
is health data and is not logged (task 21), nor a weight or a time
(Requirement 4.4).

## Deliberate decision: unsent reports are lost in deep sleep

The report buffer is RAM only. It is lost in deep sleep and on the EN reset;
RTC memory does not help, because EN is a full chip reset and not a
deep-sleep wake-up. The group decided against saving the reports in NVS:

- The ESP32 waits at most `DAY_END_FLUSH_TIMEOUT_MS` (5 min, value agreed by
  the group, not given in the Design Document) for the reports to be sent.
- Reports still unsent then (e.g. the missed dose and DAY_END without a
  connection) are lost.
- The red LED still shows a missed dose locally during deep sleep.
- Without DAY_END, the Raspberry Pi keeps monitoring the heartbeat and
  alerts via Telegram after 2 min (Requirement 3.5), so the nursing staff
  learn that something is wrong.

## Deviations from the Design Document

- The Design Document does not give a time limit for reporting the end of
  the day. The 5 min wait and the loss of unsent reports are group
  decisions (see above).
- The trigger ran in the weight-measurement thread until task 21 and now
  runs in the dose-evaluation thread.
