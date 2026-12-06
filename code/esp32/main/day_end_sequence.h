#ifndef DAY_END_SEQUENCE_H
#define DAY_END_SEQUENCE_H

/*
 * End-of-day sequence of the ESP32 after the check of the last intake
 * window: LED, missed-dose and DAY_END reports, waiting for the reports to
 * be sent, closing BLE and deep sleep until the reset button (EN).
 * Design Document, Chapter 2, Section 2.2 (rtc_gpio_hold_en(),
 * esp_deep_sleep_start()), Chapter 3 (ESP32 flowchart), and Chapter 6,
 * Section 6.1, Requirements 1.6 and 1.7.
 */

#include "day_end.h"

/*
 * Run the end-of-day sequence for the given outcome. The caller must have
 * stopped the measurements before. Never returns: the ESP32 sleeps until
 * the reset button (EN) is pressed, which starts a new day.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 1.6 and 1.7.
 */
void day_end_sequence_run(const day_end_outcome_t *outcome);

#endif
