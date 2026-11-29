#ifndef APP_BLE_H
#define APP_BLE_H

/*
 * Interface of the application to the BLE connection, as far as the day
 * end needs it. Implemented in app_ble_stub.c on top of the BLE secure
 * transport (task 18, step A); the application BLE thread (task 18,
 * step C) replaces that file. The reports are sent by the BLE thread with
 * report_buffer_service_flush() (task 19).
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication), and
 * Chapter 6, Section 6.1, Requirements 1.7 and 3.2.
 */

#include <stdbool.h>

/*
 * True while an authenticated connection to the Raspberry Pi exists.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
bool app_ble_is_connected(void);

/*
 * Stop the heartbeat and reconnect attempts and close the connection to the
 * Raspberry Pi before deep sleep. Design Document, Chapter 6, Section 6.1,
 * Requirement 1.7.
 */
void app_ble_close(void);

#endif
