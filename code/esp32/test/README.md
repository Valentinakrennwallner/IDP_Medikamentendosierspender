# ESP32 tests

`weight_test.c` checks the HX711 driver (`components/weight`) against mocked
ESP-IDF GPIO, timer, and FreeRTOS headers in `mocks/`: the 25-pulse read,
24-bit sign decoding, the 24-bit limit values, single samples outside
-5 g to 100 g accepted by `weight_read()` and the limits of
`weight_in_range()` (both included, NaN and infinity rejected), the 200 ms
conversion timeout, the
10-sample raw mean and tare (abort on a faulty sample, truncation towards
zero for negative values, not initialised, missing argument), the 17660 counts/g
calibration constant, and the 5-sample stability window (0.04 g spread,
short outliers, reset after faulty measurements). The GPIO mock models the
HX711 on GPIO 33/32 and delivers a queue of consecutive conversions, one per
read (a conversion can also never become ready, which makes the read time
out); the raw mean and tare tests use the same queue.
For `weight_measure()` the tests cover a valid first read, a valid first or
second repetition, three faulty reads (sensor fault, no fourth read, result
not written), and argument and initialisation errors that must not read the
sensor (Requirement 2.5). `weight_measure_stable()` is checked with a stable
weight after exactly five reads, a weight that never becomes stable, a
stable weight above 100 g, a sensor fault that ends the measurement and
missing arguments (Requirements 2.3, 2.8).
It is built and run by the host CMake project in `../raspberry-pi`
(`weight_tests`), like the heartbeat client tests.

`sensor_fault_test.c` checks the sensor-fault state machine
(`components/sensor_fault`) with an injected millisecond clock: entering the
fault on a failed measurement, the 10 s recheck interval (not due 1 ms early),
a single fault report for repeated failed rechecks, resuming on a valid
recheck, a new report for a second fault, programming errors handled as a
fault, and missing arguments (Requirements 2.6 and 2.7). It is built and run
by the host CMake project in `../raspberry-pi` (`sensor_fault_tests`).

`weight_monitor_test.c` checks the per-cycle logic of the weight-measurement
thread (`components/weight_monitor`) with injected measurement results and an
injected millisecond clock: a stable weight only after 5 consistent
measurements, a short outlier, the case of the task 21 hardware test (single
samples far outside the limits while a coin is taken out, then a stable
weight 2.3 g lower: no fault), a stable change above 5 g outside a window
(fault only with the third implausible stable weight; exactly 5 g and any
change inside a window accepted), the restart of the implausible count, a
stable weight outside -5 g to 100 g, a sensor fault that asks once for the
flashing red LED and the fault report and drops the reference, the 10 s
recheck, the recovery signalled once with 5 fresh measurements needed for
the next stable weight (accepted without reference), a second fault reported
again, no stable weight for 60 s (fault once, measuring every cycle, ended
by the first stable weight) and the 60 s counted from the last stable
weight, programming errors handled as a fault, and missing arguments
(Requirements 2.3 to 2.7). `weight.c` is linked for the
stability window only; its HX711 functions are link-only stubs that abort if
called. It is built and run by the host CMake project in `../raspberry-pi`
(`weight_monitor_tests`). The FreeRTOS task (`main/weight_task.c`) and
`app_main()` are tested on the hardware.

`wall_clock_test.c` checks the ESP32 clock (`components/wall_clock`) with an
injected millisecond counter: the state "no time" before a time is set,
advancing with the counter, a new time on reconnect, the accepted range
2026-01-01 to 2099-12-31 UTC (an invalid time returns to "no time"), the
CET/CEST conversion at both summer-time switches, a leap day and the range
limits (expected values from the IANA zone Europe/Vienna), the current row
and the intake window at the Table 6 boundaries, the day end, the day
change at local midnight, a time set back to the previous day, a missing or
invalid table and missing arguments (Requirements 1.6, 2.4, 2.11, 3.2, 3.3).
It is built and run by the host CMake project in `../raspberry-pi`
(`wall_clock_tests`). The esp_timer binding (`wall_clock_esp32.c`) is tested
on the hardware.

`report_buffer_test.c` checks the report ring buffer
(`components/report_buffer`) with a fake transport that records every report
and can be made to fail; recorded RESULT/FAULT reports are decoded again with
the shared protocol decoder: reports queued without a connection are sent in
order after the reconnect, each exactly once (a second flush sends nothing),
DAY_END is empty and uses no sequence number, a failed send keeps the
sequence number, the numbers 0, 1 ... 255 and the wrap to 1, the overflow
(oldest dropped, the remaining reports numbered consecutively from 0), commit
with a stale id after an overflow, invalid reports (rejected, no number used)
and missing arguments (Requirements 1.6, 1.7, 2.6, 2.13, 3.2). It is built
and run by the host CMake project in `../raspberry-pi`
(`report_buffer_tests`). The spinlock binding (`report_buffer_esp32.c`) is
tested on the hardware.

`startup_session_test.c` checks the start-up connection logic
(`components/startup_session`) with an injected millisecond clock and
STARTUP payloads built with the shared encoder: flashing red after exactly
15 s without STARTUP (not 1 ms early, only once), the first valid STARTUP
(time set, schedule copied in entry order, no later timeout), a STARTUP
after the flashing started (flashing stopped), a missing STARTUP 10 s after
the handshake (FAULT "no time" and disconnect, not repeated on the next
connection, cleared once by a valid STARTUP), a disconnect before the
timeout, invalid payloads (version, length, empty, missing, time before the
accepted range, 17 intakes, overlapping windows, more than 100 g; only the
first one reports the FAULT), the reconnect (only the time is taken, the
schedule is kept even if the new one would not fit the table; unreadable or
missing STARTUP only disconnects), a monotonic time before the reference
point, and argument checks (Requirements 1.4, 1.5, 2.11, 3.1 to 3.3). It is
built and run by the host CMake project in `../raspberry-pi`
(`startup_session_tests`) together with `components/ble/startup_receiver.c`
and `components/dosing/dosing.c`. The BLE thread (`main/app_ble.c`) and the
LED combination (`main/app_led.c`) are tested on the hardware.

`app_log_test.c` checks the pure part of the logging
(`components/app_log`, `app_log_entry.c`): module names (`[a-z_]`, 1 to 15
characters), the health-data filter (no digits, no `%`, printable, 1 to 120
characters; times, weights and doses rejected), the version text, text and
code entries, the replacement "Log message rejected" (under the caller's
module or `app_log`), the BLE address as the only digit exception and the
start-up message (Requirements 4.4, 4.8, 5.2, 5.3). It is built and run by
the host CMake project in `../raspberry-pi` (`app_log_tests`). The queue,
the logging thread and the flush (`app_log_esp32.c`) are tested on the
hardware.

`link_supervisor_test.c` checks the supervision of the BLE connection
(`components/link_supervisor`) with an injected millisecond clock and a fake
heartbeat sender: no heartbeat before a valid STARTUP (also not without an
authenticated connection), then every 30 s, no restart by a second STARTUP,
the 2 min acknowledgement timeout (disconnect and autonomous mode, no second
transition on the following stack disconnect, acknowledgements ignored
afterwards), a stack disconnect (autonomous mode only if the heartbeat ran,
heartbeat again after the next STARTUP), a busy transport (retried at the
next tick, a real failure disconnects), the flush rule (only while
authenticated and reports wait, also before STARTUP), no heartbeat after
DAY_END (also after a reconnect) and missing arguments (Requirements 1.7,
3.2, 3.4, 3.5). It is built and run by the host CMake project in
`../raspberry-pi` (`link_supervisor_tests`) together with
`components/ble/heartbeat_client.c`. The wiring in `main/app_ble.c` needs
the Raspberry Pi (end-to-end test, task 27).

`dose_monitor_test.c` checks the dose evaluation and intake monitoring
logic (`components/dose_monitor`) with an injected millisecond clock and
clock state: waiting for the schedule (an invalid schedule is not taken,
only once), the filling check (correct at exactly the tolerance; incorrect
reported once, recheck after 10 s and not 1 ms early, cleared once and the
table registered), a whole day of results with LED colour and RESULT
reports only on change (green before the first window without report, not
yet taken, taken, blue and red as one "wrong amount" report, missed with the
intake of the previous window, late intake, unscheduled removal with
`0xFF`), the unexpected increase reported as "wrong amount" for intake 0,
the day end (taken and missed, nothing afterwards), "no valid time"
(suspended and flashing once, cleared again), the intake index of a time,
and missing arguments (Requirements 1.6 to 1.8, 2.9 to 2.13, 3.3). It is
built and run by the host CMake project in `../raspberry-pi`
(`dose_monitor_tests`). The thread (`main/dose_task.c`) and the LED owner
(`main/app_led.c`) are tested on the hardware.

`day_end_test.c` checks the day-end logic (`components/day_end`): the
check of the last intake window against W_after (0 mg after the last dose)
at the boundaries of `DOSING_TOLERANCE_MILLIGRAMS` (taken at exactly the
tolerance, missed 1 mg outside, above and below), the intake index of the
last intake (three intakes, one intake, 16 back-to-back intakes), an invalid
or damaged table (no result, outcome unchanged), the conversion of the
stable weight to milligrams (rounding, -5 g / 100 g limits, NaN and
infinity), and the wait for the reports before deep sleep (done when
nothing is pending, 5 min timeout not 1 ms early, a monotonic time before
the start ends the wait) (Requirements 1.6, 1.7, 3.5). It is built and run
by the host CMake project in `../raspberry-pi` (`day_end_tests`). The
sequence (`main/day_end_sequence.c`), the trigger in `main/weight_task.c`
and the deep sleep are tested on the hardware.

`persistence_test.c` checks the calibration storage (`components/persistence`)
against an in-memory NVS (`mocks/nvs.h`, `mocks/nvs_flash.h`,
`mocks/esp_err.h`) in which every call can be made to fail: save and load of
the commissioning values, the exact 16-byte blob layout with CRC-32, rounding
to 0.001 count per gram and the tare range limits, missing data, a wrong
checksum, version, value or length (output left unchanged), invalid values
that must not be written, NVS errors on open, read, write and commit, NVS
init errors that are not repaired by erasing, the explicit erase with
`persistence_erase_and_init()` (and its errors), and missing arguments
(Requirement 2.8). For the pre-shared key (Requirement 4.7) it checks save
and load with the exact 40-byte blob in its own namespace (the calibration
is not touched), missing data, a wrong checksum, version or length with the
output overwritten with zeros, rejected keys (all zero, all `0xFF`,
constant, rising and falling sequences, also across `0xFF`/`0x00`) on save
and on load, keys that are only almost a sequence (accepted), NVS errors,
the erase, missing arguments, and that the local blob is zeroized. It is
built and run by the host CMake project in `../raspberry-pi`
(`persistence_tests`). The GPIO mock takes `esp_err_t` and `ESP_OK` from
`mocks/esp_err.h`, as in ESP-IDF. `mocks_mbedtls/` provides
`mbedtls_platform_zeroize()` with volatile writes and a call counter; it is
a separate directory because the secure-channel interop test uses the real
Mbed TLS headers together with `mocks/`.

`calibration_test.c` checks the serial commissioning calibration
(`components/calibration`, Requirement 2.8): parsing of the typed reference
weight (point or comma, at most three decimals, malformed input), the factor
computation with the values of the assembled load cell (1-euro coin, tare
267585, 17660 counts per gram), the 1 g to 100 g limits, invalid raw values,
no difference and an unstorable factor, and the dialog with a scripted
terminal, a fake sensor and a fake storage: a complete run (factor and control
weight shown, no tare or raw values), `q` at every prompt (nothing saved),
repeated questions for invalid weights and the confirmation, echo, Backspace
and CR/LF handling, sensor faults with retry, no valid factor, NVS erase only
after typing `ERASE`, save, reload and control measurement errors, serial I/O
errors and an incomplete I/O description. `weight_calibrate()` (UART binding)
is tested on the hardware. It is built and run by the host CMake project in
`../raspberry-pi` (`calibration_tests`) together with the shared line input
(`components/serial_line`). `mocks/driver/uart.h` only lets the MISRA
screening parse the UART bindings on the host.

`psk_commissioning_test.c` checks the pre-shared key commissioning
(`components/psk_commissioning`, Requirements 4.7 and 4.9): hex parsing
(exactly 64 characters, both cases, wrong length, non-hex, spaces, `0x`
prefix), and the dialog with a scripted terminal and a fake NVS: a complete
run, two different entries (start again), invalid and too long input,
all-zero and sequence keys (rejected, asked again), Backspace, `q` at both
prompts, a stored key replaced only after `REPLACE`, NVS init and save
errors, a key not read back unchanged, serial I/O errors and an incomplete
I/O description. Every test checks that the output contains only `*` for
the typed key and no 4 consecutive characters of its hex text.
`psk_commission()` (UART binding) is tested on the hardware. It is built and
run by the host CMake project in `../raspberry-pi`
(`psk_commissioning_tests`).

`mocks/esp_random.h` declares `esp_fill_random()` for the host build of the
mbedTLS secure channel backend used by `secure_channel_interop_tests` in
`../../raspberry-pi` (see `../../raspberry-pi/test/README.md`).

`dosing_test.c` exercises dose evaluation on the host (`dosing_tests`), and
`dosing_tolerance_test.c` verifies a non-default tolerance percentage
(`dosing_tolerance_tests`). Hardware-in-the-loop tests are still needed for
HX711, NVS, LED, BLE, and deep-sleep behavior.
