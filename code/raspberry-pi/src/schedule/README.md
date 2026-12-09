# Schedule module

Implements the intake schedule part of the "Intake schedule and time control"
module (Design Document, Chapter 2, Section 2.1, safety module 4) and
Requirements 1.5, 1.9-1.11 and 4.6. Tested on the host (`schedule_tests`).

- `schedule_load()` opens the configuration file without following symbolic
  links, requires a regular file owned by the user the gateway runs as, with
  no permissions for group and others (Requirement 4.6; mode 600 and
  stricter modes such as 400 are accepted, any group or other bit is
  rejected, the owner bits are not checked), and parses it. On any error the schedule is cleared and
  must not be sent to the ESP32; the caller sends the Telegram alert
  (Requirement 1.10; `main_load_schedule()` in `src/main.c` posts
  "invalid configuration"). A missing or unreadable file is already
  rejected by `device_config_load()` before, and the gateway then stops
  without a warning (no bot token; documented deviation in
  `src/gateway/README.md`).
- `schedule_parse()` validates the `medications` and `intakes` members of the
  configuration (see `config/device.example.json`); other members are ignored.
  The target weight of each intake is the sum of quantity x tablet weight
  (Requirement 1.10). Intakes are sorted by time.
- `schedule_build_startup()` fills the intake times and target weights sent to
  the ESP32 (Requirement 1.5).
- `schedule_check_due()` reports an intake whose time lies in
  `(previous, now]`, also across midnight. It is the function named in
  Chapter 2, Section 2.1 and is tested (`schedule_tests`), but the gateway
  does not use it: the reminders come from `reminder_tracker_next_due()` in
  `src/gateway/reminder_tracker.c` (see "Reminders").
- `schedule_format_reminder()` builds the reminder text with only the names
  and quantities, e.g. `Erinnerung: Bitte jetzt einnehmen: 2x Medikament A,
  1x Medikament B` (Requirements 1.11, 4.5).

## Validation rules

A configuration is rejected if any of these is violated:

- 1-16 medications with unique, non-empty ids and names (no control
  characters), tablet weight > 0 g (rounded to whole milligrams).
- 1-16 intakes with time `HH:MM`, 1-8 medications each, known ids, integer
  quantity 1-100, no medication twice in one intake.
- 1 h intake windows must not overlap or extend past midnight (same rule as
  the ESP32 `dosing` module, which would otherwise reject the schedule).
- No 1 h intake window may overlap the hour of the summer/winter time
  switch, 02:00-03:00 Austrian local time: an intake time `t` is rejected if
  01:00 < `t` < 03:00. 01:00 (window 01:00-02:00) and 03:00 are accepted,
  01:01 to 02:59 are rejected. On the summer-time day that hour does not
  exist on the ESP32 clock (the window would be shortened), on the
  winter-time day it is passed twice (the window would be evaluated twice).
  The rule applies every day, because the schedule is the same every day.
- Daily total at most 100 g (load cell capacity).

The file is parsed in json-c strict mode. Write names with umlauts with
JSON escapes, e.g. `"Pr\u00e4parat"` for "Präparat"; the reminder then
contains the UTF-8 text. This works on every platform. Unescaped non-ASCII
bytes depend on the platform: json-c tests for control characters on the
plain `char` value, so they are rejected where `char` is signed (x86 hosts)
and accepted where it is unsigned (arm64, the Raspberry Pi; verified with
json-c 0.18). See `code/raspberry-pi/README.md`.

## Reminders

- The gateway decides when a reminder is due with
  `reminder_tracker_next_due()` (`src/gateway/reminder_tracker.c`). It
  converts the synchronised Unix time into Austrian local time, searches the
  intake times of this module's `schedule_t` itself and reports each intake
  time once, also across midnight and after an NTP correction back in time
  (Requirement 1.11; `reminder_tracker_tests`). It does not call
  `schedule_check_due()`.
- Deviation (not used in production): Chapter 2, Section 2.1 names
  `schedule_check_due()` for this check. The function exists with an
  injected clock (previous and current local time of day) and is covered by
  `schedule_tests`, but production uses `reminder_tracker_next_due()`,
  because it also keeps the local day and handles time running back.
- Sending is a callback: the gateway queues the text with `notifier_post()`;
  the notifier thread sends it with the injected send function
  (`main_send_telegram()` in `main.c`, which calls `telegram_send_message()`).
- Minimal content (Requirement 4.5): the fixed prefix, then quantity and
  name of each medication; no time, weight or id. The longest possible
  reminder (8 medications, quantity 100, 63-character names, 593 bytes)
  fits the notifier queue entry (`NOTIFIER_TEXT_CAPACITY`, 768 bytes)
  (`schedule_tests`).

## Dependencies and notes

- JSON parsing uses json-c (https://github.com/json-c/json-c). Install
  `libjson-c-dev` on the Raspberry Pi. json-c allocates memory internally;
  parsing happens once at start-up, outside the safety-critical runtime path.
- Times are seconds since **local** midnight. A caller of
  `schedule_check_due()` must convert the NTP (UTC) system time to local
  time first (`reminder_tracker_next_due()` does this itself).
- Local time is **Austrian time (CET/CEST)**. The ESP32 converts the received
  Unix time with the same rule (`code/esp32/components/wall_clock`), so the
  intake times in the configuration file must be Austrian local time too.
- `schedule_load()` uses a static buffer and is not reentrant; call it once at
  start-up. The buffer is cleared afterwards.
- The minimum tablet weight per intake is calculated but not yet sent to the
  ESP32 (would require a start-up message format change).
- cppcheck MISRA screen: Rule 21.1 (`_POSIX_C_SOURCE`) is a documented
  deviation; Rule 22.10 at `read()` is a false positive (POSIX `read()` sets
  `errno`); Rule 8.7 (advisory) because `schedule_parse()` is public for tests.
