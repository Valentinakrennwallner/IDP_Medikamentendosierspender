# Standalone ESP32 RGB LED test

Bench-only ESP-IDF utility that flashes red, green, and blue in an infinite
loop. Each colour is on for 500 ms, followed by 500 ms with all channels off.
It reuses the main firmware's `led` and `app_log` components, without the
weight sensor, BLE, NVS, or dose evaluation. Build from this repository;
the relative component paths are required.

## Wiring

Use the main project's common-cathode KY-009 wiring:

| ESP32 | RGB LED |
|---|---|
| GPIO 25 through 220 Ohm | Actual red channel |
| GPIO 26 through 220 Ohm | Actual green channel |
| GPIO 27 through 220 Ohm | Actual blue channel |
| GND | Common cathode (-) |

Use one series resistor per channel. On the assembled project's module,
the R/G labels are swapped: the pin labelled G is red and the pin labelled
R is green. Wire by actual colour, not label. All channels are active high.
No HX711 connection is needed.

## Build, flash, and run

In an activated ESP-IDF terminal, from the repository root:

```powershell
cd utils\esp32-led
idf.py set-target esp32
idf.py build
idf.py -p COM3 flash monitor
```

Replace `COM3` with the board's serial port. The serial monitor is optional;
the sequence runs automatically after boot and repeats until power is
removed or different firmware is flashed. Reset restarts the sequence.
Exit the monitor with `Ctrl+]` (this does not stop the LEDs).

GPIO initialization or LED-update errors are reported by ESP-IDF's
`ESP_ERROR_CHECK` handler, which aborts rather than ignoring the failure.
This utility does not implement the dispenser's safety indications and
must not be used as medication-dispenser firmware.
