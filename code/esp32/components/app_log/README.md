# App-log component (ESP32 logging)

Logging of the ESP32 (task 5; Design Document, Chapter 2, Sections 2.1 and
2.3, Table 2; Chapter 5, Section 5.1, Threat 3; Chapter 6, Section 6.2,
Requirement 4.4, and Section 6.3, Requirements 5.1 to 5.4). It follows the
Raspberry Pi logging module (`code/raspberry-pi/src/logging`) in API and
filter rules.

## Output

Through the ESP-IDF logging functions on the serial interface (Requirement
5.1), nothing is stored. ESP-IDF adds the level, the timestamp in
milliseconds since boot and the module (Requirement 5.2):

```
I (312) meddispenser: Firmware started, version 0.1.0
I (2410) ble_secure: BLE address 24:6F:28:XX:XX:XX (public)
W (18402) app_ble: No schedule and time after three attempts: no evaluation, red LED flashing
E (20107) app_led: LED update failed (code 259)
```

The timestamp is the time since boot, not the local time: together with
"Dose result changed" a local time would show when a dose was taken
(Requirement 4.4).

`app_log_init(module, version)` queues the start-up message with the
software version before the logging thread starts, so it is always the
first line of the application (Requirement 5.3). The version is
`PROJECT_VER` from `code/esp32/CMakeLists.txt` (`0.1.0`), read with
`esp_app_get_description()`; the bootloader shows the same value.

## API

```c
bool app_log_init(const char *module, const char *version);
void app_log_info(const char *module, const char *message);
void app_log_warn(const char *module, const char *message);
void app_log_error(const char *module, const char *message);
void app_log_info_code(const char *module, const char *message, int32_t code);
void app_log_warn_code(const char *module, const char *message, int32_t code);
void app_log_error_code(const char *module, const char *message, int32_t code);
void app_log_ble_address(const char *module, const uint8_t address[6], bool public_address);
bool app_log_flush(uint32_t timeout_ms);
uint32_t app_log_dropped_count(void);
```

Not variadic (MISRA C:2012 Rule 17.1): messages are fixed texts. The code of
the `*_code()` functions is an `esp_err_t`, a result code or a counter,
never a dose, weight or time. Compared with the Raspberry Pi API, `info` and
`warn` also have a `_code` variant, and `app_log_ble_address()` is added.

## Health-data filter (Requirement 4.4)

Same rules as on the Raspberry Pi, checked before a message is queued
(`app_log_entry.c`, host-tested):

- module name: `[a-z_]`, 1 to 15 characters;
- message: printable ASCII, 1 to 120 characters, **no digits and no `%`**.

A message that fails is replaced by `E (...) <module>: Log message rejected`
(module `app_log` if the module name is invalid). Times and counts in fixed
texts are written as words ("every ten seconds", "after three attempts").

**Exception:** `app_log_ble_address()` prints the own BLE address with hex
digits; it is not health data and is needed for `device_address` in the
Raspberry Pi configuration (Requirement 4.8). The start-up message may
contain digits in the version.

## Thread and queue (Requirement 5.4)

- Static FreeRTOS queue of 16 entries (`APP_LOG_QUEUE_LENGTH`, about 2.4 KB);
  callers copy their entry with a zero timeout and never wait for the UART.
- A full queue drops the message and counts it; the logging thread then
  prints `W (...) app_log: Log messages dropped (code N)` once.
- Logging thread `app_log`, priority 2 ("low" in Table 2, equal to
  `APP_TASK_PRIORITY_LOGGING`, checked at compile time in `app_main.c`),
  stack 3072 bytes. It prints one entry at a time with `ESP_LOG_LEVEL()`;
  this file is the only place that calls the ESP-IDF logging macros.
- Before `app_log_init()` and if the thread cannot be created, every call
  returns at once: the application runs without logging. A failing UART
  output does not block any other thread.
- `app_log_flush(500 ms)` is called before `esp_deep_sleep_start()`
  (day end) and before `esp_restart()` (after calibration and PSK
  commissioning), so that the last lines are printed.

## Known limitations

- Messages of ESP-IDF and NimBLE themselves (bootloader, stack) are printed
  directly by those components, not through this queue.
- The serial dialogs of the calibration and PSK commissioning write to the
  console UART directly (`components/serial_line`); they are not log
  messages.
- The MISRA findings of the ESP-IDF logging macros (Rules 10.1 and 10.4)
  now occur only in `app_log_esp32.c`.
