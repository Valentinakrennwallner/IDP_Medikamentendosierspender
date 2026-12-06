#ifndef DOSE_TASK_H
#define DOSE_TASK_H

/*
 * Dose-evaluation thread of the ESP32 (task 21): filling check, table of
 * expected weights, evaluation of every stable weight, LED, RESULT and
 * FAULT reports, and the day end. The logic is in components/dose_monitor.
 * Design Document, Chapter 2, Sections 2.1 and 2.3 (Table 2, priority
 * high), Chapter 3, and Chapter 6, Section 6.1, Requirements 1.6 to 1.8 and
 * 2.9 to 2.13.
 */

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "startup_message.h"

/*
 * Source of the day's schedule: copy it to entries and return true once it
 * is available (in production app_ble_get_startup_schedule()).
 */
typedef bool (*dose_task_schedule_fn)(startup_schedule_entry_t *entries,
                                      size_t entry_capacity,
                                      size_t *entry_count);

/*
 * Start the dose-evaluation thread with the given schedule source. Call
 * once, after weight_task_start() and app_led_init(). Design Document,
 * Chapter 2, Section 2.3 (Table 2), and Chapter 3 (ESP32 flowchart).
 */
esp_err_t dose_task_start(dose_task_schedule_fn get_schedule);

#endif
