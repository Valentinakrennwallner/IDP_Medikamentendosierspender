# Raspberry Pi gateway

This is a POSIX C starter application. Build it on a host with CMake:

```sh
cmake -S . -B build
cmake --build build
```

Run the gateway with the configuration file (mode 600, owned by the user
that runs the gateway) and the file for the last valid time:

```sh
./build/medication_dispenser_gateway ~/device.json ~/last_valid_time
```

It prints the start-up message with the software version (`0.1.0`, set by
`project(... VERSION)` in `CMakeLists.txt`), starts the time thread, the
Telegram thread and the Bluetooth connection to the configured ESP32, sends
the reminders at the intake times and stops cleanly with Ctrl+C or
`SIGTERM` (the last valid time is saved). See `src/gateway/README.md` for
what `main()` does. Modules:

- `gateway`: the reminder tracker and the events that become Telegram
  warnings; `main.c` connects all modules.

- `schedule`: load and validate the daily schedule and calculate target weights.
- `config`: load and validate the device settings (ESP32 Bluetooth address,
  pre-shared key, Telegram credentials) from the configuration file.
- `alerts`: map events to the fixed Telegram warning texts.
- `time_sync`: startup/hourly sync policy, failure recovery, and last-valid-time
  persistence. The gateway must provide callbacks connected to the host NTP
  service and Telegram alert delivery.
- `ble`: BlueZ transport, heartbeats, reconnection, and dispatch of
  result/fault/day-end reports.
- `secure_channel`: the gateway half of the authenticated BLE protocol.
- `notifications`: Telegram reminders and fault alerts over verified HTTPS;
  requires libcurl with its OpenSSL backend and OpenSSL development headers.
- `text`: bounded string copy and concatenation without `<stdio.h>`, used
  by `ble` and `notifications`.
- `logging`: status-only terminal logs with UTC timestamp, level and module,
  printed by a low-priority thread that never blocks callers; a health data
  filter rejects messages with digits or `%`. The API is not variadic
  (MISRA C:2012 Rule 17.1); see `src/logging/README.md`.

The sample configuration is illustrative only. Validate its schema and
permissions at startup before using it.

### Non-ASCII characters in the configuration file

The configuration file is parsed in strict JSON mode (json-c), which
rejects unescaped non-ASCII bytes. Write every character outside ASCII,
for example the umlauts in a medication name, as a `\uXXXX` escape. A raw
umlaut makes the device part of the file invalid (`device_config_load()`
reads the same file first), so the gateway does not start, and without a
loaded bot token it cannot send a Telegram warning:

```json
{ "id": "vitamin-d", "name": "Vitamin D Pr\u00e4parat", "tablet_weight_g": 0.25 }
```

Common escapes: `\u00e4` ä, `\u00f6` ö, `\u00fc` ü, `\u00c4` Ä,
`\u00d6` Ö, `\u00dc` Ü, `\u00df` ß. The Telegram reminder shows the
decoded name ("Vitamin D Präparat"). See also `config/README.md`.
