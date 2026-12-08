# Standalone ESP32 weight reader

Minimal ESP-IDF bench utility for the assembled HX711 load cell. It reuses
only the repository's `weight` component, not the dispenser application:
no BLE, NVS, commissioning dialog, LED, schedule, or dose evaluation.
Build it from this repository; the relative component path is required.

**Bench testing only.** This utility deliberately prints weights to stdout,
unlike the product firmware's privacy policy. Do not use it with medication
or patient data. It does not provide the dispenser's safety checks.

## Wiring

Use the assembled hardware's wiring and a common ground:

| HX711 | ESP32 |
|---|---|
| DT / DOUT | GPIO 33 |
| SCK / PD_SCK | GPIO 32 |
| GND | GND |
| VCC | 3.3 V (ESP32 GPIO must not receive 5 V) |

The load cell connects to the HX711's excitation and channel A inputs.
The reused driver selects channel A, gain 128.

## Build, flash, and read

In an activated ESP-IDF terminal, from the repository root:

```powershell
cd utils\esp32-weight
idf.py set-target esp32
idf.py build
idf.py -p COM3 flash monitor
```

Replace `COM3` with the board's serial port. The default UART console runs
at 115200 baud. Exit the monitor with `Ctrl+]`. This utility builds with
ESP-IDF 6.1.1 and does not use the product's Mbed TLS dependencies.
The product firmware still requires ESP-IDF 5.5.x.

Keep the scale unloaded (or leave only the empty container on it) during
reset. After a one-second settling delay, the app averages ten samples
for its startup tare. Once `Tare complete` appears, add a test weight.
Successful measurements are printed to stdout roughly once per second:

```text
7.50 g
```

Values are individual readings, not stability-filtered. The conversion
uses the assembled load cell's documented factor, 17660 counts/g
(`WEIGHT_COUNTS_PER_GRAM` in `code/esp32/components/weight/weight.h`).
For another load cell, set `counts_per_gram` in `main/app_main.c` to its
measured, signed calibration factor before building; the displayed grams
are only meaningful with the correct factor. No calibration is read from
or written to NVS. Reset to tare again.

Initialization or tare failures are reported and stop the app; check
wiring, unload the scale, and reset. Failed measurements are reported
without printing a stale value, and sampling resumes after one second.
The driver retries failed reads twice and times out each read after
200 ms. Boot messages and diagnostic logs also appear on the console.
