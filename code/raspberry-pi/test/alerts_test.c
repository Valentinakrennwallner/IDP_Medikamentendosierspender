#include "../src/alerts/alerts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Host tests for the mapping of events to Telegram warnings.
 * Design Document, Chapter 6, Sections 6.1 and 6.2, Requirements 1.2, 1.6,
 * 1.10, 2.6, 2.10, 2.13, 3.3, 3.5 and 4.5.
 */

/* Longest text accepted for a warning (Telegram allows 4096 characters). */
#define ALERT_TEST_MAX_TEXT_LENGTH 160U

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "alerts_test: check failed at line %d\n", line);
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

/* Requirements 1.6 and 2.13: every RESULT status maps to the right warning. */
static int test_result_mapping(void)
{
    CHECK(alert_from_result(REPORT_STATUS_TAKEN) == ALERT_NONE);
    CHECK(alert_from_result(REPORT_STATUS_NOT_YET_TAKEN) == ALERT_NONE);
    CHECK(alert_from_result(REPORT_STATUS_WRONG_AMOUNT) == ALERT_WRONG_AMOUNT);
    CHECK(alert_from_result(REPORT_STATUS_MISSED) == ALERT_MISSED_DOSE);
    CHECK(alert_from_result(REPORT_STATUS_UNSCHEDULED_REMOVAL) ==
          ALERT_UNSCHEDULED_REMOVAL);
    return 0;
}

/* FAULT statuses in a RESULT, and invalid values, never produce a warning. */
static int test_result_rejects_other_statuses(void)
{
    CHECK(alert_from_result(REPORT_STATUS_FILLING_ERROR) == ALERT_NONE);
    CHECK(alert_from_result(REPORT_STATUS_SENSOR_FAULT) == ALERT_NONE);
    CHECK(alert_from_result(REPORT_STATUS_NO_TIME) == ALERT_NONE);
    CHECK(alert_from_result((report_status_t)0) == ALERT_NONE);
    CHECK(alert_from_result((report_status_t)99) == ALERT_NONE);
    return 0;
}

/* Requirements 2.6, 2.10 and 3.3: active faults map to their warning. */
static int test_active_fault_mapping(void)
{
    CHECK(alert_from_fault(REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_ACTIVE) ==
          ALERT_SENSOR_FAULT);
    CHECK(alert_from_fault(REPORT_STATUS_FILLING_ERROR, REPORT_FAULT_ACTIVE) ==
          ALERT_FILLING_ERROR);
    CHECK(alert_from_fault(REPORT_STATUS_NO_TIME, REPORT_FAULT_ACTIVE) ==
          ALERT_DISPENSER_WITHOUT_SCHEDULE);
    return 0;
}

/* A cleared fault, a RESULT status or an invalid value gives no warning. */
static int test_fault_without_warning(void)
{
    CHECK(alert_from_fault(REPORT_STATUS_SENSOR_FAULT, REPORT_FAULT_CLEARED) ==
          ALERT_NONE);
    CHECK(alert_from_fault(REPORT_STATUS_FILLING_ERROR, REPORT_FAULT_CLEARED) ==
          ALERT_NONE);
    CHECK(alert_from_fault(REPORT_STATUS_NO_TIME, REPORT_FAULT_CLEARED) ==
          ALERT_NONE);
    CHECK(alert_from_fault(REPORT_STATUS_MISSED, REPORT_FAULT_ACTIVE) ==
          ALERT_NONE);
    CHECK(alert_from_fault((report_status_t)0, REPORT_FAULT_ACTIVE) ==
          ALERT_NONE);
    CHECK(alert_from_fault(REPORT_STATUS_SENSOR_FAULT,
                           (report_fault_state_t)7) == ALERT_NONE);
    return 0;
}

/*
 * Requirement 4.5: every alert has a short, plain-ASCII text without digits
 * or '%', so no weight, time or quantity can appear; texts are distinct so
 * the patient can tell the warnings apart.
 */
static int test_texts_are_minimal(void)
{
    int alert;
    int other;

    for (alert = (int)ALERT_NONE + 1; alert < (int)ALERT_COUNT; ++alert)
    {
        const char *text = alert_text((alert_t)alert);
        size_t index;

        CHECK(text != NULL);
        CHECK(strncmp(text, "Warnung: ", 9U) == 0);
        CHECK(strlen(text) <= ALERT_TEST_MAX_TEXT_LENGTH);
        for (index = 0U; text[index] != '\0'; ++index)
        {
            const unsigned char character = (unsigned char)text[index];

            CHECK((character >= 0x20U) && (character <= 0x7EU));
            CHECK((character < (unsigned char)'0') ||
                  (character > (unsigned char)'9'));
            CHECK(character != (unsigned char)'%');
        }
        for (other = alert + 1; other < (int)ALERT_COUNT; ++other)
        {
            CHECK(strcmp(text, alert_text((alert_t)other)) != 0);
        }
    }
    return 0;
}

/* Return 1 if the alert's text contains keyword, else 0. */
static int text_contains(alert_t alert, const char *keyword)
{
    const char *text = alert_text(alert);

    return ((text != NULL) && (strstr(text, keyword) != NULL)) ? 1 : 0;
}

/* Each alert has the text that matches its event (no texts swapped). */
static int test_texts_match_events(void)
{
    CHECK(text_contains(ALERT_NO_VALID_TIME, "Uhrzeit") != 0);
    CHECK(text_contains(ALERT_INVALID_CONFIG, "Konfiguration") != 0);
    CHECK(text_contains(ALERT_SENSOR_FAULT, "Sensorfehler") != 0);
    CHECK(text_contains(ALERT_FILLING_ERROR, "Tagesmenge") != 0);
    CHECK(text_contains(ALERT_WRONG_AMOUNT, "falsche Menge") != 0);
    CHECK(text_contains(ALERT_UNSCHEDULED_REMOVAL, "falschen Zeit") != 0);
    CHECK(text_contains(ALERT_MISSED_DOSE, "nicht eingenommen") != 0);
    CHECK(text_contains(ALERT_DEVICE_UNREACHABLE, "nicht erreichbar") != 0);
    CHECK(text_contains(ALERT_DISPENSER_WITHOUT_SCHEDULE, "Einnahmeplan") !=
          0);
    return 0;
}

/* ALERT_NONE and values outside the enumeration have no text. */
static int test_no_text_for_invalid_alerts(void)
{
    CHECK(alert_text(ALERT_NONE) == NULL);
    CHECK(alert_text(ALERT_COUNT) == NULL);
    CHECK(alert_text((alert_t)-1) == NULL);
    CHECK(alert_text((alert_t)100) == NULL);
    return 0;
}

/* Requirements 1.2, 1.10 and 3.5: the gateway's own events have texts. */
static int test_gateway_events_have_texts(void)
{
    CHECK(alert_text(ALERT_NO_VALID_TIME) != NULL);
    CHECK(alert_text(ALERT_INVALID_CONFIG) != NULL);
    CHECK(alert_text(ALERT_DEVICE_UNREACHABLE) != NULL);
    return 0;
}

/* Run the alert mapping tests on the host. */
int main(void)
{
    if ((test_result_mapping() != 0) ||
        (test_result_rejects_other_statuses() != 0) ||
        (test_active_fault_mapping() != 0) ||
        (test_fault_without_warning() != 0) ||
        (test_texts_are_minimal() != 0) ||
        (test_texts_match_events() != 0) ||
        (test_no_text_for_invalid_alerts() != 0) ||
        (test_gateway_events_have_texts() != 0))
    {
        (void)fputs("alert tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("alert tests passed");
    return EXIT_SUCCESS;
}
