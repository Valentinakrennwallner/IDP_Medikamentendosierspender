# Link-supervisor component

Supervision of the BLE connection to the Raspberry Pi (task 19; Design
Document, Chapter 2, Section 2.3, Table 2; Chapter 3, ESP32 flowchart;
Chapter 4, Section 4.1, Hazard 3; Chapter 6, Section 6.1, Requirements 3.2,
3.4 and 3.5). Pure logic with an injected monotonic millisecond time,
unit-tested on the host (`link_supervisor_tests`). It builds on
`heartbeat_client` (`components/ble`) and is driven by the BLE thread
`main/app_ble.c` once per second and on every connection event.

## Rules

| Event | Behaviour |
|---|---|
| handshake completed | connection authenticated; no heartbeat yet |
| valid STARTUP on this connection (schedule at start-up, time on a reconnect) | heartbeat starts: every 30 s (Requirement 3.4) |
| acknowledgement | passed to `heartbeat_client` (resets the 2 min timeout) |
| 2 min without acknowledgement | disconnect (`ble_secure_transport_disconnect()`, advertising continues) and autonomous mode (Requirement 3.2) |
| disconnect by the BLE stack | autonomous mode (Requirement 3.2); heartbeat stopped until the next valid STARTUP |
| every tick while authenticated and reports wait | flush of the report buffer (also before STARTUP, so buffered reports go first after a reconnect) |
| heartbeat transport busy | not counted, retried at the next tick (`HEARTBEAT_SEND_BUSY`); any other send failure ends the connection |
| DAY_END handed to the transport | heartbeat stops for good, also on a later reconnect |

In autonomous mode the ESP32 keeps evaluating with the schedule received at
start-up, shows the result on the LED and buffers the reports; nothing else
changes (the evaluation never depends on the connection).

## Interpretations and group decisions (Design Document deviations)

- **One thread instead of two (Table 2):** Table 2 lists "Bluetooth
  communication" and "Heartbeat" as separate threads, both "medium". The
  heartbeat runs in the BLE thread (same priority), so that one thread owns
  the connection state and heartbeat, acknowledgements and reports cannot
  race.
- **"Try to reconnect every 5 s" (Requirement 3.2):** the ESP32 is a BLE
  peripheral and advertises continuously after every disconnect; the
  Raspberry Pi tries to connect every 5 s. The reconnect step of
  `heartbeat_client` therefore needs no action.
- **Heartbeat only after a valid STARTUP** (flowchart: "Heartbeat thread
  (after schedule received)"). Without STARTUP, `startup_session` ends the
  connection after 10 s; the Raspberry Pi alerts only after 2 min.
- **No heartbeat after DAY_END:** the Raspberry Pi stops monitoring after
  DAY_END (Requirement 3.5) and closes the connection if a heartbeat still
  arrives (`heartbeat_monitor_on_heartbeat()` fails when not monitoring).
- **Known edge case:** if the connection breaks right after DAY_END and the
  Raspberry Pi reconnects during the 5 min day-end wait, the Pi monitors
  again from that connection, gets no heartbeat and alerts after 2 min,
  although the ESP32 is (going) asleep. This is a false alarm in the safe
  direction.
