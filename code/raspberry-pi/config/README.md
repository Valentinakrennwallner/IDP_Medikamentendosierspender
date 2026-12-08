# Configuration example

`device.example.json` shows the shape of the gateway configuration file
(see `../src/config/README.md` for the device settings and
`../src/schedule/README.md` for the schedule). Copy it, fill in the real
values and set the mode to 600 (`chmod 600 device.json`); the gateway
refuses a file that the group or others can read.

## Non-ASCII characters

The file is parsed in strict JSON mode and must contain only ASCII bytes.
Write every other character, for example an umlaut in a medication name,
as a `\uXXXX` escape:

```json
{ "id": "vitamin-d", "name": "Vitamin D Präparat", "tablet_weight_g": 0.25 }
```

Common escapes: `ä` ä, `ö` ö, `ü` ü, `Ä` Ä, `Ö` Ö,
`Ü` Ü, `ß` ß. A raw umlaut makes the gateway reject the whole file at
start-up; it does not start and sends no Telegram warning, because the bot
token is read from the same file. JSON has no comments, so this note is kept here
instead of in the example file.
