#ifndef APP_LOG_H
#define APP_LOG_H

/*
 * Logging of the ESP32 (task 5). Callers never format and never wait: a
 * message (fixed text, optional integer code) is checked by the health-data
 * filter (app_log_entry.h), copied into a static queue without blocking and
 * printed by a logging thread with the lowest priority through the ESP-IDF
 * logging functions ("I (<ms since boot>) <module>: <text>"). A full queue
 * drops the message and counts it; the logging thread reports the count.
 * Before app_log_init() and if the thread could not be started, every call
 * returns at once and the application runs without logging.
 *
 * The API is deliberately not variadic (MISRA C:2012 Rule 17.1, as in the
 * Raspberry Pi logging module). The code of the *_code() functions is meant
 * for status/error codes and counters, never for doses, weights or times.
 *
 * Design Document, Chapter 2, Sections 2.1 (system start and logging) and
 * 2.3 (Table 2), Chapter 5, Section 5.1 (Threat 3), and Chapter 6,
 * Section 6.2, Requirement 4.4, and Section 6.3, Requirements 5.1 to 5.4.
 */

#include <stdbool.h>
#include <stdint.h>

#include "app_log_entry.h"

/* Queue entries (group decision: 16). */
#define APP_LOG_QUEUE_LENGTH 16U
/* Priority of the logging thread: "low" in Table 2. */
#define APP_LOG_TASK_PRIORITY 2U
/* Stack of the logging thread in bytes (ESP-IDF unit). */
#define APP_LOG_TASK_STACK_BYTES 3072U

/*
 * Create the queue and the logging thread and queue the start-up message
 * "Firmware started, version <version>" under module as the first line.
 * Call once, first thing in app_main(). Returns false if the thread could
 * not be started (logging stays off, Requirement 5.4).
 * Design Document, Chapter 6, Section 6.3, Requirements 5.3 and 5.4.
 */
bool app_log_init(const char *module, const char *version);

/*
 * Queue a message at info, warning or error level. Never blocks.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4, and Section
 * 6.3, Requirements 5.2 and 5.4.
 */
void app_log_info(const char *module, const char *message);
void app_log_warn(const char *module, const char *message);
void app_log_error(const char *module, const char *message);

/*
 * Queue a message with an integer code ("<message> (code <code>)"), e.g. an
 * esp_err_t, a result code or a counter. Never blocks.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4, and Section
 * 6.3, Requirements 5.2 and 5.4.
 */
void app_log_info_code(const char *module, const char *message, int32_t code);
void app_log_warn_code(const char *module, const char *message, int32_t code);
void app_log_error_code(const char *module, const char *message, int32_t code);

/*
 * Queue the own BLE address at info level (the only exception from the
 * digit rule; needed for the Raspberry Pi configuration). Never blocks.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.4 and 4.8.
 */
void app_log_ble_address(const char *module, const uint8_t address[APP_LOG_ADDRESS_SIZE],
                         bool public_address);

/*
 * Wait at most timeout_ms until every queued message has been printed
 * (before deep sleep or a restart). Returns true if the queue is empty and
 * the thread idle, false on a timeout or if logging is off.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7, and Section
 * 6.3, Requirement 5.4.
 */
bool app_log_flush(uint32_t timeout_ms);

/*
 * Number of messages dropped because the queue was full (since start).
 * Design Document, Chapter 6, Section 6.3, Requirement 5.4.
 */
uint32_t app_log_dropped_count(void);

#endif
