# Traceability matrix

Maps every requirement of the Design Document (`docs/design/start.pdf`,
Chapter 6, source `docs/design/requirements.tex`) to the implementing code
and to the tests. State: repository on 2026-12-08 (tasks 1-32 done).

Columns:

- **Code**: file and main function(s). Paths are relative to `code/`;
  `pi/` = `raspberry-pi/src/`, `esp/` = `esp32/components/`,
  `esp-main/` = `esp32/main/`, `proto/` = `protocol/src/`.
- **Host tests**: CTest names of the Raspberry Pi CMake project (also run by
  `code/tests/run_host_checks.sh` and the CI workflow "Host tests and
  checks"). `loopback` = `loopback_tests` (task 28), `interop` =
  `secure_channel_interop_tests`.
- **Hardware**: `E2E` = end-to-end test with ESP32, scale and Raspberry Pi
  on 2026-12-05 to 2026-12-07 (task 27, `docs/tasklist.md`); `HIL` = hardware
  test of 2026-12-09 with ESP32 and Raspberry Pi (current `main`, see
  `docs/hardware-test-plan.md`); `HW` = tested on
  the ESP32 board alone (task notes in `docs/tasklist.md`); `open` = still
  to be tested on the hardware (`docs/hardware-test-plan.md`).
- **Notes**: **GAP** = not (fully) implemented or not tested;
  **DEV** = documented deviation from the Design Document; **SPEC** = value
  or interpretation the Design Document leaves open, fixed by the group.

## Section 6.1 - Safety related requirements

### Requirement 1 - consistent, valid time

| Req. | Summary | Code | Host tests | Hardware | Notes |
|---|---|---|---|---|---|
| 1.1 | Pi syncs NTP at start-up and every 60 min | `pi/time_sync/time_sync.c` `time_sync_step()`; `pi/time_sync/ntp_clock.c` `ntp_clock_read_synchronized_time()`; `pi/time_sync/time_service.c` (own thread) | `time_sync_tests`, `time_service_tests` | E2E (time valid) | **DEV**: the gateway does not synchronise itself; chrony with NTS synchronises continuously, and the gateway checks every 60 min (and at start-up) whether the kernel clock is synchronised (`ntp_clock_request_sync()` does nothing; `pi/time_sync/README.md`) |
| 1.2 | 3 failed syncs (30 s apart): alert, stop operation | `time_sync_step()` (`operation_stopped`), `time_service_get_time()`; `pi/main.c` (no STARTUP, no reminders); `pi/gateway/gateway_events.c` `gateway_events_on_time_unavailable()`; `pi/gateway/reminder_tracker.c` | `time_sync_tests`, `time_service_tests`, `gateway_events_tests`, `reminder_tracker_tests`, `alerts_tests` | open | |
| 1.3 | While stopped retry every 5 min, resume when valid | `time_sync_step()` (300 s delay), `time_service.c` | `time_sync_tests`, `time_service_tests` | open | |
| 1.4 | Pi sends current time on each BLE connection | `pi/main.c` connected event, `pi/ble/startup_transfer.c` `ble_send_startup_data_at()`; `esp/startup_session/startup_session.c` `startup_session_on_startup()`; `esp/wall_clock/wall_clock.c` `wall_clock_set_unix_time()` | `startup_transfer_tests`, `startup_session_tests`, `wall_clock_tests`, loopback | E2E (also after ESP32 reset) | **DEV** (flowchart): BLE is started before the time is valid, only STARTUP waits for it (`pi/gateway/README.md`) |
| 1.5 | Schedule with today's intake times and target weights | `pi/schedule/schedule.c` `schedule_build_startup()`; `proto/startup_message.c` `startup_message_encode()`/`decode()` | `schedule_tests`, `startup_transfer_tests`, `startup_session_tests`, loopback | E2E | Names stay on the Pi (task 23). **GAP/known**: the ESP32 takes the schedule only at the first connection of the day; a changed `device.json` needs an ESP32 restart (E2E finding (b)) |
| 1.6 | End of last window: check W_after; red + missed report + Telegram, else LED off | `esp/day_end/day_end.c` `day_end_evaluate()`; `esp/dose_monitor/dose_monitor.c`; `esp-main/day_end_sequence.c`; `pi/ble/message_dispatch.c`; `pi/alerts/alerts.c` `alert_from_result()` | `day_end_tests`, `dose_monitor_tests`, `dosing_tests`, `message_dispatch_tests`, `alerts_tests`, `gateway_events_tests`, loopback (missed last dose) | HW (day end, task 16); HIL (missed last dose: red LED, Telegram warning) |  |
| 1.7 | Report day end, deep sleep, red LED held, wake only on EN | `esp-main/day_end_sequence.c` `day_end_sequence_run()`; `esp/day_end/day_end.c` `day_end_flush_status()`; `esp/led/led_status.c` `led_status_prepare_for_deep_sleep()`; `esp/link_supervisor` (heartbeat stop) | `day_end_tests`, `link_supervisor_tests`, `report_buffer_tests`, loopback (up to the deep sleep) | HW (task 16); HIL (DAY_END reported to the Pi, red LED held in deep sleep, wake only on EN) | LED hold and deep sleep only on the hardware. **DEV**: `gpio_hold_en()` instead of `rtc_gpio_hold_en()` (`esp/led/README.md`); day-end time limit 5 min (`esp/day_end/README.md`) Known issue K1: the gateway does not end its session after DAY_END and does not reconnect after EN; restart the gateway (`docs/hardware-test-plan.md`, "Known issues"). |
| 1.8 | LED colours green/off/red/blue | `esp/dosing/dosing.c` `dosing_evaluate()`; `esp/dose_monitor/dose_monitor.c`; `esp-main/app_led.c`; `esp/led/led_status.c` | `dosing_tests`, `dose_monitor_tests`, loopback | HW (task 14) | **SPEC**: blue = deviation below the lightest tablet (`DOSING_MIN_TABLET_WEIGHT_MILLIGRAMS` 100 mg), the ESP32 gets no tablet weights (open decision, task 14). **DEV**: KY-009 R/G silk-screen swapped (`esp/led/README.md`) |
| 1.9 | Pi reads schedule from configuration file (names, tablet weight, quantities) | `pi/schedule/schedule.c` `schedule_load()`, `schedule_parse()` | `schedule_tests`, loopback | E2E | Write umlauts as escapes (`\u00e4`), which works everywhere; raw umlauts are rejected on x86 hosts and accepted on the Raspberry Pi (arm64), depending on the platform's `char` signedness in json-c (task 24, open decision) |
| 1.10 | Target weight = quantity x tablet weight; missing/invalid file: alert, no schedule | `schedule_parse()` (`schedule_parse_intake_items()`, `schedule_check_intakes()`); `pi/main.c` `main_load_schedule()` (warning "invalid configuration") | `schedule_tests`, `device_config_tests`, `gateway_events_tests`, `alerts_tests` | E2E (configuration loaded) | **DEV**: missing or invalid file with invalid BLE address, PSK or Telegram credentials: gateway stops **without** Telegram warning (no bot token) (`pi/gateway/README.md`). **SPEC**: intake windows overlapping 02:00-03:00 are rejected (task 22) |
| 1.11 | Telegram reminder at each intake time, names and quantities | `pi/gateway/reminder_tracker.c` `reminder_tracker_next_due()`, `schedule_format_reminder()`; `pi/notifications/notifier.c` | `schedule_tests`, `reminder_tracker_tests`, `notifier_tests` | E2E (exactly at the intake time, Austrian local time); HIL (reminder at the intake time) | **DEV** (name only): `schedule_check_due()`, named in Chapter 2, Section 2.1, exists and is tested (`schedule_tests`) but is not used in production; the reminders use `reminder_tracker_next_due()` (`pi/schedule/README.md`) Known issue K6: no reminder for an intake already past at gateway start (`docs/hardware-test-plan.md`, "Known issues"). |

### Requirement 2 - plausible HX711 values only

| Req. | Summary | Code | Host tests | Hardware | Notes |
|---|---|---|---|---|---|
| 2.1 | Faulty if no value within 200 ms | `esp/weight/weight.c` `weight_read()` | `weight_tests` | HW (task 10) | |
| 2.2 | Faulty at 24-bit min/max | `weight_read()` | `weight_tests` | HW | |
| 2.3 | Faulty below -5 g or above 100 g | `weight_in_range()` in `esp/weight_monitor/weight_monitor.c` `weight_monitor_stable_plausible()` (on the stable weight; `weight_read()` does not check the range) | `weight_tests`, `weight_monitor_tests` | HW | **DEV**: checked on the stable weight, not on each sample (`esp/weight/README.md`, "Interpretation of Requirements 2.3 to 2.5") |
| 2.4 | Faulty if > 5 g change outside a window | `esp/weight_monitor/weight_monitor.c` `weight_monitor_process()`; `wall_clock_intake_window_active()` | `weight_monitor_tests`, `wall_clock_tests` | HW (task 10, fix 2026-11-29) | **DEV**: the 5 g check compares the stable weight with the last accepted stable weight (`esp/weight/README.md`, "Interpretation of Requirements 2.3 to 2.5") Known issue K3: test objects above 5 g removed outside a window also give a sensor fault (`docs/hardware-test-plan.md`, "Known issues"). |
| 2.5 | Two more polls; fault only if both faulty | `weight_measure()` (two immediate re-reads after a timeout or limit value); `esp/weight_monitor/weight_monitor.c` `weight_monitor_add_sample()` (implausible stable weight confirmed by the next two stable weights), `WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS` | `weight_tests`, `weight_monitor_tests` | HW | **DEV**: confirmation with the next two stable weights instead of two immediate polls for range and 5 g check (`esp/weight/README.md`); additional rule: no accepted stable weight for 60 s is a sensor fault (group decision, `esp/weight_monitor/README.md`) |
| 2.6 | Sensor fault: suspend evaluation, flash red, report; Pi alerts | `esp/sensor_fault/sensor_fault.c`; `esp-main/weight_task.c`, `app_led.c`; `esp/report_buffer`; `message_dispatch.c`; `alerts.c` | `sensor_fault_tests`, `weight_monitor_tests`, `report_message_tests`, `message_dispatch_tests`, `alerts_tests`, `gateway_events_tests` | E2E (warning on Telegram, buffered faults after reconnect) | Known issue K4: a persisting fault is reported and cleared about every 15 s, each report becomes a Telegram warning (`docs/hardware-test-plan.md`, "Known issues"). |
| 2.7 | Recheck every 10 s, resume on valid values | `sensor_fault_update()`, `sensor_fault_measurement_due()` | `sensor_fault_tests`, `weight_monitor_tests` | HW, E2E (cleared fault logged) | |
| 2.8 | Calibration once, stored in NVS; none at start-up: serial calibration, no evaluation | `esp/persistence/persistence.c` `persistence_calibration_load()`/`save()`; `esp/calibration/calibration.c` `weight_calibrate()`; `esp-main/app_main.c` | `persistence_tests`, `calibration_tests`, `weight_tests` | HW (tasks 8, 9), E2E (new calibration) | **DEV** (flowchart): calibration and PSK are loaded before BLE (`esp32/README.md`) |
| 2.9 | Filling check at start-up within tolerance | `esp/dosing/dosing.c` `dosing_filling_is_correct()`; `dose_monitor_on_weight()` | `dosing_tests`, `dose_monitor_tests`, loopback | HW (task 12), E2E | **SPEC**: tolerance 50 mg absolute (task 1). Known limitation: tight for the prototype mechanics (E2E finding (a)); always the whole day's sum (restart during the day, `esp/dose_monitor/README.md`) |
| 2.10 | Wrong filling: flash red, report, Pi alerts; recheck every 10 s | `dose_monitor.c` (`DOSE_MONITOR_FILLING_RECHECK_MS`); `esp-main/dose_task.c`; `alerts.c` | `dose_monitor_tests`, `message_dispatch_tests`, `alerts_tests`, `gateway_events_tests`, loopback | E2E (empty tray: warning) | |
| 2.11 | Table of expected weights (1 h windows, W_before/W_after) | `dosing_table_create()`; `dose_monitor_set_schedule()`; `wall_clock_current_row()` | `dosing_tests`, `dose_monitor_tests`, `startup_session_tests`, `wall_clock_tests`, loopback | HW (task 13) | **DEV** (names only): `dosing_table_create()` / `dosing_evaluate()` instead of `table_create()` / `dose_evaluate()` (`esp/dosing/README.md`) |
| 2.12 | Compare with W_after first (green, also outside windows) | `dosing_evaluate()` | `dosing_tests`, `dose_monitor_tests`, loopback | HW (task 14) | Open decision: target value W_after or change since the last stable weight (task 1) Known issue K5: prototype noise 50-100 mg, the range of the 50 mg tolerance (`docs/hardware-test-plan.md`, "Known issues"). |
| 2.13 | Not yet taken / wrong amount / missed / unscheduled removal; report each new result once; Pi warns | `dosing_evaluate()`; `dose_monitor_on_weight()`; `esp/report_buffer/report_buffer.c`; `message_dispatch.c`; `alerts.c` | `dosing_tests`, `dose_monitor_tests`, `report_buffer_tests`, `message_dispatch_tests`, `alerts_tests`, `gateway_events_tests`, loopback | E2E (removal rated "wrong amount", chain passed); HIL (taken: green, no message; wrong amount: red + warning; unscheduled removal: red + warning) | **GAP/open decision**: "unexpected increase" before the first window is reported as "wrong amount" for intake 0 (no own status) |

### Requirement 3 - Bluetooth connection

| Req. | Summary | Code | Host tests | Hardware | Notes |
|---|---|---|---|---|---|
| 3.1 | Three connection attempts 5 s apart at start-up | `esp/startup_session/startup_session.c` `startup_session_tick()`; `esp/ble/ble_secure_transport.c` | `startup_session_tests`, loopback | HW (task 18), E2E | **DEV/interpretation**: the ESP32 is a peripheral; one attempt = one 5 s advertising window (`esp/startup_session/README.md`) |
| 3.2 | Loss after 2 min without ack or stack disconnect: autonomous mode, buffer, reconnect every 5 s, resend, take time | `esp/link_supervisor/link_supervisor.c`; `esp/ble/heartbeat_client.c`; `report_buffer.c`; `startup_session_on_startup()` (time only); `pi/ble/heartbeat_monitor.c` (reconnect) | `link_supervisor_tests`, `heartbeat_client_tests`, `report_buffer_tests`, `startup_session_tests`, loopback | E2E (ESP32 reset, reconnect, buffered faults) | Reconnect is done by the Pi (central); one BLE thread for BLE and heartbeat (**DEV** Table 2, `esp/link_supervisor/README.md`) |
| 3.3 | No connection at start-up: no evaluation, flash red, keep trying | `startup_session_tick()` (`show_no_schedule`); `dose_monitor` (no schedule); `app_led.c` | `startup_session_tests`, `dose_monitor_tests`, `wall_clock_tests`, loopback (wrong PSK) | HW (task 18, without Pi) | |
| 3.4 | Heartbeat every 30 s, Pi acknowledges | `heartbeat_client_tick()`; `link_supervisor_tick()`; `pi/ble/bluez_central.c` `ble_dispatch_message()`, `heartbeat_monitor_on_heartbeat()` | `heartbeat_client_tests`, `link_supervisor_tests`, `heartbeat_monitor_tests`, `secure_channel_tests`, interop, loopback | E2E (every 30 s, stable) | |
| 3.5 | No heartbeat for 2 min: Pi alert, keep reconnecting; no monitoring after day end | `pi/ble/heartbeat_monitor.c` `heartbeat_monitor_tick()`, `heartbeat_monitor_on_day_end()`; `gateway_events.c` | `heartbeat_monitor_tests`, `gateway_events_tests`, `alerts_tests`, loopback | E2E ("not reachable" after 2 min); HIL (DAY_END stops the monitoring) | Known issue K1: after DAY_END a lost link is no longer detected, because the session ends only on the heartbeat timeout (`docs/hardware-test-plan.md`, "Known issues"). |

## Section 6.2 - Security related requirements

| Req. | Summary | Code | Host tests | Hardware | Notes |
|---|---|---|---|---|---|
| 4.1 | ECDHE key exchange on each connection, new session key | `pi/secure_channel/secure_channel.c` (OpenSSL); `esp/ble/secure_channel_mbedtls.c` (mbedTLS) | `secure_channel_tests`, interop, loopback (new keys after reconnect) | E2E | **DEV**: OpenSSL instead of mbedTLS on the Pi (`README.md`, `pi/secure_channel/README.md`) |
| 4.2 | AES-GCM for all messages; invalid tag discarded | `secure_channel_seal()`/`open()` in both backends | `secure_channel_tests`, interop (tag tampering both ways), loopback | E2E | A failed `open()` ends the session (fail closed) |
| 4.3 | Sequence numbers, replay discarded | both backends (`receive_sequence`); report sequence in `message_dispatch.c` / `report_buffer.c` | `secure_channel_tests`, interop (replay), `message_dispatch_tests`, `report_buffer_tests`, loopback (old-session frame) | open (hardware replay) | |
| 4.4 | No health data in logs | `pi/logging/logging.c` (filter: no digits, `%`); `esp/app_log/app_log_entry.c` | `logging_tests`, `app_log_tests` | HW (task 5: own messages without digits) | Secrets never passed to the logger (checked in task 22) Known issue K7: log lines carry no details; their meaning is listed in `docs/GETTING_STARTED.md`, section 9. |
| 4.5 | Telegram only via HTTPS, minimal content | `pi/notifications/telegram.c` (`CURLOPT_PROTOCOLS_STR "https"`, certificate check); `alerts.c` texts; `schedule_format_reminder()` | `telegram_tests`, `alerts_tests`, `schedule_tests`, `notifier_tests` | E2E (own bot) | |
| 4.6 | Configuration file mode 600 | `schedule_load()`; `pi/config/device_config.c` `device_config_load()` | `schedule_tests`, `device_config_tests` | E2E; HIL (non-root user in group `bluetooth`, mode 600) | **DEV**: owner must be the gateway user and group/other permissions must be zero; mode 600 and stricter modes such as 400 are accepted, the owner bits are not checked (`pi/config/README.md`, `pi/schedule/README.md`). Owner check tested only as root (CI container) |
| 4.7 | Common 256-bit PSK stored once (ESP32 NVS via serial, Pi file) | `esp/psk_commissioning/psk_commissioning.c` `psk_commission()`; `persistence_psk_save()`/`load()`; `device_config_parse()` | `psk_commissioning_tests`, `persistence_tests`, `device_config_tests`, interop (PSK mismatch), loopback (wrong PSK) | HW (task 17), E2E (new PSK) | See `docs/crypto-review.md` for the PSK handling |
| 4.8 | Pi connects only to the configured address; ESP32 one connection | `bluez_central.c` (`ble_find_device()` exact address); `device_config.c`; `ble_secure_transport.c` (single connection) | `device_config_tests` | E2E (connects to the configured ESP32) | **GAP**: no host test of the address filter (BlueZ); second-central rejection not yet tested on hardware |
| 4.9 | Session key from ECDHE secret and PSK; first message not authenticated: terminate | both backends (HKDF with PSK, client finish) | `secure_channel_tests`, interop, loopback | E2E | |
| 4.10 | Verify Telegram server certificate; before NTP use last saved time | `telegram.c` `telegram_set_certificate_time()`; `time_sync_load_last_valid_time()`/`save()`; `time_service_get_certificate_time()` | `telegram_tests`, `time_sync_tests`, `time_service_tests` | E2E (HTTPS works) | Certificate check against the real Telegram API only in E2E |

## Section 6.3 - Requirements with no influence on safety and security

| Req. | Summary | Code | Host tests | Hardware | Notes |
|---|---|---|---|---|---|
| 5.1 | ESP32 logs via serial with ESP-IDF logging; Pi on the terminal; not stored | `esp/app_log/app_log_esp32.c`; `pi/logging/logging.c` | `logging_tests` (terminal output) | HW (task 5), E2E | ESP32 output path only on the hardware |
| 5.2 | Timestamp, module, level in every message | `logging.c`, `app_log_entry.c` | `logging_tests`, `app_log_tests` | HW | |
| 5.3 | Start-up message with software version | `log_init()`; `app_log_init()` | `logging_tests`, `app_log_tests` | HW ("Firmware started, version 0.1.0") | |
| 5.4 | Logging in lowest-priority thread, never blocks, continues without logging | `logging.c` (`SCHED_IDLE` thread, queue); `app_log_esp32.c` (priority 2) | `logging_tests` | HW; open: board check of the flush before deep sleep/restart | `app_log_flush()` is implemented and called before deep sleep (`esp-main/day_end_sequence.c`) and before the restarts after calibration and PSK commissioning (`esp-main/app_main.c`); only the check on the board is open (task 5) |
| 6.1 | C according to MISRA C | all production code; `code/tests/misra/check.cmake` | `misra_c_screening`, `misra_deviation_list` | - | Screening is a subset (cppcheck addon). Open findings and deviations: `docs/misra-deviations.md`; Rule 21.3 (`calloc`/`free`) in `bluez_central.c` is recorded there as a Required deviation (approved by the group 2026-12-09) |
| 6.2 | Source and Design Document in the shared Git repository | repository, `docs/design/` | - | - | Fulfilled by the repository itself |

## Deviations and gaps at a glance

Documented deviations from the Design Document (the Design Document is
final; each is recorded where named):

| Deviation | Where documented |
|---|---|
| OpenSSL instead of mbedTLS on the Raspberry Pi (Chapter 2, Section 2.2) | `README.md`, `pi/secure_channel/secure_channel.c` header |
| HX711 on GPIO 33 (DT) / GPIO 32 (SCK) instead of GPIO 19/18 (Table 4, Figure 3) | `code/esp32/components/weight/README.md` |
| KY-009 R/G silk-screen swapped, series resistors | `code/esp32/components/led/README.md` |
| `gpio_hold_en()` instead of `rtc_gpio_hold_en()` for the LED in deep sleep | `code/esp32/components/led/README.md` |
| Missing/invalid device part of the configuration: no Telegram warning (Req. 1.10) | `code/raspberry-pi/src/gateway/README.md`, `main.c` header |
| BLE started before the time is valid (Pi flowchart) | `code/raspberry-pi/src/gateway/README.md` |
| Calibration/PSK loaded before BLE (ESP32 flowchart) | `code/esp32/README.md` |
| BLE and heartbeat in one thread; NimBLE host priority fixed (Table 2) | `code/esp32/components/link_supervisor/README.md`, `code/esp32/components/ble/README.md` |
| Function names `dosing_table_create()` / `dosing_evaluate()` | `code/esp32/components/dosing/README.md` |
| Three attempts = three advertising windows (Req. 3.1) | `code/esp32/components/startup_session/README.md` |
| Schedule loaded before the time is valid (Pi flowchart) | `code/raspberry-pi/src/gateway/README.md` |
| NTP: chrony synchronises, the gateway checks the kernel clock state (Req. 1.1) | `code/raspberry-pi/src/time_sync/README.md` |
| Plausibility (range, 5 g) on the stable weight, confirmed by the next two stable weights (Req. 2.3-2.5) | `code/esp32/components/weight/README.md` |
| No stable weight for 60 s = sensor fault (Req. 2.5, Hazard 2) | `code/esp32/components/weight_monitor/README.md` |
| Day end waits for valid values during a sensor fault (Req. 1.6/1.7) | `code/esp32/components/day_end/README.md` |
| Configuration file: no group/other permissions, 0600 or stricter accepted (Req. 4.6) | `code/raspberry-pi/src/config/README.md`, `code/raspberry-pi/src/schedule/README.md` |
| `schedule_check_due()` not used; reminders via `reminder_tracker_next_due()` (Chapter 2, Section 2.1) | `code/raspberry-pi/src/schedule/README.md` |
| Function names `led_status_set()` / `led_status_self_test()` instead of `led_set_status()` / `led_self_test()` | `code/esp32/components/led/README.md` |
| `bt_send()` / `bt_receive()`: send functions and `on_message` callbacks of the BLE modules | `code/esp32/components/ble/README.md`, `code/raspberry-pi/src/ble/README.md` |
| Function name `telegram_send_message()` instead of `telegram_send()` | `code/raspberry-pi/src/notifications/README.md` |
| `weight_check_filling()` implemented as `dosing_filling_is_correct()` in the dosing component | `code/esp32/components/dosing/README.md`, `code/esp32/components/weight/README.md` |
| `mbedtls_ecdh_compute_shared()` instead of `mbedtls_ecdh_calc_secret()` (Chapter 2, Section 2.2) | `code/esp32/components/ble/README.md` |

Not a deviation: there is no web interface. The Design Document does not
describe one; it was decided to be out of scope.

Specifications of values the Design Document leaves open: tolerance 50 mg
(task 1), lightest tablet 100 mg for the blue rule (task 14), no intake
window over 02:00-03:00 (task 22), STARTUP timeout 10 s (task 18), day-end
report wait 5 min (task 16).

Gaps (not implemented, not tested, or open decision):

- Requirement 1.5: schedule taken only at the first connection of the day
  (E2E finding (b)).
- Requirement 2.13: no own status for "unexpected increase" (open decision).
- Requirement 2.12: comparison basis of the tolerance (open decision).
- Requirement 4.8: address filter and single connection without host test;
  second central not yet tested on the hardware.
- Power loss, jamming, BLE MTU: hardware tests open
  (`docs/hardware-test-plan.md`). Requirements 1.6/1.7 with the Raspberry
  Pi and the deep-sleep LED hold passed on 2026-12-09.
- Known issues of the hardware test of 2026-12-09 (K1-K8, not fixed):
  no reconnect after the day end (K1, Requirements 1.7/3.5), one failed
  schedule transfer (K2), sensor fault with test objects above 5 g (K3),
  repeated Telegram warnings (K4), noise in the range of the tolerance (K5),
  no reminder for an intake already past at start-up (K6); see
  `docs/hardware-test-plan.md`, "Known issues (hardware test 2026-12-09)".
- Requirement 6.1: open MISRA findings (`docs/misra-deviations.md`); the
  Required deviation records (Rules 21.3, 21.5, 21.10) were approved by the
  group on 2026-12-09.
- BLE fragmentation and MTU handling: not covered by any host test (the
  loopback test carries whole messages).
