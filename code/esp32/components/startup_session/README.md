# Start-up session component

Start-up connection logic of the ESP32 (task 18, step B; Design Document,
Chapter 3, ESP32 flowchart; Chapter 4, Section 4.1, Hazard 3; Chapter 6,
Section 6.1, Requirements 1.4, 1.5, 3.1, 3.2 and 3.3). Pure logic with an
injected monotonic millisecond time, unit-tested on the host
(`startup_session_tests`). The BLE thread `main/app_ble.c` feeds it with
transport events and STARTUP payloads and carries out the requested actions
(`startup_session_actions_t`).

## Rules

| Situation | Behaviour |
|---|---|
| 15 s after BLE start without a valid STARTUP (3 attempts of 5 s) | flashing red ("no schedule and time"), no evaluation, keep advertising |
| handshake completed | the STARTUP must follow within 10 s |
| first valid STARTUP | set the clock, keep a copy of the schedule, stop flashing, FAULT "no time" cleared (if it was reported) |
| missing (10 s) or invalid STARTUP before the first valid one | FAULT "no time" active (only once until cleared), send it, disconnect; the Raspberry Pi reconnects after 5 s |
| reconnect, valid STARTUP | only the time is taken, the schedule part is ignored |
| reconnect, missing or unreadable STARTUP | disconnect only, no FAULT (the clock is still valid) |

A STARTUP is **valid** if it decodes (`ble_startup_receiver`, shared format
in `code/protocol`), its time lies in the accepted clock range
(2026-01-01 to 2099-12-31 UTC, `wall_clock.h`), it has at most
`DOSING_MAX_INTAKES` (16) intakes and its schedule fits the table of
expected weights (`dosing_table_create()`: no overlapping windows, no
window past midnight, at most 100 g in total). The table is only built as a
check and is **not** registered; that happens after the filling check in
task 21.

A monotonic time before the reference point counts as expired (fail
closed: flashing red, or disconnect).

## Interpretations and group decisions (Design Document deviations)

- **"Three attempts 5 s apart" (Requirement 3.1):** the ESP32 is a BLE
  peripheral and cannot connect actively; it advertises continuously. One
  attempt is a 5 s advertising window; after 3 windows the indication of
  Requirement 3.3 starts.
- **"Connected" (Requirements 3.1, 3.3)** means: a valid STARTUP has been
  received, because only then schedule and time exist.
- **10 s STARTUP timeout, FAULT "no time" and disconnect:** not given in the
  Design Document. FAULT status 8 is defined in
  `code/protocol/SECURE_CHANNEL.md` ("connected, but no valid startup
  message"); it is reported only on change, like the sensor fault.
- **Reconnect:** only the time is taken (Requirement 3.2, "evaluate with the
  schedule received at start-up"). A STARTUP with more than 16 intakes
  cannot be decoded on the ESP32; on a reconnect its time is therefore not
  taken either (the connection is ended and the Pi sends it again).
