# Getting started: set up, start and test the medication dispenser

This guide is for a group taking over the hardware and this repository. It
takes you from unpacked hardware to a running test day. It links to the
detailed READMEs instead of repeating them.

Steps that could not be verified on the hardware are marked as such.

**Not for clinical use.** This is a university prototype. Never use real
medication or real patient names in a test (see the root
[README](../README.md)).

---

## 1. What you get

The dispenser checks a person's daily medication intake by weight:

- The tablets of one day lie in a container on a 100 g load cell.
- The **ESP32** measures the weight once per second and compares it with a
  table of expected weights (before/after each intake). It shows the result
  on an RGB LED and reports it over encrypted Bluetooth Low Energy (BLE).
- The **Raspberry Pi** gateway holds the configuration (medications, intake
  times, keys), gets the time via NTP and sends Telegram reminders at the
  intake times and Telegram warnings (wrong amount, missed dose, sensor
  fault, device not reachable, ...).
- The evaluation runs on the ESP32. It continues without the Pi
  ("autonomous mode") and sends its buffered reports later.

```
                    container with the day's tablets
                                  |
   +-----------+   HX711    +-------------+                +------------------+
   | load cell |----------->|   ESP32     |  BLE (ECDHE +  | Raspberry Pi 4B  |
   |  100 g    |  DT  GPIO33|  NimBLE     |  PSK, AES-GCM) | BlueZ, OpenSSL   |
   +-----------+  SCK GPIO32|  mbedTLS    |<-------------->| gateway          |
                            |             |                |                  |
   +-----------+  GPIO 25/  |             |                |                  |
   | KY-009    |<-----------|             |   NTP (chrony, |                  |
   | RGB LED   |  26/27     +-------------+   NTS) ------->|                  |
   +-----------+                                           +--------+---------+
                                                                    | HTTPS
                                                                    v
                                                           Telegram Bot API
                                                           -> phone
```

### Hardware parts

| Part | Notes |
|---|---|
| ESP32 development board | Programmed and powered over USB (serial console 115200 baud) |
| 100 g load cell with HX711 amplifier board | Channel A, gain 128 (set by the driver) |
| KY-009 RGB LED module (common cathode) | R and G labels are swapped on our module, see section 2 |
| 3 series resistors, 220 Ohm | One per LED channel |
| Breadboard and jumper wires | Loose contacts cause sensor faults, see section 9 |
| Raspberry Pi 4B with power supply, microSD card, network | Runs Ubuntu Server 26.04.1 LTS (arm64) |
| Container and test weights | Coins of known weight work well (1-euro coin = 7.5 g) |

The full design is in the Design Document
([docs/design/start.pdf](design/start.pdf)).

---

## 2. Wiring

All GPIO numbers are as used in the code (`code/esp32/components/weight/weight.c`,
`code/esp32/components/led/led_status.c`).

| From | To | Notes |
|---|---|---|
| HX711 DT / DOUT | ESP32 **GPIO 33** | The Design Document says GPIO 19; GPIO 33 is the documented deviation |
| HX711 SCK / PD_SCK | ESP32 **GPIO 32** | The Design Document says GPIO 18 |
| HX711 VCC | ESP32 3.3 V | Never 5 V on an ESP32 GPIO |
| HX711 GND | ESP32 GND | Common ground |
| Load cell wires | HX711 excitation (E+/E-) and channel A (A+/A-) | |
| ESP32 GPIO 25 → 220 Ohm | LED **red** channel | On our KY-009 this is the pin labelled **"G"** |
| ESP32 GPIO 26 → 220 Ohm | LED **green** channel | On our KY-009 this is the pin labelled **"R"** |
| ESP32 GPIO 27 → 220 Ohm | LED **blue** channel | |
| ESP32 GND | LED common cathode (-) | All channels are active high |

**Pitfall: the R and G silk-screen labels of our KY-009 module are swapped.**
Wire by the actual colour, not by the label, and do not "fix" the pin
mapping in code. The LED self-test at start-up must show red → green → blue
in this order. See [components/led/README.md](../code/esp32/components/led/README.md).
The Design Document specifies 160 Ohm for green and blue; we used 220 Ohm
for all three (green and blue are a bit dimmer, the software is not
affected).

---

## 3. Software prerequisites

Tested versions (from the root [README](../README.md#tested-versions)); use
the same versions:

| Component | Version |
|---|---|
| ESP-IDF | **v5.5.6** (installed with the ESP-IDF Installation Manager) |
| ESP32 toolchain | xtensa-esp-elf GCC 14.2.0 |
| Raspberry Pi OS | Ubuntu Server 26.04.1 LTS (arm64) |
| Raspberry Pi compiler | GCC 15.2.0 |
| OpenSSL | 3.5.5 |
| libcurl | 8.18.0 (OpenSSL backend) |
| D-Bus | 1.16.2 |
| BlueZ | 5.85 |
| Linux kernel (Raspberry Pi) | 7.0.0-1020-raspi |
| NTP client (Raspberry Pi) | chrony 4.8 with NTS |
| cppcheck (MISRA screening) | 2.13 (Ubuntu), 2.22 (Windows) |

**Do not use ESP-IDF v6.x for the product firmware.** It moves to Mbed TLS 4
and the PSA Crypto API, and the secure channel uses Mbed TLS 3. (The bench
utility `utils/esp32-weight/` is documented as building with ESP-IDF 6.1.1;
see section 4.)

How we worked:

- **Windows** with ESP-IDF (ESP-IDF PowerShell/terminal) to build and flash the
  ESP32 firmware and the bench utilities.
- **WSL Ubuntu** on the same PC for the host build, the host tests, the
  interoperability test and the MISRA screening of the gateway project. We
  used **Ubuntu 26.04 LTS** in WSL (the same release as the CI container and
  the Raspberry Pi).
- **Raspberry Pi 4B** with Ubuntu Server 26.04.1 LTS to build and run the
  gateway.

Packages for the Raspberry Pi **and** for host builds in WSL (root README):

```sh
sudo apt install git cmake build-essential pkg-config bluez libssl-dev \
    libcurl4-openssl-dev libdbus-1-dev libjson-c-dev libmbedtls-dev cppcheck
```

- `libmbedtls-dev` (mbedTLS 3.6) is only needed for the host test
  `secure_channel_interop_tests`.
- The cppcheck MISRA addon needs Python. On Ubuntu the `cppcheck` package
  contains the addons. On Windows the addons must be copied by hand (see the
  root README, "Static analysis"). We used **Python 3.14.4** in WSL (Ubuntu
  26.04). ESP-IDF installs its own Python environment.

---

## 4. Quick bench check of the hardware

Before the full firmware, check the wiring with the two standalone bench
utilities. They reuse single components of the firmware and have **no**
BLE, NVS, schedule or dose evaluation. Use them on the bench only, never with
medication.

| Utility | What it does | Details |
|---|---|---|
| [`utils/esp32-weight/`](../utils/esp32-weight/README.md) | Tares at start (scale empty or only the empty container), then prints one weight reading per second, e.g. `7.50 g`. Uses the documented factor 17660 counts/g; no calibration from NVS | README |
| [`utils/esp32-led/`](../utils/esp32-led/README.md) | Flashes red, green, blue (500 ms each, 500 ms off) in an endless loop | README |

Build and flash (from the utility's README, in an activated ESP-IDF terminal
on Windows, from the repository root):

```powershell
cd utils\esp32-weight      # or utils\esp32-led
idf.py set-target esp32
idf.py build
idf.py -p COM3 flash monitor
```

- Replace `COM3` with your board's serial port. Exit the monitor with `Ctrl+]`.
- ESP-IDF versions of the utilities (not rebuilt for this guide):
  - `utils/esp32-weight/`: verified by the authors with **ESP-IDF 6.1.1**
    (stated in its README). The product firmware still requires ESP-IDF
    5.5.x, so you may need a second ESP-IDF installation for this utility.
  - `utils/esp32-led/`: its README names no ESP-IDF version. It reuses the
    firmware's `led` and `app_log` components, so build it with the
    firmware's ESP-IDF 5.5.6 first.
- Build output (`build/`, `sdkconfig`, `sdkconfig.old`) is ignored by the
  `.gitignore` of each utility.

What you should see:

- **LED test:** the colours appear in the order red, green, blue. If green
  comes first, the R/G wires are swapped.
- **Weight test:** about 0.00 g when empty, about 7.50 g with a 1-euro coin.
  If init or tare fails, check the HX711 wiring.

---

## 5. ESP32 firmware

Details: [code/esp32/README.md](../code/esp32/README.md).

### 5.1 Build, flash, monitor

In an activated ESP-IDF v5.5.6 terminal:

```powershell
cd code\esp32
idf.py set-target esp32
idf.py build
idf.py -p COM3 flash monitor
```

- `set-target` and `build` are documented in the root README.
- `flash monitor` with the port is the same `idf.py` usage as in the utility
  READMEs.
- If the build fails with `host/ble_att.h: No such file or directory`, delete
  `code/esp32/sdkconfig` and run `idf.py fullclean`, so the defaults from
  `sdkconfig.defaults` (NimBLE) are applied again.

**VS Code ESP-IDF extension:** open the folder `code/esp32` (not the
repository root), select the ESP-IDF version (v5.5.6) in the status bar and
the COM port of the board (Silicon Labs USB-to-UART). If the extension
buttons fail, use "ESP-IDF: Open ESP-IDF Terminal" and run `idf.py` there.

### 5.2 First start: calibration dialog

Without a stored calibration the ESP32 starts a serial dialog in the monitor.
There is no evaluation until calibration is done. Details:
[components/calibration/README.md](../code/esp32/components/calibration/README.md).

1. Empty the tray (only the empty container on it) and press Enter. This sets
   the tare.
2. Place the reference weight and type its weight in grams, e.g. `7.5` or
   `7,5`. Allowed: 1 g to 100 g; recommended at least about 5 g, e.g. a
   1-euro coin (7.5 g) or a 2-euro coin (8.5 g).
3. The factor is shown. Type `y` to save or `q` to cancel.
4. The ESP32 saves to NVS, does a control measurement and restarts.

- `q` cancels at any prompt without saving.
- If NVS is full or outdated, the dialog offers to erase it only if you type
  `ERASE`. This also deletes the pre-shared key.

### 5.3 First start: PSK commissioning dialog

ESP32 and Raspberry Pi share one 256-bit pre-shared key (PSK). Generate it
once per device pair, e.g. on the Raspberry Pi:

```sh
openssl rand -hex 32
```

- Without a stored key the ESP32 starts the PSK dialog: type the 64 hex
  characters, then the ESP32 saves the key and restarts.
- To change an existing key, type `REPLACE` when asked; anything else keeps
  the stored key.
- `q` cancels.
- Put the **same** 64 characters into `psk_hex` of the Pi configuration
  (section 6).
- Never use an example key, and do not keep the key in shell history, tickets
  or chats.

Details:
[components/psk_commissioning/README.md](../code/esp32/components/psk_commissioning/README.md).

### 5.4 Normal start and what the LED means

Every start (power on or **EN** button):

1. Start-up log message with the firmware version.
2. **LED self-test: red → green → blue.**
3. Calibration and PSK are loaded from NVS (the dialogs only appear if they
   are missing).
4. The ESP32 logs its own BLE address, e.g.
   `BLE address XX:XX:XX:XX:XX:XX (public)`. You need it for `ble_address` in
   the Pi configuration.
5. It advertises and waits for the Pi. After 3 windows of 5 s without schedule
   and time, the red LED flashes ("no schedule").

| LED | Meaning |
|---|---|
| green | weight matches the expected weight after the intake (taken, also late) |
| off | inside an intake window and not yet taken; or day ended with all doses taken |
| red | wrong amount, missed dose, or removal outside an intake window |
| blue | wrong amount, but the deviation is smaller than one tablet (fixed 100 mg) |
| red flashing | no evaluation: wrong filling, sensor fault, no schedule or no valid time |

### 5.5 Recalibration (procedure that worked on 2026-12-09)

In the ESP-IDF terminal in `code/esp32` (replace `COMx` with your port):

```powershell
idf.py -p COMx erase-flash
idf.py -p COMx flash monitor
```

1. Calibration dialog: put **the empty cup that you will use later** on the
   tray and press Enter (tare = empty cup).
2. Put the reference weight into the cup and type its weight in grams. We
   used 2 x 1-euro coin = `15` g.
3. Check the factor: with our load cell it is around **17660 counts/g**
   (17660.867 on 2026-12-09). Type `y` to save.
4. PSK dialog: type the same 64 hex characters as `psk_hex` in `device.json`.
5. Exit the monitor with `Ctrl+]`.

- `erase-flash` also deletes the PSK, so the PSK dialog follows.
- If you type a weight without putting the reference weight on the tray, the
  factor is far too small (example from our test: 6.1 counts/g). Type `q`
  and repeat.
- Do not move the cup after the calibration; after transport check the
  weight and recalibrate if needed (see K5 in
  [docs/hardware-test-plan.md](hardware-test-plan.md#known-issues-hardware-test-2026-12-09)).

---

## 6. Raspberry Pi gateway

Details: [code/raspberry-pi/README.md](../code/raspberry-pi/README.md) and
[src/gateway/README.md](../code/raspberry-pi/src/gateway/README.md).

### 6.1 Operating system and packages

1. Flash the microSD card with **Raspberry Pi Imager** (this is how we did it):
   - Device: **Raspberry Pi 4**.
   - Operating system: **Ubuntu Server 26.04.1 LTS (64-bit)**.
   - Storage: your microSD card (all data on it is erased).
   - OS customisation: set your own hostname, user name and password, enable
     **SSH**, and enter your Wi-Fi network (SSID, password, country) unless
     you use Ethernet. Do not reuse our values; choose your own.

   Then insert the card, boot the Pi and log in over SSH.
2. Install the packages from section 3 (`sudo apt install ...`).
3. Check the time service. The gateway relies on chrony with NTS-authenticated
   sources; keep the default configuration:

   ```sh
   systemctl is-active chrony          # active (systemd-timesyncd stays inactive)
   sudo chronyc -N authdata            # Mode must be NTS for every source
   ```

### 6.2 Build

From the repository root:

```sh
cmake -S code/raspberry-pi -B code/raspberry-pi/build
cmake --build code/raspberry-pi/build
```

### 6.3 Telegram bot and chat ID

**Create your own bot and use your own chat ID.** Our bot token and chat ID
are not handed over and must not be reused.

1. In Telegram, open a chat with `@BotFather`, send `/newbot` and follow the
   steps (name and user name of the bot). BotFather replies with the **bot
   token** of the form `<digits>:<letters, digits, _ or ->`. Keep it secret.
2. Open a chat with your new bot and send it any message (for a group:
   add the bot to the group and send a message there).
3. Open `https://api.telegram.org/bot<TOKEN>/getUpdates` in a browser
   (replace `<TOKEN>` with your token) and read `message.chat.id` in the
   reply. It contains digits, with a leading `-` for groups. If the result is
   empty, send another message to the bot and reload.
4. Put the token into `telegram.bot_token` and the chat ID into
   `telegram.chat_id` of `device.json` (section 6.4).

The URL contains the token: do not share it or paste it into tickets or
chats. Use a test bot and never put real medication names into it.

### 6.4 Configuration file `device.json`

Copy the example and replace **every** placeholder (the placeholders are
rejected on purpose):

```sh
cp code/raspberry-pi/config/device.example.json ~/device.json
```

| Member | What to put in | Rule (from [src/config/README.md](../code/raspberry-pi/src/config/README.md)) |
|---|---|---|
| `ble_address` | The address the ESP32 logs at start-up (section 5.4) | `XX:XX:XX:XX:XX:XX`; `00:...` and `FF:...` are rejected |
| `psk_hex` | The same key as typed on the ESP32 | Exactly 64 hex characters; trivial keys are rejected |
| `telegram.bot_token` | Token from BotFather | |
| `telegram.chat_id` | Chat ID | Digits, optional leading `-` |
| `medications[]` | `id`, `name`, `tablet_weight_g` (grams, e.g. `0.25`) | Unique ids |
| `intakes[]` | `time` (`"HH:MM"`, Austrian local time) and `medications` (`id`, `quantity`) | See below |

Rules for the schedule (checked by
[src/schedule/README.md](../code/raspberry-pi/src/schedule/README.md)):

- Each intake has a **1 h window** starting at its time.
- Windows **must not overlap**, must not pass midnight and **must not touch
  02:00–03:00** (daylight saving time switch).
- At most 16 intakes; at most 100 g per day in total.
- The target weight of each intake is quantity × tablet weight, calculated on
  the Pi.

**Non-ASCII characters (umlauts):** the file is parsed as strict JSON. Write
every non-ASCII character as a `\uXXXX` escape, e.g.
`"name": "Vitamin D Pr\u00e4parat"`; this works on every platform. Raw
umlauts behave differently depending on the platform: on x86 hosts (WSL, CI)
they make the file invalid and the gateway stops at start-up without a
Telegram warning; on the Raspberry Pi (arm64) they are accepted. Do not rely
on either; use the escapes (see
[code/raspberry-pi/README.md](../code/raspberry-pi/README.md)).

**Permissions:** the file must be owned by the user that runs the gateway and
must have no permissions for group and others:

```sh
chmod 600 ~/device.json
```

Never commit `device.json` (it is listed in `.gitignore`).

### 6.5 Start the gateway

```sh
./code/raspberry-pi/build/medication_dispenser_gateway ~/device.json ~/last_valid_time
```

- The second argument is the file for the last valid time. It is used for the
  Telegram certificate check before the first NTP synchronisation and is
  created if missing.
- Stop the gateway with `Ctrl+C` or `SIGTERM`; the last valid time is saved.
- On the console you should see the start-up message,
  "Authenticated connection to the dispenser" and
  "Schedule and time sent to the dispenser".

**User account:** in our end-to-end test (2026-12-07) we started the gateway
**as root with `sudo`**. We recommend instead:

- a dedicated, non-root service account that is a member of the group
  `bluetooth` and owns `device.json` (mode 600);
- starting it after `time-sync.target` (for example `After=time-sync.target`
  and `Wants=time-sync.target` in a systemd unit, see
  [src/time_sync/README.md](../code/raspberry-pi/src/time_sync/README.md)).

There is no systemd unit in the repository.

**Running as a non-root user in group `bluetooth`: verified on the device
on 2026-12-09** (authenticated connection, schedule sent). Set-up (replace
`dispenser` with your user name):

```sh
sudo adduser dispenser
sudo usermod -aG bluetooth dispenser
sudo cp ~/device.json /home/dispenser/device.json
sudo chown dispenser:dispenser /home/dispenser/device.json
sudo chmod 600 /home/dispenser/device.json
sudo -u dispenser -i       # log in as the new user (no sudo for the gateway)
/path/to/repository/code/raspberry-pi/build/medication_dispenser_gateway \
    ~/device.json ~/last_valid_time
```

- Result: the gateway starts and connects to the ESP32
  ("Authenticated connection to the dispenser").
- If the BlueZ D-Bus access is denied, check which users or groups the D-Bus
  policy `/etc/dbus-1/system.d/bluetooth.conf` allows.

- After the day end, restart the gateway before pressing EN (K1 in
  [docs/hardware-test-plan.md](hardware-test-plan.md#known-issues-hardware-test-2026-12-09)).

---

## 7. A first test day

The detailed checklist with pass criteria and status is
[docs/hardware-test-plan.md](hardware-test-plan.md).

### 7.1 Demo procedure (worked on 2026-12-09)

1. In `device.json`: one medication with `"tablet_weight_g": 7.50`, one
   intake with `"quantity": 2` and `time` = the current laptop time plus
   3-5 minutes (local time; it is the start of the 1 h window).
2. Put 2 x 1-euro coin into the cup that is fixed on the scale (the cup used
   for the calibration).
3. Start the gateway first, then press **EN** on the ESP32.
4. ESP32: LED self-test, short red flashing (waiting for schedule and
   filling check), then **green**. Green before the window means "the weight
   matches the expected weight now".
5. Do not touch the coins before the intake time.
6. At the intake time: LED **off** and a Telegram reminder with name and
   quantity.
7. Remove one coin: **red** LED and Telegram warning "wrong amount"
   ("falsche Menge").
8. Remove the second coin: **green** LED, no Telegram message.

The timer starts at gateway start: an intake time that is already past when
the gateway starts gets no reminder (K6).

### 7.2 Further scenarios

| Step | What to do | What you should see |
|---|---|---|
| 1. Start | Start the gateway; place the filled container; press EN on the ESP32 | ESP32: self-test red → green → blue. Pi: "Authenticated connection to the dispenser", "Schedule and time sent". ESP32: "Schedule and time received" |
| 2. Filling check | First with a wrong amount (e.g. empty), then the correct daily total | Wrong: red flashing, one Telegram warning "nicht die richtige Tagesmenge", recheck every 10 s. Correct: log "Filling correct: table registered, evaluation started", LED green before the first window |
| 3. Reminder | Wait for the intake time | Telegram reminder exactly at the intake time with names and quantities only; LED off inside the window |
| 4. Take the dose | Remove exactly the dose inside the window | LED green after a few seconds (a stable weight needs 5 readings, about 5 s) |
| 5. Wrong amount | Remove too much, or a weight smaller than one tablet | Red (or blue for less than 100 mg deviation), Telegram "falsche Menge"; back to green when corrected |
| 6. Removal outside a window | Remove a tablet between two windows | Red, Telegram "zu einer falschen Zeit entnommen". Use objects below 5 g each: a removal above 5 g outside a window is also a sensor fault (K3) |
| 7. Sensor fault | Unplug the HX711 DT wire, reconnect after 30 s | Red flashing, Telegram sensor-fault warning, recheck every 10 s; after reconnecting the LED returns, the cleared fault is only logged on the Pi |
| 8. Connection loss | Stop the gateway (or press EN) | ESP32 keeps evaluating (autonomous mode) and buffers reports; Pi: "nicht erreichbar" after 2 min without heartbeat, reconnect every 5 s, buffered reports delivered |
| 9. Day end | Let the last window end | Last dose taken: LED off. Missed: red LED and Telegram "Dosis nicht eingenommen". Then DAY_END, BLE closed, deep sleep. The red LED stays on during deep sleep if the last dose was missed. Only **EN** wakes the ESP32; restart the gateway before pressing EN (K1) |

Steps 3-6 and 9 (taken, wrong amount, unscheduled removal, missed last
dose, day end with the Pi, LED hold in deep sleep, wake-up only on EN) passed
on the hardware on 2026-12-09. Known issues K1-K8 of that test are in the
[hardware test plan](hardware-test-plan.md#known-issues-hardware-test-2026-12-09).

A stable weight is required before anything is evaluated: hold still and
wait a few seconds after placing or removing something.

---

## 8. Host tests and checks in WSL

All checks that need no hardware run on the host (WSL Ubuntu or the CI).
They also test the ESP32 logic with mocks. Details: root
[README](../README.md#host-tests-and-checks) and
[code/raspberry-pi/test/README.md](../code/raspberry-pi/test/README.md).

```sh
# normal build and all host tests
cmake -S code/raspberry-pi -B code/raspberry-pi/build
cmake --build code/raspberry-pi/build
ctest --test-dir code/raspberry-pi/build --output-on-failure

# everything the CI runs: strict -Werror build, interop test,
# loopback test, all CTests including the MISRA screening
bash code/tests/run_host_checks.sh

# only the MISRA screening and the deviation list
ctest --test-dir code/raspberry-pi/build -R misra_c_screening --output-on-failure
ctest --test-dir code/raspberry-pi/build -R misra_deviation_list --output-on-failure
```

- `secure_channel_interop_tests`: ESP32 crypto code (mbedTLS) against the
  Pi code (OpenSSL).
- `loopback_tests`: gateway and ESP32 logic talk to each other on the host.
- The MISRA screening (cppcheck addon) fails on Mandatory findings and lists
  Required/Advisory findings. It covers only a subset of MISRA C; deviations
  are in [docs/misra-deviations.md](misra-deviations.md).
- MISRA screening of the ESP32 build (on Windows, in the ESP-IDF PowerShell):
  see the root README, "Static analysis".

GitHub Actions workflows (`.github/workflows/`):

| Workflow | What it does |
|---|---|
| `host-checks.yml` ("Host tests and checks") | Runs `code/tests/run_host_checks.sh` on every push and pull request to `main` in an Ubuntu 26.04 container and keeps the MISRA report as an artifact. The ESP32 firmware itself is not built |
| `security-scan.yml` ("Security scan") | Generates SBOMs, known vulnerabilities (CVE) and Cppcheck findings for both devices, used for the Extended Security Document; see [code/tests/security/README.md](../code/tests/security/README.md) |

---

## 9. Troubleshooting

### Gateway log lines and their meaning

The gateway log contains no digits or details on purpose (Requirement 4.4),
so it does not say which result or fault occurred. The details are in the
Telegram message and in the ESP32 serial monitor. Log timestamps are **UTC**
(suffix `Z`); intake times in `device.json` are local time and the
**start** of the 1 h window.

| Log line | Meaning |
|---|---|
| Authenticated connection to the dispenser | Secure channel to the ESP32 established (PSK and ECDHE) |
| Schedule and time sent to the dispenser | Schedule and current time transferred after the connection |
| Schedule and time could not be sent | Transfer after the connection failed; restart the gateway, then press EN (K2) |
| Result received from the dispenser | The ESP32 reported an intake result (taken, wrong amount, missed, unscheduled removal); see Telegram / ESP32 monitor |
| Fault reported by the dispenser | The ESP32 reported a fault (e.g. sensor fault, wrong filling) |
| Fault cleared by the dispenser | The fault is gone; no Telegram message |
| Warning queued for Telegram | A warning text is waiting in the Telegram queue |
| Intake reminder queued for Telegram | The reminder for an intake time is waiting in the Telegram queue |
| Day end reported by the dispenser | The ESP32 finished the day (DAY_END); heartbeat monitoring stops. Restart the gateway before the next EN (K1) |
| No heartbeat from the dispenser | No heartbeat for 2 min: Telegram "nicht erreichbar", reconnect every 5 s |
| Dispenser disconnected: reconnecting | The authenticated session ended; the gateway reconnects |
| Bluetooth error: reconnecting | A BLE attempt failed; at start-up, while the ESP32 is not yet advertising, this is normal |

### Problems and fixes

These are real problems from our work. The known issues of the hardware test
of 2026-12-09 (K1-K8) are described in detail in
[docs/hardware-test-plan.md](hardware-test-plan.md#known-issues-hardware-test-2026-12-09).

| Problem | Cause and fix |
|---|---|
| LED self-test shows green first, colours are wrong | The R/G labels of the KY-009 are swapped. Wire by actual colour (GPIO 25 red, 26 green, 27 blue); do not change the code |
| Repeated or random sensor faults (red flashing, Telegram warning) | HX711 wiring: DT must be on GPIO 33 and SCK on GPIO 32; loose breadboard contacts of the load-cell wires caused intermittent faults in our test. Use firm connections |
| Changes in `device.json` (schedule) have no effect | The ESP32 takes the schedule only at its **first connection of the day**; after a reconnect it takes only the time. Restart the gateway and press **EN** on the ESP32 |
| Gateway stops at start-up without a Telegram message | Invalid device part of the configuration: raw umlauts on an x86 host (on the Pi they are accepted; always use `\uXXXX`), placeholders left, wrong address/key/token format, or wrong file permissions/owner. Without a valid token no warning can be sent |
| Telegram warning "Konfiguration fehlt oder ist fehlerhaft" | The schedule part is invalid, e.g. overlapping windows, a window touching 02:00–03:00 or passing midnight, unknown medication id. BLE is not started |
| Correct filling is not accepted / a correct intake is rated "wrong amount" | The tolerance is a fixed **50 mg** (`DOSING_TOLERANCE_MILLIGRAMS` in `code/esp32/components/dosing/dosing.h`). This is very tight for the prototype mechanics (load cell fixed with tape, calibration with one coin). Mount the load cell firmly and calibrate with a heavier reference; changing the tolerance is an open team decision (see [docs/tasklist.md](tasklist.md), "Open decisions"; noise measured on 2026-12-09: K5) |
| Gateway does not start: configuration rejected | `device.json` must belong to the user running the gateway and must have no group/other permissions (`chmod 600`) |
| ESP32 build error `host/ble_att.h: No such file or directory` | Delete `code/esp32/sdkconfig`, run `idf.py fullclean` |
| ESP32 never reaches the evaluation, red flashing after start | No schedule/time from the Pi: check that the gateway runs, the time is synchronised (`chronyc`), `ble_address` and `psk_hex` match the ESP32 |
| After a day end, the ESP32 is woken with EN but the gateway does not connect (no "Dispenser disconnected" in the log) | Known issue K1: the gateway stays in the old session after DAY_END. Restart the gateway, then press EN |
| "Schedule and time could not be sent" right after the connection | Known issue K2 (cause not confirmed). Start the gateway first, then press EN |
| Unscheduled removal also gives a sensor fault (red flashing) | Known issue K3: a change above 5 g outside a window is a sensor fault by design (Requirement 2.4). Use test objects below 5 g each |
| Many identical Telegram warnings in a row | Known issue K4: a persisting fault is reported and cleared about every 15 s, and buffered reports are sent one by one after a reconnect. Remove the cause (e.g. put the cup back that was used as tare) |
| LED flips between green and blue (or red/blue) without anything being removed | Known issue K5: noise of the prototype (50-100 mg) is in the range of the 50 mg tolerance. Do not move the cup, avoid vibrations, recalibrate with the cup used later (section 5.5) |
| No reminder for an intake | Known issue K6: an intake whose time was already past when the gateway started gets no reminder. Start the gateway before the intake time |
| The Raspberry Pi hangs (only the red LED, no network) | Happened once in our test; a power cycle fixed it. Use a proper 5 V / 3 A power supply |
| Warning "Der Medikamentenspender ist nicht erreichbar" at night | Should not happen after a normal day end (DAY_END stops the monitoring). If the ESP32 was reset or lost power during the day, this warning is expected |

---

## 10. Where to read more

| Document | Content |
|---|---|
| [docs/design/start.pdf](design/start.pdf) | Design Document (final, not to be changed): requirements, flowcharts, architecture, hazards, threats |
| [docs/traceability.md](traceability.md) | Every requirement → code → tests; all documented deviations at a glance |
| [docs/hardware-test-plan.md](hardware-test-plan.md) | Hardware test checklist and what is still **open** on the hardware |
| [docs/tasklist.md](tasklist.md) | All tasks, end-to-end test results (task 27), open decisions |
| [docs/misra-deviations.md](misra-deviations.md) | MISRA deviations and open screening findings |
| [docs/security/Extended_Security_Document_Gruppe5.pdf](security/Extended_Security_Document_Gruppe5.pdf) | Extended Security Document: SBOM, vulnerabilities, static analysis, STRIDE |
| [docs/crypto-review.md](crypto-review.md) | Review package for the secure channel and its known limitations |
| [code/protocol/SECURE_CHANNEL.md](../code/protocol/SECURE_CHANNEL.md) | BLE wire contract: handshake, encryption, message types, fragmentation |
| [docs/code-style.md](code-style.md) | Coding rules (MISRA C) |
| [docs/audit-logs/prompts.md](audit-logs/prompts.md) | Documentation of the language-model use |
