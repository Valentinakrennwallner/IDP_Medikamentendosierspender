# ESP32 tests

`weight_test.c` checks the HX711 driver (`components/weight`) against mocked
ESP-IDF GPIO, timer, and FreeRTOS headers in `mocks/`: the 25-pulse read,
24-bit sign decoding, the 24-bit limit values, the -5 g to 100 g range, the
5 g change limit outside an intake window, and the 200 ms conversion timeout.
It is built and run by the host CMake project in `../raspberry-pi`
(`weight_tests`), like the heartbeat client tests.

`mocks/esp_random.h` declares `esp_fill_random()` for the host build of the
mbedTLS secure channel backend used by `secure_channel_interop_tests` in
`../../raspberry-pi` (see `../../raspberry-pi/test/README.md`).

`dosing_test.c` exercises dose evaluation on the host (`dosing_tests`), and
`dosing_tolerance_test.c` verifies a non-default tolerance percentage
(`dosing_tolerance_tests`). Hardware-in-the-loop tests are still needed for
HX711, NVS, LED, BLE, and deep-sleep behavior.
