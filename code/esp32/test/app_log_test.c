#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_log_entry.h"

/*
 * Host tests for the pure part of the ESP32 logging (components/app_log,
 * app_log_entry.c): the health-data filter (same rules as the Raspberry Pi
 * logging module) and the construction of the queue entries, including the
 * replacement of rejected messages. Design Document, Chapter 6, Section
 * 6.2, Requirements 4.4 and 4.8, and Section 6.3, Requirements 5.2 and 5.3.
 */

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "app_log_test: check failed at line %d\n", line);
    return 1;
}

#define CHECK(condition)           \
    do                             \
    {                              \
        if (!(condition))          \
        {                          \
            return fail(__LINE__); \
        }                          \
    } while (0)

/* Module names: [a-z_], 1 to 15 characters. */
static int test_module_names(void)
{
    CHECK(app_log_module_is_valid("app_ble"));
    CHECK(app_log_module_is_valid("a"));
    CHECK(app_log_module_is_valid("abcdefghijklmno")); /* 15 */
    CHECK(!app_log_module_is_valid("abcdefghijklmnop")); /* 16 */
    CHECK(!app_log_module_is_valid(""));
    CHECK(!app_log_module_is_valid(NULL));
    CHECK(!app_log_module_is_valid("App"));
    CHECK(!app_log_module_is_valid("ble2"));
    CHECK(!app_log_module_is_valid("app-ble"));
    CHECK(!app_log_module_is_valid("app ble"));
    return 0;
}

/* Requirement 4.4: no digits, no '%', printable, 1 to 120 characters. */
static int test_message_filter(void)
{
    char longest[APP_LOG_MESSAGE_MAX_LENGTH + 2U];

    CHECK(app_log_message_is_valid("Schedule and time received"));
    CHECK(app_log_message_is_valid("Entering deep sleep until the reset button (EN) is pressed"));
    CHECK(!app_log_message_is_valid("Intake at 08:00"));
    CHECK(!app_log_message_is_valid("Weight 12.5 g"));
    CHECK(!app_log_message_is_valid("2 tablets"));
    CHECK(!app_log_message_is_valid("Value %d"));
    CHECK(!app_log_message_is_valid("Line\nbreak"));
    CHECK(!app_log_message_is_valid("Tab\there"));
    CHECK(!app_log_message_is_valid(""));
    CHECK(!app_log_message_is_valid(NULL));

    (void)memset(longest, 'a', sizeof(longest));
    longest[APP_LOG_MESSAGE_MAX_LENGTH] = '\0';
    CHECK(app_log_message_is_valid(longest));
    longest[APP_LOG_MESSAGE_MAX_LENGTH] = 'a';
    longest[APP_LOG_MESSAGE_MAX_LENGTH + 1U] = '\0';
    CHECK(!app_log_message_is_valid(longest));
    return 0;
}

/* Requirement 5.3: the version may contain digits, but no '%'. */
static int test_version_filter(void)
{
    CHECK(app_log_version_is_valid("0.1.0"));
    CHECK(app_log_version_is_valid("1.2.3-rc1"));
    CHECK(!app_log_version_is_valid("0.%s"));
    CHECK(!app_log_version_is_valid(""));
    CHECK(!app_log_version_is_valid(NULL));
    CHECK(!app_log_version_is_valid("0123456789012345678901234567890123"));
    return 0;
}

/* Text and code entries are copied; rejected ones are replaced. */
static int test_build_message(void)
{
    app_log_entry_t entry;

    CHECK(app_log_build_message(&entry, APP_LOG_LEVEL_WARN, "app_ble", "Connection lost",
                                APP_LOG_KIND_TEXT, 7));
    CHECK((entry.level == APP_LOG_LEVEL_WARN) && (entry.kind == APP_LOG_KIND_TEXT));
    CHECK(strcmp(entry.module, "app_ble") == 0);
    CHECK(strcmp(entry.message, "Connection lost") == 0);
    CHECK(entry.code == 0);

    CHECK(app_log_build_message(&entry, APP_LOG_LEVEL_ERROR, "ble_secure", "Setup failed",
                                APP_LOG_KIND_CODE, -259));
    CHECK((entry.kind == APP_LOG_KIND_CODE) && (entry.code == -259));

    /* A message with a weight is replaced, under the caller's module. */
    CHECK(!app_log_build_message(&entry, APP_LOG_LEVEL_INFO, "dose_task", "Weight 12.5 g",
                                 APP_LOG_KIND_TEXT, 0));
    CHECK(entry.level == APP_LOG_LEVEL_ERROR);
    CHECK(strcmp(entry.module, "dose_task") == 0);
    CHECK(strcmp(entry.message, "Log message rejected") == 0);

    /* An invalid module is replaced by "app_log". */
    CHECK(!app_log_build_message(&entry, APP_LOG_LEVEL_INFO, "Dose", "Fine", APP_LOG_KIND_TEXT,
                                 0));
    CHECK(strcmp(entry.module, "app_log") == 0);
    CHECK(!app_log_build_message(&entry, APP_LOG_LEVEL_INFO, NULL, NULL, APP_LOG_KIND_TEXT, 0));
    CHECK(strcmp(entry.module, "app_log") == 0);

    /* Only text and code kinds through this function. */
    CHECK(!app_log_build_message(&entry, APP_LOG_LEVEL_INFO, "app_ble", "Fine",
                                 APP_LOG_KIND_ADDRESS, 0));
    CHECK(strcmp(entry.message, "Log message rejected") == 0);

    CHECK(!app_log_build_message(NULL, APP_LOG_LEVEL_INFO, "app_ble", "Fine", APP_LOG_KIND_TEXT,
                                 0));
    return 0;
}

/* Requirement 4.8: the BLE address is the only digit exception. */
static int test_build_address(void)
{
    static const uint8_t address[APP_LOG_ADDRESS_SIZE] = {0x01U, 0x02U, 0x03U,
                                                          0x0AU, 0x0BU, 0xC0U};
    app_log_entry_t entry;

    CHECK(app_log_build_address(&entry, "ble_secure", address, true));
    CHECK((entry.level == APP_LOG_LEVEL_INFO) && (entry.kind == APP_LOG_KIND_ADDRESS));
    CHECK(memcmp(entry.address, address, sizeof(address)) == 0);
    CHECK(entry.public_address);
    CHECK(!app_log_build_address(&entry, "ble_secure", NULL, true));
    CHECK(strcmp(entry.message, "Log message rejected") == 0);
    CHECK(!app_log_build_address(&entry, "BLE", address, false));
    CHECK(strcmp(entry.module, "app_log") == 0);
    return 0;
}

/* Requirement 5.3: start-up message with the version. */
static int test_build_version(void)
{
    app_log_entry_t entry;

    CHECK(app_log_build_version(&entry, "meddispenser", "0.1.0"));
    CHECK((entry.level == APP_LOG_LEVEL_INFO) && (entry.kind == APP_LOG_KIND_VERSION));
    CHECK(strcmp(entry.module, "meddispenser") == 0);
    CHECK(strcmp(entry.message, "0.1.0") == 0);
    CHECK(!app_log_build_version(&entry, "meddispenser", "%n"));
    CHECK(strcmp(entry.message, "Log message rejected") == 0);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_module_names();
    failures += test_message_filter();
    failures += test_version_filter();
    failures += test_build_message();
    failures += test_build_address();
    failures += test_build_version();

    if (failures != 0)
    {
        (void)fprintf(stderr, "app_log_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("app_log_test: all tests passed\n");
    return EXIT_SUCCESS;
}
