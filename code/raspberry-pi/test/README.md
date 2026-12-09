# Gateway tests

The heartbeat monitor and ESP32 heartbeat client have deterministic tests for
acknowledgements, timeouts, one-time alerting, end-of-day suppression, and
five-second reconnect intervals; the client test also covers a busy
transport (`HEARTBEAT_SEND_BUSY`: retried at the next tick, no disconnect,
timeout counted from the heartbeat actually sent). Tests use callbacks and do not require BLE
hardware.

The secure-channel tests perform a real OpenSSL handshake, verify the PSK,
exercise protected messages (including the empty heartbeat and acknowledgement
payloads) in both directions, and reject replay and authentication-tag
tampering. They also check the static session pool: the test is built with
`SECURE_CHANNEL_POOL_SIZE=2`, a third session is refused, `secure_channel_clear()`
frees a slot for reuse, and a cleared handle is rejected.

All tests of this directory, the interop check and the MISRA screening are
run together by `../../tests/run_host_checks.sh` (CMake target
`host_checks`, CI workflow "Host tests and checks"; see the repository
README).

`secure_channel_interop_tests` (`secure_channel_interop_test.c`) checks the
gateway OpenSSL backend against the ESP32 mbedTLS backend
(`../../esp32/components/ble/secure_channel_mbedtls.c`) on the host: the Pi
handshake as client with the ESP32 as server, startup data and
acknowledgement, empty heartbeat and acknowledgement, replay rejection by the
ESP32, PSK mismatch, and tag tampering in both directions. Both backends
define the same public functions, so CMake compiles the mbedTLS backend with
compile definitions that rename them to `esp32_secure_channel_*`; neither
backend is changed for the test. `esp_fill_random()` is declared by the mock
`../../esp32/test/mocks/esp_random.h` and implemented in the test with
OpenSSL `RAND_bytes()`. The test needs the host mbedTLS 3.6 package
(`libmbedtls-dev`; ESP-IDF v5.5 bundles mbedTLS 3.6 as well) and is skipped
with a CMake warning when it is missing. It keeps the production pool size of
1 for both backends and checks that a second session is refused and that a
full handshake works again after `secure_channel_clear()`. It does not replace an
interoperability check on the real hardware.

`loopback_tests` (`loopback_test.c`, task 28) connect the gateway and the
ESP32 logic over an in-memory link with both real secure-channel backends
(OpenSSL on the gateway, mbedTLS on the ESP32, renamed as in the interop
test). Real modules: `schedule`, `startup_transfer`, `heartbeat_monitor`,
`message_dispatch`, `alerts` (gateway) and `startup_session`,
`link_supervisor`/`heartbeat_client`, `report_buffer`, `dose_monitor` with
`dosing`/`day_end`, `wall_clock` (ESP32). Only BlueZ, NimBLE and the radio
are replaced; the few lines of glue of `bluez_central.c`, `main.c`,
`app_ble.c`, `dose_task.c` and `day_end_sequence.c` are repeated in the
test. One simulated day (Austrian winter time): handshake and STARTUP,
filling error and correct filling (FAULT active/cleared with warning),
heartbeats every 30 s all acknowledged, not yet taken and taken in the
first window, unscheduled removal with warning, connection loss (warning
"not reachable" exactly once after 2 min, reconnect attempts), results
buffered in autonomous mode, reconnect with new keys (only the time taken,
buffered results delivered in order), day end (DAY_END last, all reports
sent, heartbeat stopped on the ESP32, no monitoring on the gateway), and a
frame of the first session rejected by the second. Further scenarios: a
missed last dose (MISSED with the last intake index and warning, then
DAY_END), and a wrong PSK (no connection, no schedule, red LED after 15 s).
Not covered: BLE fragmentation, GATT and MTU (the link carries whole
messages), and everything after the wait for the reports at the day end
(LED hold, closing BLE, deep sleep), which needs the hardware.

`report_message_tests` (`report_message_test.c`) cover the shared result and
fault payloads (`../../protocol/src/report_message.c`): exact byte layout and
round trip of every status, intake index `0xFF` only for an unscheduled
removal, fault start/clear, rejection of wrong length, version, type, status,
index and fault state, and that `DOSING_MAX_INTAKES` of the ESP32 does not
exceed `REPORT_MESSAGE_MAX_INTAKES`.

`message_dispatch_tests` (`message_dispatch_test.c`) feed fake RESULT, FAULT
and DAY_END payloads into `message_dispatch_on_message()` with counting
callbacks: required callbacks and entry-count limit, results within today's
schedule (including `0xFF`), unassigned results (index not below the entry
count, or no entry count set) that still update the sequence state, fault
start/clear, empty and non-empty day-end, entry-count reset on day-end
with sequence state kept, malformed payloads and unknown types
returning nonzero without callbacks, and the report sequence rule (first
report after start, duplicates, distance 127/128, seq `0` reset, wrap from 255
to 1).

`alerts_tests` (`alerts_test.c`) check the mapping of events to Telegram
warnings: every RESULT status (taken and not yet taken without warning),
active and cleared faults, FAULT statuses in a RESULT and RESULT statuses in
a FAULT, invalid values, and that every text exists, is distinct, matches its
event, is plain ASCII and contains no digits or `%` (Requirement 4.5).

The startup-transfer tests cover the schedule/time payload, rejection of
invalid schedules or unsynchronized time, and the size limit of one protected
message. The HX711 weighing tests live in `../../esp32/test`.

`schedule_tests` (`schedule_test.c`) cover the schedule module
(`../src/schedule`): a valid configuration (names, tablet weights rounded to
milligrams, intakes sorted, target weight = quantity x tablet weight), the
rejection and clearing of invalid configurations (JSON, medications, items,
times, windows, daily total), the hour of the time switch (01:00 and 03:00
accepted, 01:01, 01:59, 02:00 and 02:59 rejected), the target-weight limits
(100 x 100 g rejected without overflow, the sum within one intake above
100 g rejected, exactly 100 g per day accepted), the start-up schedule
(`schedule_build_startup()`: times and target weights, empty schedule and
argument errors, buffer too small, 16 intakes accepted and 17 rejected, the
encoded STARTUP message holds no medication names or ids),
`schedule_check_due()` (also argument errors), `schedule_format_reminder()`
(exact text, longest possible reminder within `NOTIFIER_TEXT_CAPACITY`,
exact buffer boundary, escaped umlauts as UTF-8, unescaped UTF-8 rejected
where `char` is signed (x86) and accepted with the UTF-8 name in the
reminder where it is unsigned (arm64, Raspberry Pi), argument errors), the file checks of `schedule_load()` (mode 600,
group/other access, symbolic link, missing file, invalid JSON, empty file,
invalid content, directory, and another owner when the test runs as root)
and the example configuration.

Add tests for schedule validation and target-weight calculation, time-sync
recovery, notification formatting, and secure protocol handling.

The `telegram_tests` target covers invalid credentials/arguments (also a
token above 128 characters), refusal to send when no trusted certificate
time is available, and the request builders `telegram_build_url()` and
`telegram_build_post_fields()` (exact text, exact buffer boundary,
truncation and NULL arguments give `false` and an empty text).

`bounded_text_tests` (`bounded_text_test.c`) compare `bounded_text_copy()`
byte for byte with `snprintf(..., "%s", ...)` for every capacity from 0 to
longer than the source (the call it replaces in `bluez_central.c`), and
check `bounded_text_append()`: whole parts only, the exact boundary, an
unchanged text after a failed append, and NULL arguments.

`time_sync_tests` (`time_sync_test.c`) cover the retry policy and the file
of the last valid time: round trip from 1 to `INT64_MAX`, the saved text
(decimal number and newline), truncation of a longer old file, accepted
contents (with and without newline, leading zeros) and rejected ones
(empty, zero, sign, spaces, CR, a second line, other characters, above
`INT64_MAX`, too long), a missing file and directory, and that a rejected
file leaves the service unchanged. It does not contact the
live Telegram service; end-to-end notification checks require a controlled
test bot and must never use real medication data.

`logging_tests` (`logging_test.c`) use a fake terminal output: line format
(UTC timestamp, level, module, code) and the start-up message with the
software version, every health data filter rule (digits, `%`, control
characters, length, module names), that callers can fill the whole queue
while `write()` is blocked, that a message logged from inside `write()` is
accepted, drop counting and the drop report, that an output failure switches
logging off, that the start-up message is always the first line while four
threads log at once, and the init/shutdown lifecycle. Every wait is bounded,
and ctest adds a 60 s timeout.

`device_config_tests` (`device_config_test.c`) check the device configuration
loader: a valid configuration (address, key bytes, token, chat id), lower-case
addresses stored in upper case, rejected placeholder, broadcast and malformed
addresses, keys of wrong length, with non-hex characters or trivial patterns
(all equal, counting up or down, also across 0xFF), placeholder and malformed
tokens and chat ids, missing members and wrong types, broken JSON, the example
file (placeholders only), and the file checks of `device_config_load()`
(mode 600 accepted, group or other access, symbolic link, empty, invalid
JSON, missing file and directory rejected; another owner rejected when the
test runs as root). After every error the output must be all zeros
(Requirements 4.6, 4.7 and 4.8).

`time_service_tests` (`time_service_test.c`) check the kernel clock decision
of `ntp_clock` (error state, `STA_UNSYNC`, maximum error at and below 16 s,
times before 2026, the real kernel query of the host) and the time thread of
`time_service` with a controllable fake clock: a successful attempt makes the
time valid, returns 60 min and saves it; losing the kernel sync makes the
time invalid at once; three failures 30 s apart stop operation and alert
exactly once, further attempts every 5 min do not alert again, a later
success resumes; a saved time is loaded and used for the certificate check
before the first synchronisation; the thread makes its first attempt at once
and stops within 2 s although it waits 60 min, and stop saves the time;
invalid arguments (Requirements 1.1-1.4 and 4.10). The test also runs
without errors under ThreadSanitizer.

`notifier_tests` (`notifier_test.c`) check the Telegram sending thread with a
fake Telegram that can fail, hang and records what it sent: texts are sent in
posting order; a failed send is repeated until it succeeds; during a long outage a text is
never given up, later texts wait and all are sent in order once Telegram is
reachable again;
while a send hangs, posting never blocks and a full queue drops the oldest
queued text and keeps the newest in order; stop ends a long retry pause at
once and counts the discarded texts; empty, NULL and too long texts and
incomplete configurations are rejected (Requirement 4.5, Threat D3). The test
also runs without errors under ThreadSanitizer.

`reminder_tracker_tests` (`reminder_tracker_test.c`) check when reminders
are due: the first valid time only sets the starting point; each intake time
is reported once; several intake times passed at once are reported in time
order; past midnight the rest of the previous day comes first; an intake at
midnight; NTP moving the time back (also across midnight) never repeats a
reminder; after a period without valid time or a jump of more than a day
nothing is sent late; the intake times are Austrian local time in winter and
in summer; missing arguments (Requirements 1.2 and 1.11).

`gateway_events_tests` (`gateway_events_test.c`) check with a real notifier
and a fake Telegram which events become which warning text: deviations of
RESULT reports (also when not assignable), no warning for taken and not yet
taken, only active faults, no warning for the day end, the heartbeat timeout
and the "no valid time" alert, and errors for a missing notifier or an
invalid alert (Requirements 1.2, 1.6, 2.6, 2.10, 2.13 and 3.5). The test also
runs without errors under ThreadSanitizer.

`startup_transfer_tests` also check `ble_send_startup_data_at()`: the same
message with a time read by the caller, and nothing sent for a time that is
not positive.
