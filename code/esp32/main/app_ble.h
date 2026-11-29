#ifndef APP_BLE_H
#define APP_BLE_H

/*
 * Application BLE thread of the ESP32 (task 18, steps B and C): starts the
 * BLE secure transport, runs the start-up connection logic
 * (components/startup_session) in its own thread with priority "medium"
 * (Table 2), sets the clock from the STARTUP message, keeps the schedule
 * for the dose evaluation, reports FAULT "no time" and sends the buffered
 * reports after the connection is established and before it is ended.
 * Heartbeat, reconnect handling and sending new reports while connected
 * follow in task 19.
 * Design Document, Chapter 2, Sections 2.1 and 2.3, Chapter 3 (ESP32
 * flowchart), and Chapter 6, Section 6.1, Requirements 1.4, 1.5, 1.7, 3.1,
 * 3.2 and 3.3.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "secure_channel.h"
#include "startup_message.h"

/*
 * Start the BLE thread and the secure transport with the commissioned key
 * (the caller erases its copy afterwards). Returns false if the thread or
 * the transport cannot be started; the red LED then flashes (no schedule,
 * Requirement 3.3). Call once, after app_led_init(). Design Document,
 * Chapter 6, Section 6.1, Requirements 3.1 and 3.3, and Section 6.2,
 * Requirement 4.7.
 */
bool app_ble_start(const uint8_t psk[SECURE_CHANNEL_PSK_SIZE]);

/*
 * True while an authenticated connection to the Raspberry Pi exists.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
bool app_ble_is_connected(void);

/*
 * Close the BLE connection for good before deep sleep: no further
 * advertising, session and key erased. Design Document, Chapter 6,
 * Section 6.1, Requirement 1.7.
 */
void app_ble_close(void);

/*
 * Copy the schedule of the first valid STARTUP message (entry order of the
 * message) for the filling check and the table of expected weights
 * (task 21). Returns false and writes nothing before a valid STARTUP, with
 * too little capacity or on a missing argument. Design Document, Chapter 6,
 * Section 6.1, Requirements 1.5, 2.9 and 2.11.
 */
bool app_ble_get_startup_schedule(startup_schedule_entry_t *entries,
                                  size_t entry_capacity,
                                  size_t *entry_count);

#endif
