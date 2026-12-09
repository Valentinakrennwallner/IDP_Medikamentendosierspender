# Configuration example

`device.example.json` shows the shape of the gateway configuration file
(see `../src/config/README.md` for the device settings and
`../src/schedule/README.md` for the schedule). Copy it, fill in the real
values and set the mode to 600 (`chmod 600 device.json`); the gateway
refuses a file that the group or others can read.

## Non-ASCII characters

The file is parsed in strict JSON mode. Write every character outside
ASCII, for example an umlaut in a medication name, as a `\uXXXX` escape;
this works on every platform:

```json
{ "id": "vitamin-d", "name": "Vitamin D Pr\u00e4parat", "tablet_weight_g": 0.25 }
```

Common escapes: `\u00e4` ä, `\u00f6` ö, `\u00fc` ü, `\u00c4` Ä, `\u00d6` Ö,
`\u00dc` Ü, `\u00df` ß.

Raw (unescaped) umlauts depend on the platform (json-c tests for control
characters on the plain `char` value): on x86 hosts (signed `char`) they
make the whole file invalid, so the gateway does not start and sends no
Telegram warning, because the bot token is read from the same file; on the
Raspberry Pi (arm64, unsigned `char`, verified with json-c 0.18) they are
accepted. Always use the escapes. JSON has no comments, so this note is kept here
instead of in the example file.
