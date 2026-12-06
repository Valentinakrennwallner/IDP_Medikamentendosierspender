# ESP32 firmware

Build this project with ESP-IDF from this directory.

## Start-up (`main/app_main.c`)

0. Logging thread and start-up message with the software version
   (`app_log_init()`, `components/app_log`, task 5): `Firmware started,
   version 0.1.0`. All application log messages go through `app_log`
   (non-blocking queue, logging thread with priority 2, health-data
   filter); see `components/app_log/README.md`.
1. RGB LED initialisation and self-test (red, green, blue).
2. `persistence_init()` and `persistence_calibration_load()`. Any result
   other than `PERSISTENCE_OK` counts as "no calibration".
3. Without a valid calibration the serial calibration (`weight_calibrate()`)
   runs and no evaluation takes place (fail closed, Requirement 2.8). After a
   successful calibration the ESP32 restarts (`esp_restart()`) so the new
   values are loaded through the normal path. After a cancellation or an
   error the red LED flashes (`LED_STATUS_FAULT_FLASH`) and the dialog is
   offered again after 1 s.
4. `persistence_psk_load()`. Without `PERSISTENCE_OK` BLE stays disabled,
   the red LED flashes and the serial PSK commissioning (`psk_commission()`)
   runs; after success the ESP32 restarts, after a cancellation or an error
   the dialog is offered again after 1 s (fail closed, Requirement 4.7).
5. With a valid calibration and key the weight-measurement thread is
   started. If it cannot be started, the red LED flashes and nothing is
   evaluated.
6. The BLE thread (`main/app_ble.c`) and the BLE secure transport are
   started with the key (task 18); the local copy of the key is erased
   afterwards. If they cannot be started, the red LED flashes. The own BLE
   address is logged for the Raspberry Pi configuration.
7. Start-up connection (`components/startup_session`, Requirements 3.1,
   3.3): the ESP32 advertises continuously; after 3 windows of 5 s (15 s)
   without a valid STARTUP message the red LED flashes ("no schedule and
   time", no evaluation). After each handshake the STARTUP must arrive
   within 10 s; otherwise, or if it is invalid, FAULT "no time" is reported
   (only on change) and the connection is ended (the Pi reconnects). The
   first valid STARTUP sets the clock and keeps the schedule
   (`app_ble_get_startup_schedule()`); on a reconnect only the time is
   taken. Buffered reports are sent at every 1 s tick while an authenticated
   connection exists (also right after the handshake) and before a
   connection is ended.
   Heartbeat (task 19, `components/link_supervisor`): every 30 s after a
   valid STARTUP on the connection; 2 min without acknowledgement ends the
   connection (autonomous mode, advertising continues); no heartbeat after
   DAY_END.
8. Dose evaluation (`main/dose_task.c`, `components/dose_monitor`, task 21):
   once the schedule is available, filling check against the day's total
   (flashing red and FAULT "filling error", recheck every 10 s), then the
   table of expected weights is registered with the clock and every stable
   weight is evaluated (LED colour and RESULT report on change), up to the
   day end. Details in `components/dose_monitor/README.md`.

The RGB LED is owned by `main/app_led.c` while the threads run: four fault
indications (sensor fault, no schedule and time, incorrect filling, no
valid time) flash red and hide the result colour of the dose evaluation
(off, green, blue, red); when all faults are cleared the last result colour
is shown again.

## Day end and deep sleep (task 16)

After the last intake window the dose-evaluation thread checks the first
stable weight against W_after of that window (`components/day_end`), stops
the measurement (`weight_task_stop()`) and runs `main/day_end_sequence.c`: LED red and held for a missed
dose (otherwise off), RESULT "missed" (only if missed) and DAY_END queued,
wait at most 5 min for sending, close BLE (`main/app_ble.h`,
`ble_secure_transport_close()`: no further advertising), all wake-up sources disabled,
`esp_deep_sleep_start()`. Only the reset button (EN) starts the ESP32 again
(Requirements 1.6, 1.7). Reports not sent within 5 min are lost (deliberate
decision, see `components/day_end/README.md`). Without a valid time or
table the day end is never reached.

Deviation from the flowchart (Design Document, Chapter 3): the calibration and
the pre-shared key are loaded before the BLE connection, and BLE runs in
parallel to the measurement (group decision, task 18). The flowchart connects
first and loads the calibration afterwards; the function is the same, and the
sensor monitoring starts earlier.

## Threads (Design Document, Chapter 2, Section 2.3, Table 2)

Priorities in `main/app_tasks.h`: "high" = 5, "medium" = 4, "low" = 2.

| Thread | Priority | State |
|---|---|---|
| Weight measurement (`main/weight_task.c`) | 5 | implemented, stack 4096 bytes |
| Dose evaluation and LED status display (`main/dose_task.c`, `main/app_led.c`) | 5 | implemented (task 21), stack 4096 bytes |
| Bluetooth communication (`main/app_ble.c`) | 4 | implemented (task 18), stack 4096 bytes; the NimBLE host task itself runs with the priority fixed by ESP-IDF (21), see `components/ble/README.md` |
| Heartbeat | 4 | implemented in the BLE thread (`main/app_ble.c`, task 19): deviation from Table 2, one thread instead of two with the same priority, see `components/link_supervisor/README.md` |
| Logging (`components/app_log`) | 2 | implemented (task 5), stack 3072 bytes, queue of 16 entries |

### Weight-measurement thread

- A periodic `esp_timer` (1 s, `WEIGHT_TASK_PERIOD_MS`) only notifies the
  thread. The period is not given in the Design Document; the group chose
  1 s, so a stable weight (5 measurements) is available after about 5 s. The
  timer callback runs in the esp_timer task (`ESP_TIMER_TASK`), not in an
  interrupt.
- Each cycle: `weight_measure()` (timeout and limit values of a single
  sample, with the two retries of Requirement 2.5), then
  `components/weight_monitor` (stability window; range and 5 g checks on the
  stable weight, confirmed with two further stable weights; sensor-fault
  state; 60 s without a stable weight = sensor fault). See
  `components/weight/README.md`, "Interpretation of Requirements 2.3 to 2.5".
- Sensor fault: `LED_STATUS_FAULT_FLASH`, measurement only every 10 s, the
  stable-weight mailbox is emptied. Valid values again: `LED_STATUS_OFF` until
  the dose evaluation sets the LED, and the log line "Sensor recovered:
  evaluation resumed" (without weight).
- Start and end of a sensor fault are queued as FAULT reports
  (`REPORT_STATUS_SENSOR_FAULT`, active / cleared) in the report buffer
  (`components/report_buffer`); they are sent by the BLE thread now or after
  the reconnect.
- Interface for the dose evaluation: `weight_task_get_stable()` returns the
  newest stable weight from a one-element queue (`xQueueOverwrite()`). No
  weight is delivered during a sensor fault.
- Weights are never logged (Requirement 4.4).

The intake window for the 5 g change check of the stable weight
(Requirement 2.4) comes from the
ESP32 clock (`components/wall_clock`,
`wall_clock_service_intake_window_active()`). Without a valid time (state
"no time", Requirement 3.3), without a registered table of expected weights,
or after the day end it is "outside an intake window" (fail closed).

Without a registered table every stable change above 5 g outside a window
counts as implausible (sensor fault after confirmation); short forces while
a tablet is taken out do not.

Not yet implemented: dose evaluation (`dosing_evaluate()`, which also queues
the RESULT reports) and the BLE thread that sends the buffered reports
(tasks 18, 19).

## Modules

- `weight`: HX711 reads, calibration constants, plausibility checks and
  stability window.
- `weight_monitor`: per-cycle logic of the weight-measurement thread.
- `sensor_fault`: sensor-fault state machine (Requirements 2.6, 2.7).
- `calibration`: serial commissioning calibration (Requirement 2.8).
- `persistence`: calibration data and pre-shared key in NVS.
- `psk_commissioning`: serial commissioning of the pre-shared key
  (Requirement 4.7).
- `serial_line`: line input and console UART for the serial commissioning
  dialogs.
- `dosing`: schedule table and dose-state evaluation.
- `day_end`: check of the last intake window and the wait for the reports
  before deep sleep (Requirements 1.6, 1.7).
- `link_supervisor`: heartbeat after STARTUP, acknowledgement timeout,
  autonomous mode, report flush while connected, no heartbeat after DAY_END
  (task 19).
- `startup_session`: start-up connection logic (3 x 5 s, STARTUP, FAULT "no
  time", reconnect), Requirements 3.1 to 3.3.
- `dose_monitor`: filling check, table registration, evaluation with LED
  colour and RESULT reports on change, day-end trigger (task 21).
- `report_buffer`: ring buffer of RESULT, FAULT and DAY_END reports
  (exactly once, in order, buffered while disconnected).
- `wall_clock`: ESP32 clock (Unix time from the Raspberry Pi plus esp_timer,
  Austrian local time, state "no time", current row, intake window).
- `app_log`: logging thread, non-blocking queue and health-data filter
  (Requirements 4.4, 5.1 to 5.4, task 5).
- `led`: RGB status handling and startup self-test.
- `ble`: NimBLE transport, heartbeat, reconnect, and buffered results.
- `secure_channel`: authenticated key agreement, encryption, and replay checks.

Keep dose evaluation and user-visible safety feedback local to the ESP32, as
specified in the documentation under "Software Architecture".

## MISRA screening (`ctest -R misra_c_screening`)

Registered in `CMakeLists.txt`, implemented in `code/tests/misra/check.cmake`
(see `docs/code-style.md`). Two ESP32 specifics:

- `sys/queue.h` of the toolchain is passed to cppcheck with `--include`
  (`FORCE_INCLUDE_FILES`, path derived from `CMAKE_C_COMPILER`): the NimBLE
  header `os/os_mbuf.h` uses `STAILQ_HEAD` from it. Without it cppcheck stops
  with a syntax error and, until this fix, skipped
  `components/ble/ble_secure_transport.c` without any message.
- Critical cppcheck errors now fail the test instead of being hidden by the
  suppression of the ESP-IDF headers; only MISRA findings are suppressed
  there.

Known patterns from ESP-IDF and NimBLE macros (not changed, listed in the
report): Rules 10.1/10.4 in `ESP_LOG_LEVEL()` (only in
`components/app_log/app_log_esp32.c`) and in comparisons with
`BLE_HS_CONN_HANDLE_NONE`, Rule 10.3 when assigning it, Rule 11.6 in
`OS_MBUF_PKTLEN()`, Rule 7.2 in `portMUX_INITIALIZER_UNLOCKED`. Probable
false alarm: Rule 7.2 at `UINT64_C(...)` in `code/protocol/src/startup_message.c`
(cppcheck does not know `UINT64_C` from the toolchain). Status after the fix
of the own findings (2026-11-29): 0 critical, 0 mandatory, 32 required (all
of the kinds above), 31 advisory.
