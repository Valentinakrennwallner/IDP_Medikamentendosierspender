# Device configuration module

Reads the device settings of the gateway from the configuration file
(`config/device.example.json` shows the shape): the Bluetooth address of the
ESP32, the pre-shared key and the Telegram bot credentials (Design Document,
Chapter 6, Section 6.2, Requirements 4.6, 4.7 and 4.8). The intake schedule in
the same file is read separately by `schedule_load()`. Tested on the host
(`device_config_tests`).

- `device_config_load()` opens the file without following symbolic links and
  requires a regular file owned by the user the gateway runs as, with no
  permissions for group and others (Requirement 4.6), like
  `schedule_load()`. Mode 600 is accepted, and so are stricter modes such as
  400; any group or other bit is rejected. The owner bits themselves are not
  checked. The read buffer, which holds the
  key and the token, is cleared afterwards.
- `device_config_parse()` checks the members and ignores all others:

| Member | Rule |
|---|---|
| `ble_address` | `XX:XX:XX:XX:XX:XX` (hex), stored in upper case; `00:00:00:00:00:00` (placeholder) and `FF:FF:FF:FF:FF:FF` are rejected |
| `psk_hex` | exactly 64 hex characters (32 bytes); keys with all bytes equal or counting up/down by one are rejected, the same rule as `persistence_psk_is_acceptable()` on the ESP32 |
| `telegram.bot_token` | `<digits>:<letters, digits, _ or ->`, at most 128 characters |
| `telegram.chat_id` | digits with an optional leading `-`, at most 20 digits |

- On any error the output structure is cleared, so no partial key or token
  remains. The placeholders of the example file are rejected, so the example
  cannot be used by mistake.
- `device_config_clear()` overwrites the structure through a volatile
  pointer; call it when the values are no longer needed.

Never log a member: the address is configuration text and the key and token
are secrets (Requirement 4.4; the logging filter cannot recognise them).

A new key can be generated on the Raspberry Pi with `openssl rand -hex 32`;
the same 64 characters are entered on the ESP32 during PSK commissioning.

Notes:

- `_POSIX_C_SOURCE` is set for this file in `CMakeLists.txt`, not with a
  `#define` in the source (MISRA C:2012 Rule 21.1).
- MISRA screen: Rule 22.10 at `errno` after `read()` is the false positive
  also listed for `time_sync.c` and `logging.c` in `docs/misra-deviations.md`;
  Rule 8.7 (advisory) until `main()` calls the module (task 27, step 4);
  Rule 5.9 (advisory) for the `static` functions only because the file is
  compiled twice (gateway and test) and the screen sees both, as for
  `message_dispatch.c`.
- The secure file reading duplicates the one in `schedule_load()`. Both read
  the same file once at start-up; merging them would change the schedule
  module and is left for later.
- json-c allocates memory internally; parsing happens once at start-up,
  outside the safety-critical runtime path.
