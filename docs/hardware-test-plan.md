# Hardware test plan (hardware in the loop)

Checklist for the tests that need the real system: ESP32 with HX711, 100 g
load cell and KY-009 LED, Raspberry Pi 4B with the gateway, and a Telegram
test bot. Everything that runs on the host is covered by
`code/tests/run_host_checks.sh` (see `docs/traceability.md`); this plan
covers what the host tests cannot: radio, timing on the boards, power,
LED, the sensor and the real Telegram API.

Requirement numbers refer to the Design Document, Chapter 6.

## Status legend

- **Passed (E2E 2026-12-07)**: passed in the end-to-end test of task 27
  (2026-12-05 to 2026-12-07, ESP32 firmware of `task/27-gateway-main`,
  Raspberry Pi 4 with Ubuntu 26.04.1, own Telegram bot; see
  `docs/tasklist.md`, task 27).
- **Passed (HW 2026-12-09)**: passed in the hardware test of 2026-12-09
  (gateway built from commit `0888fff` on the Raspberry Pi, ESP32 flashed
  from the same tree, gateway run as a non-root user). Findings of this test:
  see "Known issues (hardware test 2026-12-09)" below.
- **Passed (ESP32 only, date)**: passed on the ESP32 without the Raspberry
  Pi (task notes in `docs/tasklist.md`).
- **Partly**: part of the criteria passed; the rest is listed.
- **Open**: not yet tested on the hardware.

## Set-up and general rules

1. ESP32 flashed with the current firmware, calibrated (task 9) and
   commissioned with the PSK (task 17); the same PSK and the ESP32 address
   in the Raspberry Pi `device.json` (mode 600).
2. Gateway started as `medication_dispenser_gateway device.json last_time`
   after `time-sync.target`; `idf.py monitor` on the ESP32 serial port.
3. Use a test schedule whose intake times lie a few minutes in the future
   (Austrian local time, no window over 02:00-03:00) and coins or test
   tablets of known weight. Never use real medication names in the test
   bot.
4. Record for every item: date, firmware commit, result (pass/fail),
   observed log lines (without health data) and, on failure, the finding.
5. A test **fails** if the stated criterion is not met, if either device
   restarts unexpectedly, or if a log line contains health data (weights,
   doses, times, names; Requirement 4.4).

## Checklist

### A. Bluetooth link and secure channel

| ID | Test | Steps | Pass criteria | Req. | Status |
|---|---|---|---|---|---|
| A1 | ATT MTU | Connect the gateway; read the negotiated MTU in the BlueZ/ESP32 logs (or with `btmon`). Then connect with a central that offers a smaller MTU (e.g. nRF Connect on Android with MTU 23). | MTU >= 191 with the gateway; with MTU < 191 the ESP32 disconnects before the handshake (`SECURE_CHANNEL.md`, GATT section). | 3.1, 4.2 | **Partly**: connection with MTU >= 191 works (E2E 2026-12-07, messages of 180-byte fragments delivered); the small-MTU disconnect is open (iOS has no MTU setting, task 18). Note the open MTU contradiction in `SECURE_CHANNEL.md` (`docs/tasklist.md`, open decisions). |
| A2 | Handshake and authentication | Start the gateway with the right PSK; then with one changed PSK byte in `device.json`. | Right PSK: "Authenticated connection to the dispenser" on the Pi and "Secure connection established" on the ESP32 within 15 s. Wrong PSK: no authenticated connection, ESP32 closes after the handshake timeout (15 s), no STARTUP accepted, red LED flashing after 15 s without schedule. | 4.1, 4.7, 4.9, 3.3 | **Partly**: right PSK passed (E2E 2026-12-07); wrong PSK open. |
| A3 | Only the configured ESP32 / one connection | While the gateway is connected, try to connect a second central (phone); start the gateway with a different `ble_address`. | Second central is refused while the gateway is connected; with a different address the gateway never connects to this ESP32. | 4.8 | **Open** |
| A4 | Heartbeat | Let the connected system run for at least 10 min; watch the logs. | ESP32 sends a heartbeat every 30 s (+-2 s), each acknowledged; no "not reachable" warning; no disconnect. | 3.4 | **Passed (E2E 2026-12-07)** (heartbeat every 30 s, connection stable) |
| A5 | Heartbeat loss detected by the ESP32 | Block the acknowledgements: stop the gateway process with `SIGSTOP` for 2.5 min, then `SIGCONT`. | After 2 min without acknowledgement the ESP32 disconnects and logs the autonomous mode; LED evaluation continues; after `SIGCONT` the gateway reconnects and receives the buffered reports. | 3.2 | **Open** |
| A6 | Reconnect after ESP32 reset | Press EN on the ESP32 while connected. | Gateway: "dispenser not reachable" on Telegram after 2 min without heartbeat (exactly once), reconnect attempts every 5 s, automatic reconnect, schedule and time sent again. | 3.2, 3.5, 1.4 | **Passed (E2E 2026-12-07)** |
| A7 | Reconnect after radio loss | Move the ESP32 out of range (or shield it) for 3 min during the day, with one intake event in that time, then back. | ESP32 in autonomous mode, result buffered; Pi warns once after 2 min; after the reconnect only the time is taken ("Time updated after reconnect") and the buffered result arrives once (no duplicate warning). | 3.2, 3.5, 4.3 | **Partly**: buffered FAULT reports delivered after a reconnect (E2E 2026-12-07); radio loss with a buffered RESULT open. |
| A8 | Jamming / interference | Operate a 2.4 GHz jammer substitute that is legal in the lab (e.g. heavy Wi-Fi traffic on the same channel, a microwave oven nearby, or shielding) for 1 min and for 5 min. | No crash; short interference: connection kept or restored within 5 s retries; long interference: Pi warns "not reachable" once after 2 min, ESP32 evaluates autonomously; after the end of the interference reconnect and delivery of buffered reports. No message accepted that failed authentication. | 3.2, 3.5, 4.2 | **Open** |
| A9 | Replay on the air | Record a protected write with a BLE sniffer (or nRF Connect) and send it again after the original. | The ESP32 discards it (sequence number) and closes the session; no second STARTUP takes effect. | 4.3 | **Open** |

### B. Power and day end

| ID | Test | Steps | Pass criteria | Req. | Status |
|---|---|---|---|---|---|
| B1 | Power loss of the ESP32 | Disconnect the ESP32 supply during the day for 30 s, reconnect. | ESP32 starts again with calibration and PSK from NVS (no dialog), needs a new STARTUP (red flashing until it arrives), the filling check runs again (system limit: whole day's sum, `code/esp32/components/dose_monitor/README.md`); Pi warns "not reachable" once. | 2.8, 3.3, 3.5 | **Open** (EN reset passed, see A6) |
| B2 | Power loss of the Raspberry Pi | Unplug the Pi for 5 min, plug in again. | ESP32 continues autonomously (LED evaluation), buffers results; after the boot the gateway uses the last valid time for the certificate check until NTP is synchronised, reconnects, receives the buffered results. | 3.2, 4.10 | **Open** |
| B3 | Clean shutdown of the gateway | `systemctl stop` / `SIGTERM`. | "Gateway stopped", last valid time file updated (decimal number and newline). | 4.10 | **Open** on the Pi (smoke-tested on the host, task 27) |
| B4 | Day end, all doses taken | Schedule with the last window ending in a few minutes; all doses taken. | At the end of the last window: LED off, DAY_END sent, Pi stops heartbeat monitoring (no "not reachable" warning afterwards), BLE closed, ESP32 in deep sleep (no measurements, no advertising). | 1.6, 1.7, 3.5 | **Passed (HW 2026-12-09)**: DAY_END reported to the gateway, ESP32 in deep sleep; the gateway does not end its BLE session afterwards (K1) |
| B5 | Day end, missed dose, LED hold | As B4, but the last dose not taken. | Red LED on before and during deep sleep (hold), MISSED report and "missed dose" warning on Telegram, then DAY_END; the LED stays red until EN is pressed. | 1.6, 1.7 | **Passed (HW 2026-12-09)**: missed last dose: red LED, Telegram "dose not taken" warning, red LED held during deep sleep |
| B6 | Wake only on EN | After B4/B5 wait 10 min, touch the scale, then press EN. | No wake-up by time or weight; EN restarts the ESP32 (start-up message, new STARTUP from the Pi). | 1.7 | **Passed (HW 2026-12-09)** for the ESP32: wake-up only with EN, LED self-test runs; a new STARTUP from the Pi comes only after a gateway restart (K1) |
| B7 | Log flush before deep sleep and restart | Watch the serial log at the day end and after a recalibration. | The last log lines ("Entering deep sleep ...") are printed before the deep sleep / restart. | 5.4 | **Open** (task 5 note) |

### C. Sensor and calibration

| ID | Test | Steps | Pass criteria | Req. | Status |
|---|---|---|---|---|---|
| C1 | Calibration | Erase calibration (`ERASE`), restart, run the serial dialog with a reference weight, cross-check with two other known weights. | Dialog starts without calibration, no evaluation before; factor saved and loaded after restart; cross-check within +-20 mg. | 2.8 | **Passed (ESP32 only, 2026-11-22/23)**; recalibrated for the E2E test 2026-12-07; recalibration procedure (erase-flash, flash, calibration dialog with the empty cup as tare and 2 x 1-euro coin = 15 g as reference, factor 17660.867 counts/g, PSK dialog) passed (HW 2026-12-09) |
| C2 | Sensor fault and recovery | Disconnect HX711 DT while running; reconnect after 30 s. | Red LED flashes, no evaluation, FAULT "sensor fault" warning on Telegram; recheck every 10 s; after reconnecting LED back, FAULT cleared (only logged on the Pi). | 2.1, 2.5, 2.6, 2.7 | **Passed (E2E 2026-12-07)** (warning on Telegram, cleared fault logged; ESP32-only test 2026-11-23) |
| C3 | Implausible change outside a window | Put a 2-euro coin (8.5 g) on the scale outside an intake window. | Sensor fault (change > 5 g), recovery after 10 s; a 1-cent coin (2.3 g) does not cause a fault. | 2.4 | **Passed (ESP32 only, 2026-11-29)** |
| C4 | Range limits | Load above 100 g (careful, within the load cell's overload limit). | Sensor fault, no evaluation; recovery after unloading. | 2.3 | **Open** |
| C5 | Fault without connection | Cause C2 while the BLE link is down. | Faults buffered and delivered after the reconnect. | 2.6, 3.2 | **Passed (E2E 2026-12-07)** |

### D. Filling check and intake scenarios

Use a schedule with two intakes a few minutes apart and test tablets or
coins whose weight differs clearly from the tolerance (50 mg). Note the
known limitation (E2E finding (a)): with the prototype mechanics 50 mg is
very tight; use a firm mounting and a heavy calibration reference before
judging D3-D7.

| ID | Test | Steps | Pass criteria | Req. | Status |
|---|---|---|---|---|---|
| D1 | Filling check, wrong | Start with an empty or wrong container. | Red LED flashing, one "nicht die richtige Tagesmenge" warning, recheck every 10 s, connection kept. | 2.9, 2.10 | **Passed (E2E 2026-12-07)** |
| D2 | Filling check, correct | Place the correct daily amount. | "Filling correct: table registered, evaluation started"; LED green before the first window; FAULT cleared. | 2.9, 2.11 | **Passed (E2E 2026-12-07)** |
| D3 | Reminder and dose taken | Wait for the first intake time; remove exactly the dose within the window. | Telegram reminder exactly at the intake time (Austrian local time) with names and quantities only; LED off in the window until taken, then green; RESULT "taken", no warning. | 1.8, 1.11, 2.12, 2.13, 4.5 | **Passed (HW 2026-12-09)**: reminder at the intake time with name and quantity, LED off in the window, all items removed: green LED, no Telegram message |
| D4 | Wrong amount | Remove one tablet too many (and, separately, a weight below one tablet) within the window. | Red (blue for the small deviation) LED, RESULT "wrong amount", warning on Telegram; LED back to green when corrected. | 1.8, 2.13 | **Passed (HW 2026-12-09)** for red: one of two items removed in the window: red LED and Telegram warning; blue (small deviation) with the Pi not recorded |
| D5 | Missed dose | Do not take the dose until the window has ended. | Red LED after the window, RESULT "missed", warning; taking the dose later turns the LED green. | 1.8, 2.12, 2.13 | **Passed (HW 2026-12-09)** for the last intake: red LED and Telegram "dose not taken" warning; taking the dose later not recorded |
| D6 | Unscheduled removal | Remove a tablet between two windows. | Red LED, RESULT "unscheduled removal" (intake index 0xFF), warning; back to green when put back. | 1.8, 2.13 | **Passed (HW 2026-12-09)**: red LED and Telegram warning; with test objects above 5 g also a sensor fault (K3) |
| D7 | Unexpected increase | Add a tablet before the first window. | Red LED, reported as "wrong amount" for intake 0 (transition until the open decision on an own status). | 2.13 | **Open** |
| D8 | Time switch rule | Configure an intake at 02:00 or 01:30. | Gateway rejects the schedule ("invalid configuration" warning), nothing sent to the ESP32. | 1.10 | **Open** on the Pi (host-tested, task 22) |

### E. Gateway, time and Telegram

| ID | Test | Steps | Pass criteria | Req. | Status |
|---|---|---|---|---|---|
| E1 | Configuration loaded | Start with a valid `device.json` (mode 600). | Schedule loaded, BLE started. | 1.9, 4.6 | **Passed (E2E 2026-12-07)** |
| E2 | Invalid configuration | Mode 644; then a broken schedule part. | Mode 644: gateway does not start. Broken schedule: "invalid configuration" warning, no BLE, no schedule sent. | 1.10, 4.6 | **Open** on the Pi (host-tested) |
| E3 | No valid time | Block NTP (firewall) and restart chrony. | After three failed attempts 30 s apart: "no valid time" warning, no STARTUP, no reminders; retry every 5 min; resume when NTP is reachable. | 1.1-1.3 | **Open** (time valid passed, E2E 2026-12-07) |
| E4 | Telegram outage | Block `api.telegram.org` for 10 min while a warning is due. | Warning queued and repeated (10 s doubling up to 5 min) until delivered; no other thread blocked. | 4.5, Threat D3 | **Open** |
| E5 | Certificate check before NTP | Boot the Pi without network time but with a valid last-time file. | HTTPS works with the saved time; with a forged far-future last time the certificate check fails. | 4.10 | **Open** |

### Further checks on 2026-12-09

- Gateway as a non-root user (user in group `bluetooth`, `device.json`
  owned by that user, mode 600): authenticated connection, schedule sent.
  Passed.
- Code changes of task 3 (`telegram.c`, `time_sync.c`, `bluez_central.c`)
  on the device: BLE connection, Telegram messages and time work. Passed.
- `curl -V` on the Pi lists no ECH feature; `dmesg` shows the Bluetooth
  controller attached via HCI UART (H4).
- After pulling, run `ctest` once on the Pi as well: the raw-UTF-8 check
  of `schedule_tests` failed on arm64 and is fixed in the test (K8).

## Known issues (hardware test 2026-12-09)

Not fixed. Workarounds are given for the next group.

- **K1. No reconnect after the day end.** When the ESP32 wakes up again
  with EN after a day end, the gateway does not reconnect; it stays in the
  old session and logs no "Dispenser disconnected". Cause (checked in
  `code/raspberry-pi/src/ble/bluez_central.c`): the loop in
  `ble_run_connected_session()` ends only on `fatal_error`, stop, or the
  handshake/fragment timeouts. A lost link is detected only through the
  heartbeat timeout (`heartbeat_monitor_tick()` calls
  `ble_reconnect_requested()`, which sets `fatal_error`), and
  `heartbeat_monitor_on_day_end()` in `heartbeat_monitor.c` sets
  `monitoring = false`, so after DAY_END the tick returns early and the
  session never ends. The D-Bus filter `ble_dbus_filter()` handles only
  `PropertiesChanged` of the characteristic `Value`; the `Connected`
  property of `org.bluez.Device1` is not watched. Workaround: restart the
  gateway after a day end (and after every change of `device.json`), then
  press EN. Possible fix: end the session on DAY_END, or watch
  `org.bluez.Device1` `Connected` via `PropertiesChanged`. Not covered by
  the host tests; the logic is unchanged since task 27 (the task 3 change
  in `bluez_central.c` only replaced string copies).
- **K2. "Schedule and time could not be sent" once.** After the ESP32 had
  waited about two minutes for a schedule, the gateway logged this right
  after "Authenticated connection to the dispenser". Cause not confirmed.
  Workaround: start the gateway first, then press EN.
- **K3. Test objects above 5 g cause a sensor fault outside a window.** A
  stable change of more than 5 g outside an intake window is a sensor fault
  by design (Requirement 2.4, `weight_monitor_stable_plausible()` in
  `code/esp32/components/weight_monitor/weight_monitor.c`). With a 1-euro
  coin (7.5 g) an unscheduled removal therefore also gives a sensor fault
  (red flashing). Twice a heartbeat timeout ("No heartbeat from the
  dispenser", reconnect) followed shortly after such a sensor fault; cause
  not confirmed. To demonstrate an unscheduled removal, use test objects
  below 5 g each (real tablets, or 1-cent 2.30 g / 2-cent 3.06 g coins).
- **K4. Bursts of identical Telegram warnings.** While a sensor fault
  persists (e.g. an empty tray when the tare was taken with the cup, which
  gives a negative weight), "Fault reported" and "Fault cleared" alternate
  about every 15 s, and each report becomes a Telegram warning. Buffered
  reports are also sent as separate warnings after a reconnect. Possible
  improvement: suppress repeated identical warnings.
- **K5. Measurement noise in the range of the tolerance.** The prototype
  (load cell fixed with tape, breadboard) has about 50-100 mg noise, the
  same range as the fixed 50 mg tolerance. Even with an empty cup the LED
  can flip between green and blue; vibrations (typing on the same table)
  or moving the cup give red/blue. Calibrate with exactly the cup used
  later (tare = empty cup) and do not move the cup afterwards; after
  transport check and recalibrate if needed. Possible improvement: derive
  the tolerance from the measured noise or make it relative to the tablet
  weight (open decision, see task 1 in `docs/tasklist.md`).
- **K6. No reminder for an intake already past at start-up.** An intake
  whose time is already past when the gateway starts gets no Telegram
  reminder. `reminder_tracker_next_due()`
  (`code/raspberry-pi/src/gateway/reminder_tracker.c`) starts at the
  current time on its first call and reports only intake times passed after
  that.
- **K7. Gateway log lines carry no details.** They contain no digits or
  details on purpose (Requirement 4.4), so they do not say which result or
  fault occurred; the details are in the Telegram message and in the ESP32
  serial monitor. Log timestamps are UTC (suffix `Z`); intake times in
  `device.json` are local time and the start of the 1 h window. Meaning of
  each line: `docs/GETTING_STARTED.md`, section 9.
- **K8. `schedule_tests` failed on arm64.** The raw-UTF-8 check assumed a
  signed `char`; fixed in `code/raspberry-pi/test/schedule_test.c`
  (production code unchanged). Run `ctest` once on the Pi after pulling.

## Summary of the open items

Still to test on the hardware: A1 (small MTU), A2 (wrong PSK), A3, A5,
A7 (RESULT), A8, A9, B1-B3, B7, C4, D4 (blue with the Pi), D5 (late
intake), D7, D8, E2-E5. Passed in the end-to-end test of 2026-12-07: A4,
A6, C2, C5, D1, D2, E1, and parts of A1, A2, A7. Passed in the hardware
test of 2026-12-09: B4, B5, B6 (ESP32 part, see K1), C1 (recalibration),
D3, D4 (red), D5 (last intake), D6.
