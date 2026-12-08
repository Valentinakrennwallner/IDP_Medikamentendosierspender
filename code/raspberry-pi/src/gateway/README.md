# Gateway main and events

`src/main.c` connects the modules of the Raspberry Pi gateway (task 27).
Call:

```sh
medication_dispenser_gateway CONFIG_FILE LAST_TIME_FILE
```

Start (Design Document, Chapter 3, Raspberry Pi flowchart):

1. Logging starts and prints the version. Wrong arguments: usage message,
   exit status 2.
2. `SIGTERM` and `SIGINT` set a stop flag; `SIGPIPE` is ignored (MISRA
   deviation 21.5).
3. `device_config_load()` reads the ESP32 address, the PSK and the Telegram
   credentials. Without them no warning can be sent, so the gateway stops
   with an error (exit status 1).
4. The Telegram thread (`notifier`) and the time thread (`time_service`
   with `ntp_clock`) start. Before the first NTP synchronisation the
   certificate check uses the last valid time from `LAST_TIME_FILE`
   (Requirement 4.10).
5. `schedule_load()` reads the medications and intakes. If the schedule is
   invalid, the warning "invalid configuration" is sent, Bluetooth is not
   started and no schedule is sent (Requirement 1.10); the gateway waits for
   the stop signal.
6. The BLE central connects to the configured ESP32 only and reconnects on
   its own. After every authenticated connection the schedule and the
   current time are sent (`ble_send_startup_data_at()`), but only while the
   time is valid (Requirements 1.2, 1.4 and 3.2).

Main loop (once per second): `reminder_tracker` reports each intake time
once when the Austrian local time (CET/CEST, the ESP32 rule of
`wall_clock_local_time()`) passes it, and the reminder text of
`schedule_format_reminder()` is queued (Requirement 1.11). Without valid
time there are no reminders, and reminders that fell into such a gap are not
sent late (Requirement 1.2). If NTP moves the time back by up to a day, no
reminder is repeated.

Warnings (`gateway_events.c`, texts from `alerts.c`, task 26):

| Event | Thread | Warning |
|---|---|---|
| RESULT wrong amount, missed, unscheduled removal | BLE | yes (also if not assignable to today's schedule) |
| RESULT taken, not yet taken | BLE | no |
| FAULT active (sensor, filling, no time) | BLE | yes; cleared: only logged |
| DAY_END | BLE | only logged |
| No heartbeat for 2 min | BLE | "dispenser not reachable" |
| Three failed synchronisations | time | "no valid time" |
| Invalid schedule | main | "invalid configuration" |

The callbacks only queue the text in the notifier, so the BLE and time
threads never wait for HTTPS. `ble_central` passes one context to all its
callbacks (the dispatcher), so `main.c` wraps the heartbeat callback.

Shutdown: Bluetooth, time thread (saves the last valid time) and Telegram
thread are stopped in this order, the secrets are wiped and logging is
stopped. Texts still waiting in the Telegram queue are discarded.

Tests: `reminder_tracker_test.c` and `gateway_events_test.c`; `main()` was
smoke-tested on the host with stubbed BlueZ and Telegram.

## Deviations from the Design Document

- Requirement 1.10: if the ESP32 BLE address, the pre-shared key or the
  Telegram credentials are missing or invalid in the configuration file,
  the gateway stops without a Telegram warning (start step 3), because no
  warning can be sent without a valid bot token and chat id. The warning
  "invalid configuration" is sent for an invalid schedule (start step 5).
- Raspberry Pi flowchart (Chapter 3): the BLE connection is started before
  a valid time is available; only the transmission of the schedule and the
  time (STARTUP) waits for a valid time (start step 6, Requirements 1.2 and
  1.4). The result is the same: the ESP32 receives no schedule or time
  while the time is invalid.
- Raspberry Pi flowchart (Chapter 3): the schedule is loaded from the
  configuration file before a valid time exists (start step 5 follows step
  4 without waiting for the first synchronisation), so the warning "invalid
  configuration" can be queued before the first NTP synchronisation. Its
  certificate check then uses the last valid time (Requirement 4.10).
  Loading the file does not need the time; reminders and the transmission
  of the schedule still wait for a valid time (Requirements 1.2 and 1.4).
