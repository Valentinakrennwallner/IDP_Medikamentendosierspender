# Open tasks

Status of the implementation against the Design Document (`docs/design/start.pdf`).
Reviewed on 2026-11-20 against the repository snapshot of that day.

Numbers follow the order of the original task list. Requirement numbers in
brackets refer to Design Document, Chapter 6.

Status: **in progress (name)** = reserved, someone is working on it, **done** = implemented and host tests pass, **partial** = parts exist,
see note, **open** = not started.

## Rules for every task

Follow `docs/code-style.md` (MISRA C, a purpose comment on every function with
"Design Document, Chapter N, Section N.M" references per start.pdf). Add host
tests, keep ctest and the WSL host build green, and update the affected README.
Change one thing at a time, document the change and state if further changes
are needed. Don't change unrelated code. Log the prompt in
`docs/audit-logs/prompts.md` and update the status in this file.

Preamble to put in front of every prompt (original, unchanged):

```text
Follow docs/code-style.md (MISRA C, a purpose comment on every function with "Design Document, Chapter N, Section N.M" references per start.pdf). Add host tests, keep ctest and the WSL host build green, and update the affected README. Change one thing at a time, document the change and state if further changes are needed. Don't change unrelated code.
```

To work on a task: give the AI the preamble plus the task prompt, review the result, then update the status here.

## Overview

| # | Task | Area | Status |
|---|------|------|--------|
| 1 | Configurable tolerance | ESP32 | done |
| 2 | MISRA: dynamic allocation | both | done |
| 3 | MISRA: stdio | Pi | done |
| 4 | Pi logging module | Pi | done |
| 5 | ESP32 logging wrapper | ESP32 | done (Valentina) - hardware-tested; flush before deep sleep/restart not yet checked on the board |
| 6 | Result and fault payloads | protocol | done |
| 7 | Gateway message dispatch | Pi | done |
| 8 | Calibration data and NVS | ESP32 | done (Valentina) |
| 9 | Serial calibration | ESP32 | done (Valentina) |
| 10 | Measurement with retries | ESP32 | done (Johannes) |
| 11 | Sensor-fault state | ESP32 | done (Johannes) |
| 12 | Filling check | ESP32 | done (ESP32, hardware-tested); end-to-end test with Pi passed 2026-12-07 (task 27) |
| 13 | Expected-weight table | ESP32 | done (ESP32, hardware-tested) |
| 14 | Dose evaluation | ESP32 | done (ESP32, hardware-tested); end-to-end test with Pi 2026-12-07 (task 27): chain passed, result "wrong amount" due to the tolerance (known limitation, see task 1); open decision: tablet weight for blue |
| 15 | Result reporting and buffering | ESP32 | done (Valentina) |
| 16 | Day end and deep sleep | ESP32 | done (Valentina, ESP32, hardware-tested); day end with Pi passed on the hardware 2026-12-09; known issue K1: no reconnect after the day end (see docs/hardware-test-plan.md) |
| 17 | PSK commissioning | ESP32 | done (Valentina) |
| 18 | Start-up connection | ESP32 | done (Valentina) - hardware-tested without Pi; end-to-end test with Pi passed 2026-12-07 (task 27) |
| 19 | Heartbeat and reconnect task | ESP32 | done (Valentina, ESP32, host-tested); end-to-end test with Pi passed 2026-12-07 (task 27) |
| 20 | ESP32 clock | ESP32 | done (Valentina) |
| 21 | FreeRTOS tasks and app_main | ESP32 | done (Valentina) |
| 22 | Config loader | Pi | done |
| 23 | Schedule build | Pi | done |
| 24 | Reminders | Pi | done |
| 25 | NTP integration | Pi | done (Johannes, with task 27 step 2) |
| 26 | Alert mapping | Pi | done (Johannes) - host-tested; wired into main in task 27 |
| 27 | Gateway main | Pi | done (Johannes) - end-to-end test on the hardware passed 2026-12-07 |
| 28 | Loopback integration test | verification | done |
| 29 | Interop CI script | verification | done |
| 30 | Traceability matrix | verification | done |
| 31 | Hardware test plan | verification | done |
| 32 | Crypto review package | verification | done |

Summary: 32 done, 0 partial, 0 in progress, 0 open.

Suggested order: finish the dosing logic (1, 12–14), then the ESP32 sensor
path (8–11), then wire both applications (20, 21 and 22–27), then verification.

## Tasks

### 1. Configurable tolerance — done
Prompt (original, unchanged):

```text
Define a tolerance percentage as a configurable option for filling-check and dose comparison.
```

- Note: `DOSING_TOLERANCE_MILLIGRAMS` exists as a fixed absolute value in
  `code/esp32/components/dosing/dosing.h`.
- Group decision (2026-11-29): fixed **50 mg** instead of 20 mg (measured noise
  about +-3 to 5 mg, drift plus calibration error up to about 20 mg, lightest
  tested tablet 270 mg; works for tablets from about 70 mg, lighter tablets such
  as Sofran at about 27 mg are a documented system limit). The percentage (5 %
  of the daily amount, GitHub issue #1) was rejected. Value changed, host tests
  adjusted (boundaries +-50 mg taken, +-51 mg not), rationale in
  `code/esp32/components/dosing/README.md`. No longer blocked.
- Still open: compare with the target value W_after (current implementation, as
  in the Design Document) or with the change since the last stable measurement
  (separate decision).
- Done (2026-12-08): checked that the filling check, the comparison with
  W_after/W_before and the day-end check all use `DOSING_TOLERANCE_MILLIGRAMS`;
  host tests completed (filling check -51 mg rejected, +-50 mg taken and
  +-51 mg not outside an intake window, `dosing_tests`); finding (a) of the
  task 27 end-to-end test (tolerance tight for the prototype mechanics) added
  as a known limitation to `code/esp32/components/dosing/README.md`. The
  comparison basis stays a separate open decision (see "Open decisions").

### 2. MISRA: dynamic allocation — done
Prompt (original, unchanged):

```text
MISRA: dynamic allocation. "Replace calloc/free in both secure_channel backends with caller-provided fixed state (API change in secure_channel.h), or document a deviation. Keep the interop check passing."
```

- Done: static session pool in both backends, see `docs/misra-deviations.md`.
- Follow-up: `malloc`/`calloc` remain in `bluez_central.c` and `telegram.c` (Rule 21.3, listed as open finding).

### 3. MISRA: stdio — done
Prompt (original, unchanged):

```text
MISRA: stdio. "Remove stdio use from production sources outside the logging module, and fix the required-rule findings in telegram.c and time_sync.c."
```

- Note: `<stdio.h>` is still used in `telegram.c`, `time_sync.c` and `bluez_central.c`.
- Done (2026-12-08, decision: fix, no deviation): no production source of the
  gateway outside the logging module includes `<stdio.h>` any more.
  - `time_sync.c`: last valid time with `open()`/`read()`/`write()`/`close()`,
    number formatted and parsed in the module; file format unchanged (decimal
    number and newline). Stricter than before: leading spaces and `+` are no
    longer accepted (never written by the gateway). A new file gets mode 600.
  - new module `code/raspberry-pi/src/text` (`bounded_text_copy()` with the
    exact result of `snprintf("%s")`, `bounded_text_append()`), used in
    `bluez_central.c` (four copies, behaviour unchanged) and `telegram.c`.
  - `telegram.c`: URL and POST body built with `telegram_build_url()` and
    `telegram_build_post_fields()` (error on truncation as before), fixed
    buffers instead of `malloc()`/`free()` (Rule 21.3), wiped after the
    request; final `else` added (Rule 15.7).
  - Host tests: `bounded_text_tests` (new, compared with `snprintf()`),
    `telegram_tests` (builders), `time_sync_tests` (file format).
  - Screening: required findings 58 -> 38 (21.6: 16 -> 0, 21.3: 8 -> 4,
    15.7: 3 -> 2; 22.10 stays a probable false positive, now at the
    `read()`/`write()` loops of `time_sync.c`). `docs/misra-deviations.md`
    updated. Still open: `malloc`/`calloc`/`free` in `bluez_central.c`
    (Rule 21.3, task 2 follow-up).

### 4. Pi logging module — done
Prompt (original, unchanged):

```text
Pi logging module. "Add src/logging with log_info/warn/error(module, ...) printing timestamp, module and level to the terminal, never stored. Reject health data (no formats for names, doses or weights). Add a start-up message with the software version. Run output in a low-priority thread that never blocks and keeps going if
```

- Note: the sentence was cut off in the original list; the ending above follows Requirement 5.4.
- Done: `code/raspberry-pi/src/logging`, tests in `test/logging_test.c`.

### 5. ESP32 logging wrapper — done (Valentina) - hardware-tested; flush before deep sleep/restart not yet checked on the board
Prompt (original, unchanged):

```text
ESP32 logging wrapper. "Add an ESP32 app_log component over ESP-IDF logging with module name, level and timestamp, a version start-up message, and a rule that no health data is logged. Use it in led, weight and ble."
```

- Implemented: `code/esp32/components/app_log` - non-variadic API like the Pi (`app_log_info/warn/error`, `*_code` variants, `app_log_ble_address()` as documented filter exception), health-data filter as on the Pi (module `[a-z_]` 1-15, message printable 1-120 without digits and `%`, rejected messages replaced; pure part `app_log_entry.c`, tests in `code/esp32/test/app_log_test.c`), static queue of 16 entries without blocking, logging thread with priority 2 printing through the ESP-IDF logging functions (timestamp in ms since boot, level, module), dropped messages counted and reported, start-up message "Firmware started, version 0.1.0" first (`PROJECT_VER` in `code/esp32/CMakeLists.txt`), `app_log_flush()` (at most 500 ms) before deep sleep and restart. All 85 production `ESP_LOGx` calls in 10 files converted (all ESP32 modules, not only led/weight/ble); texts with digits reworded ("every ten seconds"), runtime values as codes (`esp_err_t` numbers instead of `esp_err_to_name()`).
- Hardware test passed (2026-11-29): first application line "Firmware started, version 0.1.0"; all own messages without digits ("three attempts", "ten seconds", "in time"); sensor fault and recovery logged correctly; code format "BLE link closed, reason (code 534)". Not yet checked on the board: `app_log_flush()` before deep sleep and restart (with the next day-end test or a recalibration / PSK entry).

### 6. Result and fault payloads — done
Prompt (original, unchanged):

```text
Result and fault payloads. "Define message types 4 (RESULT) and 6 (FAULT) in protocol/: a versioned fixed-size encoding with status enum (taken, not yet taken, wrong amount, missed, unscheduled removal, filling error, sensor fault, no time) and no weights or times. Add encode/decode, size limits, validation and tests. Update SECURE_CHANNEL.md."
```

- Done: `code/protocol/include/report_message.h`, `src/report_message.c`, `SECURE_CHANNEL.md`.

### 7. Gateway message dispatch — done
Prompt (original, unchanged):

```text
Gateway message dispatch. "Add a gateway handler for authenticated RESULT, FAULT and DAY_END messages that decodes them and calls alert callbacks. Plug it into ble_central_config_t.on_message and test it with fake payloads."
```

- Done: `code/raspberry-pi/src/ble/message_dispatch.c`.
- Follow-up: the handler is wired into `main()` in task 27.

### 8. Calibration data and NVS — done (Valentina)
Prompt (original, unchanged):

```text
Calibration data and NVS. "Add persistence (NVS blob with version and checksum) for tare offset and counts-per-gram. Load/validate/save API, and fail closed when data is missing or corrupt (2.8)."
```

- Done: `code/esp32/components/persistence` (versioned NVS blob with CRC-32, fail-closed load, no fallback to `WEIGHT_COUNTS_PER_GRAM`), tests in `code/esp32/test/persistence_test.c`.
- Hardware test passed (2026-11-22): first start MISSING, tare measured, saved and loaded; after reset loaded at once with the same tare; 1-euro coin (7.5 g) measured as 7.49 g.
- Follow-up: start the serial calibration when no valid calibration is loaded (task 9) and load the calibration at start-up before any evaluation (task 21).

### 9. Serial calibration — done (Valentina)
Prompt (original, unchanged):

```text
Serial calibration. "Add weight_calibrate(): a serial UART dialog that measures the empty container and a reference weight, computes the factor, and stores it. Add a pure computation function with host tests."
```

- Done: `code/esp32/components/calibration` (`weight_calibrate()` UART dialog, `calibration_compute_counts_per_gram()`, `calibration_parse_grams()`), `weight_measure_raw_mean()` in `components/weight`, `persistence_erase_and_init()` (only after typing `ERASE`), tests in `code/esp32/test/calibration_test.c`.
- Hardware test passed (2026-11-22): dialog with a 2-euro coin (8.5 g), factor saved and reloaded, control measurement 8.497 g; cancelling with `q` saved nothing and kept the previous calibration; cross-check with 1-euro coin 7.48 g and 10-cent coin 4.09 g.
- Follow-up: call `weight_calibrate()` at start-up when no valid calibration is loaded, before any evaluation (task 21).

### 10. Measurement with retries — done (Johannes)
Prompt (original, unchanged):

```text
Measurement with retries. "Add weight_measure(): on a faulty result, poll twice more and report a sensor fault only if both fail (2.5). Reuse weight_read(). Return a typed status and test it with mocked sequences."
```

- Done: `weight_measure()` in `code/esp32/components/weight`, tests in `code/esp32/test/weight_test.c`.
- Follow-up: the application must call `weight_measure()` instead of `weight_read()` (tasks 11 and 21).
- Issue (found in the task 21 hardware test, 2026-11-29; resolved, see the fix below; the diagnosis later showed that only the 5 g check outside a window triggered): removing a 1-cent coin (2.3 g) caused "Sensor fault" in 4 of 4 cases, also inside an intake window; placing a coin never did. Analysis: `weight_read()` checks every single raw HX711 sample against the range -5 g / 100 g (Requirement 2.3, also inside a window) and, only outside a window, against a change above 5 g from the last plausible raw sample (Requirement 2.4); `weight_measure()` repeats a faulty read twice immediately (Requirement 2.5), so all three samples lie within about 0.3 s; `sensor_fault_update()` enters the fault on the first such result. Gripping the coin presses on or lifts the light container for 1-2 s (outliers of 11-35 g were already seen during the calibration), so three consecutive samples fall outside the range. Placing a coin causes no such force. The stability window comes after these checks and does not help. Planned fix (own branch after task 21, to be agreed with Johannes): first a temporary diagnostic log of the reason (below -5 g, above 100 g, change above 5 g, timeout, limit value; no weights), then apply the range and 5 g checks to the stable weight instead of single raw samples (raw samples keep the timeout and limit-value checks with retries; interpretation of "measurement" in Requirements 2.3 and 2.4 to be documented), plus "no stable weight for 60 s = sensor fault". Alternatives considered: spreading the two retries over time (e.g. 2 s apart), relaxing the limits (rejected, contradicts Requirement 2.3).
- Fix implemented (branch `fix/sensor-fault-handling`): diagnosis on the board showed "change > 5 g" on all three samples outside a window, inside a window no fault at all. Since the fix `weight_read()`/`weight_measure()` check only timeout and limit values on single samples (with the two retries); the range -5 g / 100 g (`weight_in_range()`) and the 5 g change outside a window (against the last accepted stable weight) are checked on the stable weight in `components/weight_monitor`, confirmed with the next two stable weights (Requirement 2.5); no stable weight for 60 s is a sensor fault that ends with the first plausible stable weight. The calibration control measurement uses `weight_measure_stable()` (stable weight within -5 g to 100 g). Interpretation of "measurement" in Requirements 2.3/2.4 documented in `code/esp32/components/weight/README.md`. Tests adapted in `weight_test.c` and `weight_monitor_test.c`.
- Hardware test of the fix passed (2026-11-29, outside an intake window): taking out and putting back a 1-cent coin (2.3 g) several times without a sensor fault; a 2-euro coin (8.5 g) put on and taken off caused a sensor fault each time and recovery after 10 s (stable change above 5 g, as required by Requirement 2.4). The 60 s rule (no stable weight) is only checked by the host tests (`weight_monitor_tests`). The open issue is resolved.

### 11. Sensor-fault state — done (Johannes)
Prompt (original, unchanged):

```text
Sensor-fault state. "Add a small state machine for sensor-fault handling (2.6, 2.7): suspend evaluation, flash red, emit a fault event, recheck every 10 s, and resume when valid. It must be testable with an injected clock."
```

- Done: `code/esp32/components/sensor_fault` (state machine with injected millisecond clock), tests in `code/esp32/test/sensor_fault_test.c`.
- Follow-up: the LED call (`LED_STATUS_FAULT_FLASH`), the FAULT report to the Raspberry Pi and the measurement task are wired in task 21; the FAULT report also needs task 15.
- Issue "sensor fault on every coin removal" resolved, see task 10 (fix and hardware test 2026-11-29).

### 12. Filling check — done (ESP32, hardware-tested); end-to-end test with Pi passed 2026-12-07 (task 27)
Prompt (original, unchanged):

```text
Filling check. "Add weight_check_filling() (2.9, 2.10): compare the measured weight with the sum of the day's target weights within a tolerance, flash red and report on failure, and recheck every 10 s. First ask me for the tolerance value, and put it in one constant."
```

- Note: the comparison exists as `dosing_filling_is_correct()` with the agreed
  tolerance of 50 mg (task 1).
- Implemented in task 21 (`components/dose_monitor`, `main/dose_task.c`):
  flashing red, FAULT "filling error" on change, recheck every 10 s, strictly
  against the day's total (restart during the day is a documented system
  limit).
- Hardware test passed in task 21, scenario 1 (2026-11-29): incorrect filling
  detected (flashing red), after correction table registered and evaluation
  started. The FAULT "filling error" is only tested up to the report buffer;
  its delivery to the Raspberry Pi over BLE is part of the end-to-end test
  (task 27).

### 13. Expected-weight table — done (ESP32, hardware-tested)
Prompt (original, unchanged):

```text
Expected-weight table. "Add table_create() (2.11): from the received schedule build rows (start, end, W_before, W_after) for each 1 h intake window and each gap. Cover boundaries (adjacent windows, midnight) in tests."
```

- Note: implemented as `dosing_table_create()` with tests for adjacent windows and
  midnight. Check against the Design Document and close, or rename to `table_create()`.
- Task 21: the table is built from the STARTUP schedule and registered with the
  clock after the filling check.
- Checked against the Design Document (2026-11-29): rows match Requirement 2.11
  and Chapter 3, Table 6 (initial row up to the first intake, one 1 h window row
  per intake, a row for each gap with W_before = W_after, end after the last
  window); `dosing_tests` checks the Table 6 rows one to one; the table is
  created after the filling check (Requirement 2.11, task 21). Hardware-tested
  with task 21 (scenarios 1-3).
- Deviation (name only, not renamed): Chapter 2, Section 2.1 names the
  function `table_create()`; the implementation is `dosing_table_create()`
  (module prefix of the dosing component). Likewise `dose_evaluate()` is
  `dosing_evaluate()` (task 14). Additional limits not given in the Design
  Document (at most 16 intakes, no overlapping windows, no window past
  midnight, at most 100 g in total) are documented in
  `code/esp32/components/dosing/README.md`.

### 14. Dose evaluation — done (ESP32, hardware-tested); end-to-end test with Pi 2026-12-07 (task 27): chain passed, result "wrong amount" due to the tolerance (known limitation, see task 1); open decision: tablet weight for blue
Prompt (original, unchanged):

```text
Dose evaluation. "Add pure dose_evaluate() (2.12, 2.13, 1.8) returning status and LED state. Check W_after first, then W_before inside a window, then wrong amount (blue if within one tablet weight, else red), and missed/unscheduled outside a window. It needs the tablet weight for the blue rule; extend the startup message if required. Add full table-driven tests."
```

- Note: implemented as `dosing_evaluate()` with tests. The blue rule uses a fixed
  `DOSING_MIN_TABLET_WEIGHT_MILLIGRAMS` (100 mg) instead of the real tablet weight
  from the startup message.
- Task 21: called for every stable weight by the dose-evaluation thread; LED
  colour and RESULT reports on change (mapping in
  `code/esp32/components/dose_monitor/README.md`).
- Hardware test passed in task 21, scenarios 1-3 (2026-11-29): off, green,
  blue, red, missed, late intake, unscheduled removal, reports only on change.
  RESULT reports are only tested up to the report buffer; delivery to the
  Raspberry Pi is part of the end-to-end test (task 27).
- Deviation (name only): Chapter 2, Section 2.1 names `dose_evaluate()`; the
  implementation is `dosing_evaluate()`.
- Still open decision: real tablet weight for the blue rule or the fixed
  100 mg (see "Open decisions").

### 15. Result reporting and buffering — done (Valentina)
Prompt (original, unchanged):

```text
Result reporting and buffering. "Add a fixed-size ring buffer of results (3.2). Report each new result once; buffer while disconnected; flush in order after reconnect. Test overflow behaviour and an exactly-once guarantee."
```

- Implemented: `code/esp32/components/report_buffer` (127 RESULT/FAULT/DAY_END reports, oldest dropped on overflow, report sequence number assigned at the first send attempt and kept for a resend, send function `report_buffer_send_fn`) and the ESP32 binding with spinlock (`report_buffer_service_*`); the weight task queues the sensor fault (active and cleared). Tests in `code/esp32/test/report_buffer_test.c`.
- Hardware test: together with tasks 18/19 (BLE), which provide the send function; until then the reports only stay in the buffer.
- Known limitation: the Raspberry Pi does not acknowledge reports, so a report lost on the air when the connection breaks is not resent (see the component README).
- Follow-up: the BLE transport provides the send function and calls `report_buffer_service_flush()` after every (re)connect (tasks 18, 19); the dose evaluation queues the RESULT reports (task 21).

### 16. Day end and deep sleep — done (Valentina, ESP32, hardware-tested); day end with Pi passed on the hardware 2026-12-09; known issue K1: no reconnect after the day end (see docs/hardware-test-plan.md)
Prompt (original, unchanged):

```text
Day end and deep sleep. "Add the end-of-day sequence (1.6, 1.7): last-row check, red LED plus hold on a missed dose (led_status_prepare_for_deep_sleep), report missed dose and end of day, close BLE, esp_deep_sleep_start(). Wake only on the EN reset."
```

- Implemented: `code/esp32/components/day_end` (check of the last intake window against W_after with `DOSING_TOLERANCE_MILLIGRAMS` via `dosing_evaluate()`, intake index of the last intake, 5 min wait `DAY_END_FLUSH_TIMEOUT_MS` for the reports), sequence `main/day_end_sequence.c` (LED red and held or off, RESULT missed and DAY_END queued, wait for sending, `app_ble_close()`, all wake-up sources disabled, `esp_deep_sleep_start()`, wake only on EN), trigger with the first stable weight after the day end (waits during a sensor fault; originally in the weight thread, since task 21 in the dose-evaluation thread, which stops the measurement with `weight_task_stop()`), BLE interface `main/app_ble.h` (stub `main/app_ble_stub.c` until task 18, now `main/app_ble.c`). Tests in `code/esp32/test/day_end_test.c`.
- Group decisions: 5 min wait; unsent reports are lost in deep sleep (no NVS; red LED shows the missed dose locally, the Raspberry Pi alerts after 2 min without DAY_END, Requirement 3.5); no evaluation during a sensor fault, the day end waits for valid values.
- Hardware test passed: task 16 itself (temporary test block, not committed) and task 21, scenario 3 (2026-11-29: day end at 11:00 through the dose-evaluation thread, "Day end: last intake window checked", 300 s wait, "5 report(s) not sent", deep sleep). The delivery of the missed-dose RESULT and DAY_END over BLE is not tested yet (end-to-end test, task 27).
- Done in later tasks: `app_ble_stub.c` replaced by `main/app_ble.c` with `ble_secure_transport_close()` (task 18); day-end check moved into the dose-evaluation thread and the result log made neutral (task 21). Sending reports while connected added in task 19 (flush at every tick, heartbeat stopped after DAY_END, 500 ms before `app_ble_close()`).

### 17. PSK commissioning — done (Valentina)
Prompt (original, unchanged):

```text
ESP32 connectivity and application - PSK commissioning. Add serial-based commissioning of the 32-byte PSK into NVS (4.7). Reject an all-zero key, never log it, and add a loader for ble_secure_transport_start()."
```

- Implemented: `persistence_psk_save()` / `persistence_psk_load()` (loader for `ble_secure_transport_start()`, output zeroed unless `PERSISTENCE_OK`) and `persistence_psk_is_acceptable()` (rejects all-equal bytes and +-1 sequences) in `components/persistence`; serial dialog `psk_commission()` in `components/psk_commissioning` (64 hex characters as in `psk_hex`, entered twice, masked echo, `REPLACE` for an existing key, verify by reload, `mbedtls_platform_zeroize()` for every copy); line input and console UART taken out of the calibration into `components/serial_line`. Tests in `persistence_test.c` and `psk_commissioning_test.c`; `calibration_tests` unchanged.
- Hardware test passed (2026-11-23): key entered twice (only `*` visible), saved and verified, `persistence_psk_load()` returned `PERSISTENCE_OK`; after a restart the `REPLACE` prompt appeared, different entries were detected, cancelling with `q` saved nothing and the old key stayed loadable. Calibration dialog after the `serial_line` refactoring: factor 17643 counts per gram, control measurement 8.495 g; cancelling with `q` saved nothing.
- Follow-up: load the key at start-up, start BLE only on `PERSISTENCE_OK` and run `psk_commission()` otherwise (tasks 18, 21).

### 18. Start-up connection — done (Valentina) - hardware-tested without Pi; end-to-end test with Pi passed 2026-12-07 (task 27)
Prompt (original, unchanged):

```text
Startup connection.

ESP32 Implement start-up connection (3.1, 3.3): three attempts 5 s apart, then no evaluation, flashing red, and keep retrying. Wait for STARTUP data and decode it with ble_startup_receiver.
```

- Note: `startup_receiver` exists; the retry logic and wiring are missing.
- Split into steps (group decision): A transport start and hardening, B start-up logic (3 x 5 s windows, STARTUP, FAULT "no time"), C application BLE thread (priority 4, replaces `app_ble_stub.c`). Heartbeat and report sending stay in task 19.
- Step A implemented: PSK loaded after the calibration, BLE only on `PERSISTENCE_OK`, otherwise flashing red and `psk_commission()` with restart; transport events (established / disconnected), sending from other tasks through the NimBLE event queue (`ble_secure_transport_send_from_task()`), busy instead of closing the connection, final `ble_secure_transport_close()` without new advertising (used by `app_ble_close()` at the day end), own BLE address in the log, NimBLE host stack 6144 bytes. Application messages are rejected until step B/C. Step A done.
- Hardware test step A passed (2026-11-29, iPhone, nRF Connect): start without crash, "BLE secure transport started", own BLE address logged, advertising as "MedDisp"; connect without action -> after 15 s "Handshake not completed", disconnect, advertising again; notify on and write `00` -> immediate disconnect, advertising again; ClientHello with the P-256 base point as test key -> ServerHello notified, "NimBLE host stack: 2972 bytes never used" (6144-byte stack sufficient), disconnect after 15 s, during teardown additionally "Notifications disabled by the central: disconnecting". MTU-too-small test not possible (iOS has no MTU selection); missing-PSK test skipped (erasing the flash would also erase the calibration). Found and fixed during the test: `CONFIG_MBEDTLS_HKDF_C` was not enabled (link error), `ble_att_set_preferred_mtu()` was called before `nimble_port_init()` (LoadProhibited crash at start).
- Steps B and C implemented together (group decision): `code/esp32/components/startup_session` (pure logic, tests in `code/esp32/test/startup_session_test.c`) and the BLE application thread `main/app_ble.c` (priority 4, stack 4096 bytes, replaces `app_ble_stub.c`): STARTUP passed from the NimBLE host task through a queue, clock set, schedule copy (`app_ble_get_startup_schedule()`), "no schedule and time" after 15 s, FAULT "no time" with disconnect (`ble_secure_transport_disconnect()`, keeps advertising), minimal flush of the report buffer after each handshake and before ending a connection; LED combination of sensor fault and "no schedule" in `main/app_led.c`. Further group decisions: on a reconnect a missing or unreadable STARTUP only disconnects (no FAULT, the clock is valid); FAULT "no time" only on change. Hardware test of steps B/C passed without Pi (2026-11-29): start without crash, "BLE started: waiting for schedule and time", own BLE address logged, advertising running; after about 15 s "No schedule and time after 3 attempts: no evaluation, red LED flashing" and flashing red LED; HX711 DT disconnected -> "Sensor fault", reconnected -> "Sensor recovered" and the LED keeps flashing (no schedule); handshake timeout as in step A.
- Pending end-to-end test with the Raspberry Pi (task 27 or a Pi test program): 10 s STARTUP timeout, valid and invalid STARTUP, FAULT "no time" received by the Pi, clock set from the STARTUP.
- Decisions for steps B/C: "attempt" = 5 s advertising window, after 3 windows without a valid STARTUP flashing red; "connected" = valid STARTUP received; invalid or missing STARTUP (10 s after the handshake): FAULT "no time", then disconnect; table limits checked with `dosing_table_create()` on reception (table not registered); on reconnect only the time is used; schedule copy with `app_ble_get_startup_schedule()`; flag "no schedule" respected by the weight task's LED.

### 19. Heartbeat and reconnect task — done (Valentina, ESP32, host-tested); end-to-end test with Pi passed 2026-12-07 (task 27)
Prompt (original, unchanged):

```text
ESP32 Implement Heartbeat and reconnect task. Wire heartbeat_client to the transport with a monotonic clock: send heartbeats every 30 s, handle acknowledgements, disconnect after 2 min, and enter autonomous mode (3.2, 3.4). After reconnect, flush buffered results and apply the received time.
```

- Note: `heartbeat_client` exists with tests; the task and wiring are missing.
- Implemented: `code/esp32/components/link_supervisor` (pure logic on top of `heartbeat_client`, tests in `code/esp32/test/link_supervisor_test.c`) wired into the BLE thread `main/app_ble.c`: heartbeat every 30 s on each connection after a valid STARTUP, acknowledgements passed on, 2 min without acknowledgement -> disconnect (advertising continues) and autonomous mode, autonomous mode also on a stack disconnect, report buffer flushed at every 1 s tick while connected (replaces the minimal flush of task 18), heartbeat stopped once DAY_END is handed to the transport, 500 ms wait before `app_ble_close()`. `heartbeat_client` supports `HEARTBEAT_SEND_BUSY` (busy transport retried at the next tick, test added in `code/raspberry-pi/test/heartbeat_client_test.c`).
- Group decisions / deviations: heartbeat in the BLE thread instead of an own heartbeat thread (Table 2, same priority, no races); "reconnect every 5 s" = continuous advertising (the Pi reconnects every 5 s); heartbeat only after a valid STARTUP; flush at every tick; no heartbeat after DAY_END. Known edge case: the Pi reconnects right after DAY_END during the day-end wait and alerts after 2 min without heartbeat (false alarm, documented in `code/esp32/components/link_supervisor/README.md`).
- Regression hardware test without Pi passed (2026-11-29): start without crash, flashing red after 15 s (no schedule), nRF Connect connection without handshake -> handshake timeout after 15 s without "autonomous mode" or heartbeat messages, advertising again afterwards; 1-cent coin out/in without sensor fault; about 3 min running time without errors or restart. Heartbeat, acknowledgement timeout, reports while connected and DAY_END delivery need the end-to-end test (task 27).

### 20. ESP32 clock — done (Valentina)
Prompt (original, unchanged):

```text
ESP32 clock. Add a time source set from the received Unix time plus esp_timer. Provide 'current row' and 'window active' queries for the table, and handle the 'no time' state (3.3).
```

- Implemented: `code/esp32/components/wall_clock` (pure logic with injected monotonic time, Austrian local time CET/CEST with the EU summer-time rule, accepted range 2026-01-01 to 2099-12-31 UTC, state "no time", current row, intake window, day end and day change) and the ESP32 binding with esp_timer (`wall_clock_service_*`); `dosing_table_find_row()` taken out of `dosing_evaluate()`; `weight_task_intake_window_active()` asks the clock. Tests in `code/esp32/test/wall_clock_test.c` and `dosing_test.c`.
- Hardware test: together with task 18, which sets the time from the STARTUP message (`wall_clock_service_set_unix_time()`); until then nothing sets the time on the hardware.
- Follow-up: the table of expected weights is registered after the filling check in task 21 (`wall_clock_service_set_table()`). Until then no intake window is active.

### 21. FreeRTOS tasks and app_main — done (Valentina)
Prompt (original, unchanged):

```text
ESP32 Create the FreeRTOS tasks and priorities from Design Document Table 2.3 (weight and dose high; BLE and heartbeat medium; logging low). Interrupts only notify tasks. Replace the app_main stub and keep the LED self-test first.
```

- Weight task part (Valentina): `app_main()` runs the LED self-test, loads the calibration from NVS and otherwise runs `weight_calibrate()` without evaluation (restart after success, flashing red and a new dialog after a cancellation or error); weight-measurement thread every 1 s (priority 5, 4096 bytes) with stability window, sensor-fault state and `LED_STATUS_FAULT_FLASH` (`code/esp32/main/weight_task.c`, logic in `components/weight_monitor`, tests in `code/esp32/test/weight_monitor_test.c`); stable weights for the dose evaluation through `weight_task_get_stable()`.
- Hardware test of the weight task part passed (2026-11-23): start with the calibration from NVS without dialog, weight task running; weight jump above 5 g -> red LED flashes, off again after the recheck; HX711 DT disconnected -> red LED flashes continuously, reconnected -> LED off. Task 21 stays in progress (BLE, clock, buffer and dose evaluation open).
- Still open: BLE connection and schedule/time reception, ESP32 clock and intake window (task 20; until then every change above 5 g counts as a sensor fault), FAULT report to the Raspberry Pi (task 15), result buffer, dose-evaluation thread (`dosing_evaluate()`), heartbeat and logging threads.
- Dose-evaluation part (Valentina): `code/esp32/components/dose_monitor` (pure logic, tests in `code/esp32/test/dose_monitor_test.c`) and the dose-evaluation thread `main/dose_task.c` (priority 5, stack 4096 bytes, schedule source passed at start, in production `app_ble_get_startup_schedule()`): filling check (flashing red, FAULT "filling error" on change, recheck every 10 s), table registered with the clock, evaluation of every stable weight with LED colour and RESULT reports on change, day-end trigger moved from the weight thread (`weight_task_stop()`); `main/app_led.c` is the single LED owner (four fault indications over the result colour). Group decisions: strict filling check (restart during the day = system limit), "not yet taken" reported, "taken" before the first window not reported, unexpected increase reported as "wrong amount" for intake 0 (transition, own status to be agreed), suspend and flash on "no valid time", results not logged (also the day-end log made neutral). - Hardware test of the dose-evaluation part passed (2026-11-29, temporary test block in `app_main.c` with clock and schedule set without Pi, removed afterwards): scenario 1 - incorrect filling detected (flashing red), after correction table registered and green, 07:00 off, removal green, about 70 mg extra blue, larger deviation red without a new report, back green, coin back off; scenario 2 - 07:58 off, 08:00 red (missed), late removal green, unscheduled removal red, put back green; scenario 3 - day end at 11:00 through the dose-evaluation thread ("Day end: last intake window checked"), 300 s wait, "5 report(s) not sent", deep sleep. Logs neutral (no weights, results or schedule times).
- Issue found in this test: every coin removal caused a 10 s sensor fault (flashing red, FAULT report). Resolved by the fix under task 10 (hardware-tested 2026-11-29).
- Not part of this task: logging thread (Table 2, low; done in task 5), heartbeat (task 19).

### 22. Config loader — done
Prompt (original, unchanged):

```text
Raspberry Pi Config loader. Add schedule_load() (1.9, 1.10, 4.6, 4.7): strict JSON parsing of device.example.json, schema and range validation, and require file mode 600. Fail with an alert if missing or invalid. No secrets in logs.
```

- Note: `schedule_load()` and `schedule_parse()` exist. Check the file-mode-600 check and the alert.
- Follow-up from task 20: reject intake windows between 02:00 and 03:00 local time. On the summer-time switch day this hour does not exist on the ESP32 clock, and on the winter-time switch day it is passed twice.
- Done (2026-12-08):
  - Mode-600 check verified in `schedule_load()` and `device_config_load()`
    (regular file, no symbolic link, owner = effective user, no group/other
    bits). An invalid schedule queues "invalid configuration"
    (`main_load_schedule()`, text tested in `gateway_events_tests`); a
    missing or unreadable file already stops the gateway in
    `device_config_load()` without a warning (no bot token, documented
    deviation of Requirement 1.10 in `src/gateway/README.md`). Host tests
    added: invalid JSON, empty file, invalid content, directory and (only as
    root) another owner for `schedule_load()`; invalid JSON and (as root)
    another owner for `device_config_load()`.
  - Time switch: no 1 h intake window may overlap 02:00-03:00 local time;
    an intake time `t` is rejected if 01:00 < `t` < 03:00 (01:00 and 03:00
    accepted, 01:01 to 02:59 rejected). Implemented in
    `schedule_check_intakes()`, tests in `schedule_tests`, rule in
    `code/raspberry-pi/src/schedule/README.md` (`device.example.json` is
    strict JSON without comments, so the rule is only in the README).
    Note: 01:59 is rejected, because its window (01:59-02:59) lies in the
    switch hour.
  - No secrets in logs: all `log_*()` calls of the gateway use constant
    texts; the token, chat id, PSK and address are never passed to the
    logging module or written anywhere else (checked in `main.c`,
    `device_config.c`, `telegram.c`, `notifier.c`).

### 23. Schedule build — done
Prompt (original, unchanged):

```text
Raspberry Pi Schedule build. Compute target weights (quantity × tablet weight) in milligrams. Build today's startup_daily_schedule_t and keep names on the Pi (1.5, 1.10).
```

- Note: `schedule_build_startup()` exists. Check against the requirements and close.
- Done (2026-12-08): checked against Requirements 1.5 and 1.10 (target weight
  = quantity x tablet weight in mg, only times and target weights in the
  start-up schedule, names and ids stay on the Pi); no gap in the code. Host
  tests added in `schedule_test.c`: target-weight limits (100 x 100 g without
  overflow, sum of one intake, exactly 100 g per day), empty schedule and
  argument errors, 16 intakes accepted and 17 rejected, encoded STARTUP
  message without names.

### 24. Reminders — done
Prompt (original, unchanged):

```text
Raspberry Pi Reminders. Add schedule_check_due() and the reminder text (names and quantities only, minimal content, 1.11, 4.5). Make the clock injectable and the Telegram send a callback.
```

- Note: `schedule_check_due()` and `schedule_format_reminder()` exist. Check and close.
- Done (2026-12-08): checked against Requirements 1.11 and 4.5: only names
  and quantities in the text, clock injected (`schedule_check_due()` gets the
  times, `reminder_tracker` the Unix time), sending as a callback (notifier
  with injected send function); no gap in the code. Host tests added in
  `schedule_test.c`: longest possible reminder fits `NOTIFIER_TEXT_CAPACITY`,
  exact buffer boundary, argument errors of both functions, umlauts. Finding:
  json-c strict mode rejects unescaped umlauts in the configuration file
  (`"Präparat"` gives "invalid configuration"); they must be written as
  `"Pr\u00e4parat"`. Documented in `code/raspberry-pi/src/schedule/README.md`,
  behaviour not changed (open decision).
- Correction (2026-12-09, test on the Raspberry Pi with json-c 0.18): the
  rejection of unescaped umlauts depends on the platform. json-c strict mode
  tests for control characters on the plain `char` value; on x86 (signed
  `char`) bytes >= 0x80 are rejected, on arm64 (unsigned `char`, the
  Raspberry Pi) raw umlauts are accepted. The host test in `schedule_test.c`
  now expects the platform's behaviour (`CHAR_MIN`); production code
  unchanged. Escapes (`\uXXXX`) work everywhere and stay the recommendation.

### 25. NTP integration — done (Johannes, with task 27 step 2)
Prompt (original, unchanged):

```text
Raspberry Pi NTP integration. Implement the time_sync_ops_t callbacks against the host NTP service, run the time_sync_step loop in its own thread, and load/save the last valid time (1.1–1.3, 4.10).
```

- Done: `ntp_clock.c` (callbacks from the kernel clock state, `ntp_adjtime()`, the source of `timedatectl`) and `time_service.c` (policy of `time_sync` in its own thread, locked reads, last valid time loaded at start and saved after every sync and at stop) in `code/raspberry-pi/src/time_sync`; tests in `time_service_test.c` (`time_service_tests`).
- Follow-up: started by `main()` in task 27, step 4; start the gateway after `time-sync.target`.

### 26. Alert mapping — done (Johannes)
Prompt (original, unchanged):

```text
Raspberry Pi Alert mapping. Map events to Telegram messages: NTP failure, bad config, sensor fault, filling error, deviation, missed dose, device unreachable (1.2, 1.6, 2.6, 2.10, 2.13, 3.5). Use minimal text with no weights.
```

- Done: `code/raspberry-pi/src/alerts` (`alert_from_result()`, `alert_from_fault()`, `alert_text()`), fixed German ASCII texts without digits, weights or names; tests in `code/raspberry-pi/test/alerts_test.c` (`alerts_tests`).
- Follow-up for task 27: call the module from the dispatcher callbacks, `time_sync` and `schedule_load()`; send with `telegram_send_message_with_time()`; repeat failed messages (Threat D3 of the security document); use `alert_text(ALERT_DEVICE_UNREACHABLE)` for the heartbeat monitor instead of the English text in `telegram_heartbeat_timeout_alert()`.

### 27. Gateway main — in progress (Johannes)
Prompt (original, unchanged):

```text
Raspberry Pi Gateway main. Wire main(): logging, config, time sync, BLE central, startup transfer after the 'connected' event (1.4), dispatcher, reminders. Stop operation while time is invalid. Add clean shutdown with last-valid-time saved.
```

- Plan in five steps: (1) device configuration loader, (2) NTP integration through chrony in its own thread with last valid time (completes task 25), (3) Telegram sending in its own thread with a queue and retries (Threat D3), (4) wiring of `main()`, (5) end-to-end test with ESP32, scale and Pi.
- Step 1 done: `code/raspberry-pi/src/config` reads `ble_address`, `psk_hex` and `telegram` from the configuration file (they were not read by any module before; `schedule_parse()` ignores them), with the mode-600 check, placeholder rejection and the same trivial-key rule as the ESP32; tests in `device_config_test.c` (`device_config_tests`).
- Step 2 done (completes task 25): `ntp_clock` and `time_service` in `code/raspberry-pi/src/time_sync`, see task 25.
- Step 3 done: `code/raspberry-pi/src/notifications/notifier.c` sends Telegram texts in its own thread from a fixed queue (16 texts, oldest dropped when full) with retries (10 s doubling up to 5 min, repeated until the Telegram API is reachable again as in Threat D3 of the security document; decision Johannes, no attempt limit); tests in `notifier_test.c` (`notifier_tests`).
- Step 4a done: `code/raspberry-pi/src/main.c` wires logging, device configuration (fails without valid Telegram credentials), time thread (`ntp_clock`, last valid time file), Telegram thread, schedule (invalid: "invalid configuration" warning, no BLE, no schedule, Requirement 1.10), BLE central with dispatcher, STARTUP after the connected event only with valid time (`ble_send_startup_data_at()`, Requirements 1.2 and 1.4), reminders once per intake time (`src/gateway/reminder_tracker.c`, Austrian local time from the ESP32 `wall_clock`, no reminders without valid time, no repeat when NTP moves the time back), warnings for reports, heartbeat timeout and "no valid time" (`src/gateway/gateway_events.c`, texts of task 26), and a clean shutdown on `SIGTERM`/`SIGINT` that saves the last valid time (MISRA 21.5 and 21.10 records updated). Call: `medication_dispenser_gateway CONFIG_FILE LAST_TIME_FILE`. Tests: `reminder_tracker_tests`, `gateway_events_tests`, `startup_transfer_tests` (new variant); `main()` itself was smoke-tested on the host with stubbed BlueZ and Telegram (start, schedule sent, reminder at the intake time, invalid configuration, shutdown with saving).
- Step 4b done: Threat D3 in `docs/security/stride.tex` has an update note (measure implemented on this branch; the status of the analysed commit stays "O", "P" after merge and a new scan); `telegram.c` uses `CURLOPT_PROTOCOLS_STR` (libcurl 7.85 or newer, no deprecation warning); the unused English `telegram_heartbeat_timeout_alert()` was removed (all warnings come from `alerts.c`).
- Step 5 (done, 2026-12-05 to 2026-12-07): end-to-end test with ESP32, scale and Pi. Passed on the real hardware: configuration loaded, NTP time valid, Telegram reminder exactly at the intake time (Austrian local time), "dispenser not reachable" warning after two minutes without heartbeat. Findings: (1) the HX711 must be wired to GPIO 33 (DT) and GPIO 32 (SCK); the Design Document lists GPIO 19/18, deviation documented in `code/esp32/components/weight/README.md`; (2) bug fixed in `bluez_central.c`: `ble_find_interface()` returned an iterator inside the property array, so `ble_dict_get()` never found the `Address` and the gateway scanned forever without connecting (not covered by host tests, found on the hardware); (3) bug fixed in `code/esp32/components/ble/ble_secure_transport.c`: the 128-bit UUID bytes gave `7e400001-b5f3-93f3-...` instead of `7e400001-b5a3-f393-...` of `ble_wire.h` and `SECURE_CHANNEL.md`, so the Pi connected but never found the message characteristic and the ESP32 closed the link after its 15 s handshake timeout (ESP32 must be flashed again; calibration and PSK stay in NVS); (4) bug fixed in `code/esp32/components/ble/ble_secure_transport.c`: NimBLE raises `BLE_GAP_EVENT_NOTIFY_TX` synchronously inside `ble_gatts_notify_custom()`, so the handler sent the same fragment again recursively until `assert failed: spinlock_acquire` rebooted the ESP32 at the first protected notification (FAULT "filling error" after the STARTUP); the event is now deferred while a notification is queued and the next fragment is sent afterwards, iteratively (found with the backtrace of `idf.py monitor`; the handshake reply uses a single notification and was not affected).
- End-to-end test results (2026-12-07, ESP32 firmware of this branch, Raspberry Pi 4 with Ubuntu 26.04.1, own Telegram bot; ESP32 newly calibrated and commissioned with a new PSK):
  - authenticated BLE connection (ECDHE + PSK), schedule and time sent, heartbeat every 30 s, connection stable (Requirements 1.4, 3.1-3.3): passed
  - empty tray: one warning "nicht die richtige Tagesmenge" on Telegram, connection kept (Requirement 2.9): passed
  - reference weight placed: "Filling correct: table registered, evaluation started" (Requirement 2.9): passed
  - sensor fault while handling the scale: warning on Telegram, cleared fault only logged; faults raised without connection are buffered and delivered after the reconnect (Requirements 2.6, 2.13): passed
  - ESP32 reset: "dispenser not reachable" after two minutes without heartbeat, automatic reconnect, schedule sent again (Requirements 3.4, 3.5): passed
  - Telegram reminder exactly at the intake time in Austrian local time, name and quantity only (Requirements 1.11, 4.5): passed
  - intake: coin removed after the reminder, RESULT received and mapped to the German warning text; the result was "falsche Menge" (Requirement 1.6): chain passed, measured removal outside the tolerance
- Findings for the team: (a) the dose tolerance of 50 mg (`DOSING_TOLERANCE_MILLIGRAMS`) is very tight for the prototype mechanics (load cell fixed with tape, calibrated with one coin); with two 1-cent coins (4.6 g) the filling was never accepted, with the calibration coin (7.5 g) it was, and the removal of the coin was rated "wrong amount"; a firm mounting, a calibration with a heavier reference or a larger tolerance should be decided; (b) the ESP32 takes the schedule only at its first connection of the day and afterwards only the time ("Time updated after reconnect"), so after a change of `device.json` the ESP32 must be restarted; (c) intermittent HX711 sensor faults with loose breadboard contacts of the load cell wires; (d) GPIO 33/32 for the HX711 (see (1) above): deviation documented in `code/esp32/components/weight/README.md`.
- Hardware test of the current `main` (2026-12-09, gateway built from `0888fff` on the Pi as a non-root user, ESP32 flashed from the same tree): reminder, taken, wrong amount, unscheduled removal, missed last dose, day end with the Pi, LED hold in deep sleep and wake-up only on EN passed. Known issues K1-K8 (not fixed), e.g. K1: the gateway does not reconnect after the day end (restart it before pressing EN), K5: noise of 50-100 mg in the range of the tolerance; see `docs/hardware-test-plan.md`, "Known issues (hardware test 2026-12-09)".

### 28. Loopback integration test — done
Prompt (original, unchanged):

```text
Verification and release - Loopback integration test. Add a host test connecting the gateway startup transfer and message handling to the ESP32 logic over an in-memory transport (handshake, startup, results, heartbeats, day end, reconnect). Use the real secure-channel backends.
```

- Done (2026-12-08): `code/raspberry-pi/test/loopback_test.c` (`loopback_tests`,
  needs mbedTLS 3.6 like the interop test, also run by
  `code/tests/run_host_checks.sh`). Real secure-channel backends on both
  sides and the pure modules of gateway and ESP32; only BlueZ, NimBLE and
  the radio are replaced by an in-memory link, the glue of `bluez_central.c`,
  `main.c`, `app_ble.c`, `dose_task.c` and `day_end_sequence.c` is repeated
  in the test. Covered: handshake, STARTUP, filling check, heartbeats,
  results with warnings, connection loss with "not reachable" warning,
  buffered results, reconnect, replay of an old frame, day end, missed last
  dose, wrong PSK. Gaps (documented in `code/raspberry-pi/test/README.md`):
  BLE fragmentation/GATT/MTU, and the day end after the wait for the reports
  (LED hold, deep sleep) need the hardware.

### 29. Interop CI script — done
Prompt (original, unchanged):

```text
Verification and release Interop CI script. Add a script and CMake target for the ESP32 (mbedTLS) ↔ Pi (OpenSSL) interop check, plus a Linux CI job for host tests, WSL-style strict builds, and misra_c_screening.
```

- Note: the interop ctest `secure_channel_interop_test` exists; the script and CI job are missing.
- Done (2026-12-08): `code/tests/run_host_checks.sh` (strict build with
  `-Werror` in `code/raspberry-pi/build-host-checks`, interop check, which
  fails if mbedTLS 3.6 is missing, loopback test of task 28, all host tests,
  `misra_c_screening`, `misra_deviation_list`), CMake target `host_checks`,
  workflow `.github/workflows/host-checks.yml` ("Host tests and checks", push
  and pull request to `main`, Ubuntu 26.04 container, MISRA report as
  artifact; `security-scan.yml` unchanged). Run locally in WSL and as root in
  an `ubuntu:26.04` container: all passed. The root-only owner tests of task
  22 are skipped where `chown()` is not permitted. The ESP32 firmware is not
  built by the workflow (ESP-IDF).

### 30. Traceability matrix — done
Prompt (original, unchanged):

```text
Verification and release Traceability matrix. Generate docs/traceability.md mapping each Design Document requirement (1.1–6.2) to code and tests, flagging gaps.
```

- Done (2026-12-08): `docs/traceability.md` maps Requirements 1.1-6.2 to
  files/functions, host tests, the end-to-end test of task 27 and open
  hardware tests, with a table of the documented deviations, the values
  fixed by the group and the gaps (schedule only at the first connection,
  "unexpected increase", comparison basis of the tolerance, no host test of
  the BLE address filter, fragmentation/MTU, open hardware tests). Built
  from the `Requirement N.M` references in the code and checked by hand.

### 31. Hardware test plan — done
Prompt (original, unchanged):

```text
Verification and release Hardware test plan. Write a hardware-in-the-loop checklist (BLE MTU, handshake, heartbeats, jamming, power loss, deep-sleep LED hold, calibration, filling check, intake-window scenarios) with pass/fail criteria.
```

- Done (2026-12-08): `docs/hardware-test-plan.md` with set-up, general
  fail rules and 34 items in five groups (BLE link and secure channel, power
  and day end, sensor and calibration, filling check and intake scenarios,
  gateway/time/Telegram), each with steps, pass criteria, requirements and
  status. Passed in the end-to-end test of 2026-12-07: A4, A6, C2, C5, D1,
  D2, E1 and parts of A1, A2, A7, D3, D4; the rest is open (summary at the
  end of the plan).

### 32. Crypto review package — done
Prompt (original, unchanged):

```text
Verification and release Crypto review package. Prepare the independent review package for SECURE_CHANNEL.md and both backends (threat mapping, test vectors, known limitations).
```

- Done (2026-12-08): `docs/crypto-review.md` with scope, protocol summary,
  mapping to the STRIDE threats S1-S3, T1, T2, I1, I2, T6, D1, E1
  (`docs/security/stride.tex` unchanged, references correct), existing tests
  as evidence (no fixed known-answer vectors yet; a deterministic vector
  test is recommended), twelve known limitations checked in the code and a
  reviewer checklist. Findings for the team: forward secrecy holds, but the
  ephemeral private keys are erased only at the end of the connection; the
  two nonce prefixes are not checked for equality (probability 2^-32); the
  Pi has no explicit public-key check; no flash encryption for the PSK. The
  review itself is still open.

## Open decisions

- Comparison basis of the tolerance: target value W_after (current
  implementation) or change since the last stable measurement (task 1). The
  value itself is decided: 50 mg.
- Whether the ESP32 receives the tablet weight for the blue rule, or the fixed
  100 mg stays (task 14).
- Own protocol status for "unexpected increase" (weight above W_after before
  the first intake window, task 21). Until then it is reported as "wrong
  amount" for intake 0 (transition, see
  `code/esp32/components/dose_monitor/README.md`). An own status changes
  `code/protocol/SECURE_CHANNEL.md`, `report_message.c` and the Pi dispatcher
  and must be agreed by the team.
- Contradiction in `code/protocol/SECURE_CHANNEL.md` on the MTU and fragment
  size (task 18): the GATT section requires ATT MTU 191 or greater and a
  disconnect below 191, the fragmentation section says the sender reduces the
  fragment data to `ATT_MTU - 3 - 8` below 191. Both implementations use fixed
  180-byte fragment data and require MTU 191 (behaviour unchanged); the text
  must be clarified by the team.
- Umlauts in the configuration file (task 24): on x86 hosts json-c strict
  mode rejects unescaped non-ASCII bytes, so `"Präparat"` makes the whole
  configuration invalid, while on the Raspberry Pi (arm64, unsigned `char`)
  it is accepted (platform-dependent, verified 2026-12-09);
  `"Pr\u00e4parat"` works everywhere. Keep strict mode and document it
  (current state) or accept UTF-8 (e.g. without `JSON_TOKENER_STRICT` but
  with `JSON_TOKENER_VALIDATE_UTF8`, which also relaxes other rules).
- After the system runs: walk through the Design Document manually and compare
  with this list, since the list came from an automatic coverage analysis.

## Known issues

- Resolved (branch `fix/misra-screening-ble`, 2026-11-29): the MISRA
  screening skipped `code/esp32/components/ble/ble_secure_transport.c`
  silently. Cause: cppcheck stopped with a syntax error in the NimBLE header
  `os/os_mbuf.h` (`STAILQ_HEAD` from `sys/queue.h` not known), and the
  suppression of all findings in the ESP-IDF headers also hid that critical
  error. Fix in `code/tests/misra/check.cmake`: `FORCE_INCLUDE_FILES`
  (ESP32: toolchain `sys/queue.h` via `--include`, path from the compiler),
  only MISRA findings suppressed in SDK/build headers, and any critical
  cppcheck error (or "There were critical errors" in the checkers report)
  fails the test. The forced header itself is treated like an SDK header
  (only MISRA findings suppressed; corrected in a second commit, the first
  count of 75 required findings contained 29 findings in the toolchain
  `sys/queue.h`). Before: 28 required (file not analysed); with the file:
  46 required.
- Resolved (same branch): the required findings in own ESP32 code from the
  complete screening - Rule 11.8 (`ble_secure_transport.c`: non-const copy of
  the service UUID for the advertising data instead of casting const away),
  Rule 15.7 (final `else` added in `ble_secure_transport.c`,
  `heartbeat_client.c`, `secure_channel_mbedtls.c`), Rules 21.14/21.16
  (`memcmp()`/`memcpy()` with a byte array `PROTOCOL_MAGIC` instead of the
  string literal `"MDP1"` in `secure_channel_mbedtls.c`; interop test with the
  OpenSSL backend passes), Rule 10.1 (GPIO numbers cast to `uint32_t` before
  the shift in `led_status.c` and `weight.c`), Rule 8.4 (prototype of
  `app_main()`). Screening afterwards: 0 critical, 0 mandatory, 32 required,
  31 advisory. The 32 required findings are 31 known ESP-IDF/NimBLE macro
  patterns (listed in `code/esp32/README.md`) and one probable false alarm:
  Rule 7.2 at `UINT64_C(0x00000000FFFFFFFF)` in
  `code/protocol/src/startup_message.c` (cppcheck does not know `UINT64_C`
  from the toolchain `stdint.h` and sees a constant without `U` suffix);
  shared protocol file, not changed.
- Resolved (same branch): the log line "Notifications disabled by the
  central: disconnecting" appeared when a central with notifications enabled
  ended the connection or the link broke, and on the handshake timeout:
  NimBLE reports the end of the subscription with
  `BLE_GAP_SUBSCRIBE_REASON_TERM` before the DISCONNECT event. Such events are
  now ignored; only a central that really switches notifications off is
  disconnected.
- Resolved: sensor fault on every coin removal (task 10, fix hardware-tested
  2026-11-29).
