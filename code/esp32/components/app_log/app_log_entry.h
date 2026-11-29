#ifndef APP_LOG_ENTRY_H
#define APP_LOG_ENTRY_H

/*
 * Pure part of the ESP32 logging (task 5): the health-data filter and the
 * construction of one queue entry, without FreeRTOS or ESP-IDF, unit-tested
 * on the host (app_log_tests). The rules are the same as in the Raspberry
 * Pi logging module (code/raspberry-pi/src/logging):
 *
 * - module name: [a-z_], 1 to APP_LOG_MODULE_MAX_LENGTH characters;
 * - message: printable ASCII, 1 to APP_LOG_MESSAGE_MAX_LENGTH characters,
 *   no digits and no '%'. Without digits a message cannot contain intake
 *   times, doses or weights, and without '%' it cannot be a format string.
 *
 * A rejected message is replaced by "Log message rejected" (error level),
 * under the module name if it is valid, otherwise under "app_log".
 *
 * Design Document, Chapter 5, Section 5.1 (Threat 3), and Chapter 6,
 * Section 6.2, Requirement 4.4, and Section 6.3, Requirements 5.2 and 5.3.
 */

#include <stdbool.h>
#include <stdint.h>

#define APP_LOG_MODULE_MAX_LENGTH 15U
#define APP_LOG_MESSAGE_MAX_LENGTH 120U
#define APP_LOG_VERSION_MAX_LENGTH 31U
#define APP_LOG_ADDRESS_SIZE 6U

/* Log levels of Requirement 5.2. */
typedef enum
{
    APP_LOG_LEVEL_ERROR = 0,
    APP_LOG_LEVEL_WARN = 1,
    APP_LOG_LEVEL_INFO = 2
} app_log_level_t;

/* What the logging thread prints for an entry. */
typedef enum
{
    /* "<message>" */
    APP_LOG_KIND_TEXT = 0,
    /* "<message> (code <code>)" */
    APP_LOG_KIND_CODE = 1,
    /* "BLE address XX:XX:XX:XX:XX:XX (public|random)" (filter exception) */
    APP_LOG_KIND_ADDRESS = 2,
    /* "Firmware started, version <version>" (start-up message, Req. 5.3) */
    APP_LOG_KIND_VERSION = 3
} app_log_kind_t;

/* One queue entry (copied into the queue). */
typedef struct
{
    app_log_level_t level;
    app_log_kind_t kind;
    char module[APP_LOG_MODULE_MAX_LENGTH + 1U];
    /* Message text, or the version for APP_LOG_KIND_VERSION. */
    char message[APP_LOG_MESSAGE_MAX_LENGTH + 1U];
    int32_t code;
    uint8_t address[APP_LOG_ADDRESS_SIZE];
    bool public_address;
} app_log_entry_t;

/*
 * True for a module name of 1 to APP_LOG_MODULE_MAX_LENGTH characters from
 * [a-z_]. Design Document, Chapter 6, Section 6.3, Requirement 5.2.
 */
bool app_log_module_is_valid(const char *module);

/*
 * True for 1 to APP_LOG_MESSAGE_MAX_LENGTH printable ASCII characters
 * without digits and without '%'. Design Document, Chapter 6, Section 6.2,
 * Requirement 4.4.
 */
bool app_log_message_is_valid(const char *message);

/*
 * True for a software version of 1 to APP_LOG_VERSION_MAX_LENGTH printable
 * ASCII characters without '%' (digits allowed). Design Document,
 * Chapter 6, Section 6.3, Requirement 5.3.
 */
bool app_log_version_is_valid(const char *version);

/*
 * Fill *entry with a text or code message (kind APP_LOG_KIND_TEXT or
 * APP_LOG_KIND_CODE). An invalid module or message gives the replacement
 * "Log message rejected" at error level. Returns false if the message was
 * replaced, true otherwise; does nothing on a missing entry.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4, and Section
 * 6.3, Requirement 5.2.
 */
bool app_log_build_message(app_log_entry_t *entry,
                           app_log_level_t level,
                           const char *module,
                           const char *message,
                           app_log_kind_t kind,
                           int32_t code);

/*
 * Fill *entry with the own BLE address (info level). Only the address is
 * exempt from the digit rule; it is not health data and is needed for the
 * Raspberry Pi configuration (Requirement 4.8). Returns false and builds
 * the replacement for an invalid module or a missing address.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.4 and 4.8.
 */
bool app_log_build_address(app_log_entry_t *entry,
                           const char *module,
                           const uint8_t address[APP_LOG_ADDRESS_SIZE],
                           bool public_address);

/*
 * Fill *entry with the start-up message with the software version (info
 * level). Returns false and builds the replacement for an invalid module
 * or version. Design Document, Chapter 6, Section 6.3, Requirement 5.3.
 */
bool app_log_build_version(app_log_entry_t *entry, const char *module, const char *version);

#endif
