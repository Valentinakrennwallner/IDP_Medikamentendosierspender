/* Required for mkstemp(), fchmod() and symlink() with -std=c11. */
#define _POSIX_C_SOURCE 200809L

#include "../src/schedule/schedule.h"
/* Only for NOTIFIER_TEXT_CAPACITY (longest text the Telegram queue takes). */
#include "../src/notifications/notifier.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HOURS(h) ((uint32_t)(h) * 3600U)
#define MINUTES(m) ((uint32_t)(m) * 60U)

/* Valid configuration; intakes intentionally not in time order. */
static const char valid_config[] =
    "{"
    "\"ble_address\": \"00:00:00:00:00:00\","
    "\"medications\": ["
    "  {\"id\": \"med-a\", \"name\": \"Medikament A\", \"tablet_weight_g\": 0.1},"
    "  {\"id\": \"med-b\", \"name\": \"Medikament B\", \"tablet_weight_g\": 0.25}"
    "],"
    "\"intakes\": ["
    "  {\"time\": \"18:00\", \"medications\": [{\"id\": \"med-a\", \"quantity\": 1}]},"
    "  {\"time\": \"07:00\", \"medications\": [{\"id\": \"med-a\", \"quantity\": 1}]},"
    "  {\"time\": \"12:00\", \"medications\": [{\"id\": \"med-a\", \"quantity\": 2},"
    "                                       {\"id\": \"med-b\", \"quantity\": 1}]}"
    "]"
    "}";

/* Parse a NUL-terminated configuration text. */
static schedule_result_t parse_text(const char *text, schedule_t *schedule)
{
    return schedule_parse(text, strlen(text), schedule);
}

/* Requirements 1.9 and 1.10: names, tablet weights and target weights. */
static int test_valid_configuration(void)
{
    schedule_t schedule;

    if ((parse_text(valid_config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule.medication_count != 2U) || (schedule.intake_count != 3U) ||
        (strcmp(schedule.medications[1].name, "Medikament B") != 0) ||
        (schedule.medications[0].tablet_weight_milligrams != 100U) ||
        (schedule.medications[1].tablet_weight_milligrams != 250U))
    {
        return 1;
    }
    /* Sorted by time; 12:00 is 2 x 100 mg + 1 x 250 mg. */
    if ((schedule.intakes[0].time_seconds != HOURS(7)) ||
        (schedule.intakes[1].time_seconds != HOURS(12)) ||
        (schedule.intakes[2].time_seconds != HOURS(18)) ||
        (schedule.intakes[0].target_weight_milligrams != 100U) ||
        (schedule.intakes[1].target_weight_milligrams != 450U) ||
        (schedule.intakes[1].min_tablet_weight_milligrams != 100U) ||
        (schedule.intakes[2].target_weight_milligrams != 100U) ||
        (schedule.total_weight_milligrams != 650U))
    {
        return 1;
    }
    return 0;
}

/* Requirement 1.10: invalid configurations are rejected and cleared. */
static int test_invalid_configurations(void)
{
    static const char *const invalid[] = {
        /* Not JSON, not an object, trailing characters. */
        "not json",
        "[1, 2]",
        "{\"medications\": [], \"intakes\": []} x",
        /* Missing or empty arrays. */
        "{\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}]}",
        "{\"medications\": [], \"intakes\": []}",
        /* Medication errors: duplicate id, empty name, control character, bad weight. */
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1},"
        "{\"id\": \"a\", \"name\": \"B\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\\nB\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": -0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": \"0.1\"}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        /* Intake item errors: unknown id, quantity 0 / 101 / 1.5, duplicate medication. */
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 0}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 101}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1.5}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1},"
        "{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": []}]}",
        /* Time format errors. */
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"7:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"24:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"12:60\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"12-00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        /* Window errors: overlap, same time twice, window past midnight. */
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]},"
        "{\"time\": \"07:30\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]},"
        "{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"23:30\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
        /* Daily total above the 100 g load cell capacity (60 g + 60 g). */
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 1.0}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 60}]},"
        "{\"time\": \"12:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 60}]}]}",
    };
    schedule_t schedule;
    size_t index;

    for (index = 0U; index < (sizeof(invalid) / sizeof(invalid[0])); index++)
    {
        if ((parse_text(invalid[index], &schedule) == SCHEDULE_RESULT_OK) ||
            (schedule.intake_count != 0U) || (schedule.medication_count != 0U))
        {
            printf("  invalid configuration %u was accepted\n", (unsigned int)index);
            return 1;
        }
    }
    if ((schedule_parse(NULL, 1U, &schedule) == SCHEDULE_RESULT_OK) ||
        (schedule_parse(valid_config, 0U, &schedule) == SCHEDULE_RESULT_OK) ||
        (parse_text(valid_config, NULL) == SCHEDULE_RESULT_OK))
    {
        return 1;
    }
    return 0;
}

/* Parse a schedule with one intake at the given "HH:MM" time. */
static schedule_result_t parse_single_intake(const char *time_text, schedule_t *schedule)
{
    char text[256];

    (void)snprintf(text, sizeof(text),
                   "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
                   "\"intakes\": [{\"time\": \"%s\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}",
                   time_text);
    return parse_text(text, schedule);
}

/*
 * Requirement 1.10: no 1 h intake window may overlap the hour of the
 * summer/winter time switch [02:00, 03:00): 01:00 (window ends at 02:00) and
 * 03:00 are accepted, every start time from 01:01 to 02:59 is rejected.
 */
static int test_time_switch_hour(void)
{
    static const char *const accepted[] = {"00:00", "01:00", "03:00", "03:01", "23:00"};
    static const char *const rejected[] = {"01:01", "01:30", "01:59", "02:00", "02:30", "02:59"};
    schedule_t schedule;
    size_t index;

    for (index = 0U; index < (sizeof(accepted) / sizeof(accepted[0])); index++)
    {
        if (parse_single_intake(accepted[index], &schedule) != SCHEDULE_RESULT_OK)
        {
            printf("  intake at %s rejected\n", accepted[index]);
            return 1;
        }
    }
    for (index = 0U; index < (sizeof(rejected) / sizeof(rejected[0])); index++)
    {
        if ((parse_single_intake(rejected[index], &schedule) != SCHEDULE_RESULT_INVALID_CONTENT) ||
            (schedule.intake_count != 0U))
        {
            printf("  intake at %s accepted\n", rejected[index]);
            return 1;
        }
    }
    return 0;
}

/* Requirement 1.5: times and target weights for the ESP32 start-up message. */
static int test_build_startup(void)
{
    schedule_t schedule;
    startup_schedule_entry_t entries[SCHEDULE_MAX_INTAKES];
    startup_daily_schedule_t startup;

    if ((parse_text(valid_config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_OK) ||
        (startup.entry_count != 3U) || (startup.entries != entries) ||
        (entries[1].intake_time_seconds != HOURS(12)) ||
        (entries[1].target_weight_milligrams != 450U) || !startup_schedule_is_valid(&startup))
    {
        return 1;
    }
    if (schedule_build_startup(&schedule, entries, 2U, &startup) !=
        SCHEDULE_RESULT_BUFFER_TOO_SMALL)
    {
        return 1;
    }
    return 0;
}

/*
 * Requirement 1.10: target weight = quantity x tablet weight in milligrams.
 * The largest product (100 x 100 g) does not overflow and is rejected; the
 * sum within one intake and the daily total are limited to 100 g.
 */
static int test_target_weight_limits(void)
{
    static const char single_item_too_heavy[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 100.0}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 100}]}]}";
    static const char one_intake_too_heavy[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 60.0},"
        "{\"id\": \"b\", \"name\": \"B\", \"tablet_weight_g\": 40.001}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1},"
        "{\"id\": \"b\", \"quantity\": 1}]}]}";
    static const char exactly_capacity[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 1.0},"
        "{\"id\": \"b\", \"name\": \"B\", \"tablet_weight_g\": 0.001}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 99},"
        "{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"12:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"18:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"20:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"22:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"14:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"16:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"09:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"10:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]},"
        "{\"time\": \"05:00\", \"medications\": [{\"id\": \"b\", \"quantity\": 100}]}]}";
    schedule_t schedule;

    if ((parse_text(single_item_too_heavy, &schedule) != SCHEDULE_RESULT_INVALID_CONTENT) ||
        (parse_text(one_intake_too_heavy, &schedule) != SCHEDULE_RESULT_INVALID_CONTENT) ||
        (schedule.intake_count != 0U))
    {
        return 1;
    }
    /* 99 x 1000 mg + 100 x 1 mg = 99100 mg, plus 9 x 100 mg = 100000 mg exactly. */
    if ((parse_text(exactly_capacity, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule.intake_count != 10U) ||
        (schedule.intakes[1].target_weight_milligrams != 99100U) ||
        (schedule.intakes[0].target_weight_milligrams != 100U) ||
        (schedule.total_weight_milligrams != SCHEDULE_MAX_TOTAL_MILLIGRAMS))
    {
        return 1;
    }
    return 0;
}

/* Write a configuration with intake_count hourly intakes from 03:00. */
static void write_hourly_config(char *text, size_t capacity, size_t intake_count)
{
    size_t length;
    size_t index;

    length = (size_t)snprintf(text, capacity,
                              "{\"medications\": [{\"id\": \"a\", \"name\": \"A\","
                              " \"tablet_weight_g\": 0.1}], \"intakes\": [");
    for (index = 0U; index < intake_count; index++)
    {
        length += (size_t)snprintf(&text[length], capacity - length,
                                   "%s{\"time\": \"%02u:00\", \"medications\":"
                                   " [{\"id\": \"a\", \"quantity\": 1}]}",
                                   (index == 0U) ? "" : ",", (unsigned int)(index + 3U));
    }
    (void)snprintf(&text[length], capacity - length, "]}");
}

/*
 * Requirement 1.5: empty schedule, argument errors and the maximum number of
 * intakes (16, the same limit as DOSING_MAX_INTAKES on the ESP32).
 */
static int test_build_startup_limits(void)
{
    static char text[4096];
    schedule_t schedule;
    startup_schedule_entry_t entries[SCHEDULE_MAX_INTAKES + 1U];
    startup_daily_schedule_t startup = {NULL, 0U};
    size_t index;

    /* Empty (cleared) schedule: nothing is built. */
    (void)memset(&schedule, 0, sizeof(schedule));
    if ((schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (startup.entries != NULL) || (startup.entry_count != 0U))
    {
        return 1;
    }
    write_hourly_config(text, sizeof(text), SCHEDULE_MAX_INTAKES);
    if ((parse_text(text, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule.intake_count != SCHEDULE_MAX_INTAKES) ||
        (schedule_build_startup(NULL, entries, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_build_startup(&schedule, NULL, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES, NULL) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES - 1U, &startup) !=
         SCHEDULE_RESULT_BUFFER_TOO_SMALL) ||
        (schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_OK) ||
        (startup.entry_count != SCHEDULE_MAX_INTAKES) || !startup_schedule_is_valid(&startup))
    {
        return 1;
    }
    for (index = 0U; index < SCHEDULE_MAX_INTAKES; index++)
    {
        if ((entries[index].intake_time_seconds != HOURS(index + 3U)) ||
            (entries[index].target_weight_milligrams != 100U))
        {
            return 1;
        }
    }
    /* One intake more than the ESP32 accepts is rejected by the parser. */
    write_hourly_config(text, sizeof(text), SCHEDULE_MAX_INTAKES + 1U);
    if (parse_text(text, &schedule) != SCHEDULE_RESULT_INVALID_CONTENT)
    {
        return 1;
    }
    return 0;
}

/* Return true if needle occurs in the byte buffer. */
static bool bytes_contain(const uint8_t *buffer, size_t size, const char *needle)
{
    size_t needle_length = strlen(needle);
    size_t offset;

    for (offset = 0U; (offset + needle_length) <= size; offset++)
    {
        if (memcmp(&buffer[offset], needle, needle_length) == 0)
        {
            return true;
        }
    }
    return false;
}

/*
 * Requirement 1.5: the start-up message carries only intake times and target
 * weights; medication names and ids stay on the Raspberry Pi.
 */
static int test_startup_message_has_no_names(void)
{
    schedule_t schedule;
    startup_schedule_entry_t entries[SCHEDULE_MAX_INTAKES];
    startup_schedule_entry_t decoded[SCHEDULE_MAX_INTAKES];
    startup_daily_schedule_t startup;
    uint8_t message[STARTUP_MESSAGE_HEADER_SIZE +
                    (SCHEDULE_MAX_INTAKES * STARTUP_MESSAGE_ENTRY_SIZE)];
    size_t message_size = 0U;
    size_t decoded_count = 0U;
    int64_t decoded_time = 0;
    size_t index;

    if ((parse_text(valid_config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule_build_startup(&schedule, entries, SCHEDULE_MAX_INTAKES, &startup) !=
         SCHEDULE_RESULT_OK) ||
        (startup_message_encode(&startup, 1767225600, message, sizeof(message),
                                &message_size) != 0) ||
        (message_size != (STARTUP_MESSAGE_HEADER_SIZE + (3U * STARTUP_MESSAGE_ENTRY_SIZE))) ||
        bytes_contain(message, message_size, "Medikament") ||
        bytes_contain(message, message_size, "med-") ||
        (startup_message_decode(message, message_size, decoded, SCHEDULE_MAX_INTAKES,
                                &decoded_count, &decoded_time) != 0) ||
        (decoded_count != 3U) || (decoded_time != 1767225600))
    {
        return 1;
    }
    for (index = 0U; index < decoded_count; index++)
    {
        if ((decoded[index].intake_time_seconds != schedule.intakes[index].time_seconds) ||
            (decoded[index].target_weight_milligrams !=
             schedule.intakes[index].target_weight_milligrams))
        {
            return 1;
        }
    }
    return 0;
}

/* Requirement 1.11: each reminder is due exactly once, also across midnight. */
static int test_check_due(void)
{
    static const char midnight_config[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"A\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"00:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]}]}";
    schedule_t schedule;
    size_t intake = 99U;

    if (parse_text(valid_config, &schedule) != SCHEDULE_RESULT_OK)
    {
        return 1;
    }
    if (!schedule_check_due(&schedule, HOURS(7) - 1U, HOURS(7), &intake) || (intake != 0U) ||
        schedule_check_due(&schedule, HOURS(7), HOURS(7) + 1U, &intake) ||
        !schedule_check_due(&schedule, HOURS(11), HOURS(12) + MINUTES(5), &intake) ||
        (intake != 1U) || schedule_check_due(&schedule, HOURS(19), HOURS(19), &intake) ||
        schedule_check_due(&schedule, HOURS(19), HOURS(23), &intake))
    {
        return 1;
    }
    if ((parse_text(midnight_config, &schedule) != SCHEDULE_RESULT_OK) ||
        !schedule_check_due(&schedule, HOURS(23) + MINUTES(59), MINUTES(1), &intake) ||
        (intake != 0U))
    {
        return 1;
    }
    return 0;
}

/* Requirements 1.11 and 4.5: reminder lists only names and quantities. */
static int test_format_reminder(void)
{
    schedule_t schedule;
    char text[128];
    char small[20];

    if ((parse_text(valid_config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule_format_reminder(&schedule, 1U, text, sizeof(text)) != SCHEDULE_RESULT_OK) ||
        (strcmp(text, "Erinnerung: Bitte jetzt einnehmen: 2x Medikament A, 1x Medikament B") !=
         0))
    {
        printf("  reminder text: \"%s\"\n", text);
        return 1;
    }
    if ((schedule_format_reminder(&schedule, 1U, small, sizeof(small)) !=
         SCHEDULE_RESULT_BUFFER_TOO_SMALL) ||
        (small[0] != '\0') ||
        (schedule_format_reminder(&schedule, 3U, text, sizeof(text)) == SCHEDULE_RESULT_OK))
    {
        return 1;
    }
    return 0;
}

/*
 * Requirements 1.11 and 4.5: limits of the reminder text. The longest
 * possible reminder (8 medications, quantity 100, names of 63 characters)
 * fits the Telegram queue; the buffer boundary is exact; escaped umlauts
 * reach the text as UTF-8; raw UTF-8 bytes are handled as json-c does on
 * this platform; invalid arguments are rejected; schedule_check_due() rejects
 * invalid arguments.
 */
static int test_reminder_limits(void)
{
    static char config[4096];
    /* Non-ASCII characters as \uXXXX escapes work on every platform. */
    static const char utf8_config[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"Pr\\u00e4parat\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 2}]}]}";
    static const char raw_utf8_config[] =
        "{\"medications\": [{\"id\": \"a\", \"name\": \"Pr\xC3\xA4" "parat\", \"tablet_weight_g\": 0.1}],"
        "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 2}]}]}";
    static const char utf8_text[] = "Erinnerung: Bitte jetzt einnehmen: 2x Pr\xC3\xA4parat";
    char name[SCHEDULE_NAME_CAPACITY];
    char text[NOTIFIER_TEXT_CAPACITY];
    schedule_t schedule;
    size_t length;
    size_t expected_length;
    size_t index;

    /* Longest reminder: 8 different medications with 63-character names. */
    length = (size_t)snprintf(config, sizeof(config), "{\"medications\": [");
    for (index = 0U; index < SCHEDULE_MAX_ITEMS_PER_INTAKE; index++)
    {
        (void)memset(name, (int)('A' + (int)index), SCHEDULE_NAME_CAPACITY - 1U);
        name[SCHEDULE_NAME_CAPACITY - 1U] = '\0';
        length += (size_t)snprintf(&config[length], sizeof(config) - length,
                                   "%s{\"id\": \"m%u\", \"name\": \"%s\", \"tablet_weight_g\": 0.001}",
                                   (index == 0U) ? "" : ",", (unsigned int)index, name);
    }
    length += (size_t)snprintf(&config[length], sizeof(config) - length,
                               "], \"intakes\": [{\"time\": \"07:00\", \"medications\": [");
    for (index = 0U; index < SCHEDULE_MAX_ITEMS_PER_INTAKE; index++)
    {
        length += (size_t)snprintf(&config[length], sizeof(config) - length,
                                   "%s{\"id\": \"m%u\", \"quantity\": 100}",
                                   (index == 0U) ? "" : ",", (unsigned int)index);
    }
    (void)snprintf(&config[length], sizeof(config) - length, "]}]}");

    /* Prefix + 8 x ("100x " + 63 characters) + 7 x ", ". */
    expected_length = (sizeof("Erinnerung: Bitte jetzt einnehmen: ") - 1U) +
                      (SCHEDULE_MAX_ITEMS_PER_INTAKE * (5U + (SCHEDULE_NAME_CAPACITY - 1U))) +
                      ((SCHEDULE_MAX_ITEMS_PER_INTAKE - 1U) * 2U);
    if ((parse_text(config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule_format_reminder(&schedule, 0U, text, sizeof(text)) != SCHEDULE_RESULT_OK) ||
        (strlen(text) != expected_length) || (expected_length >= NOTIFIER_TEXT_CAPACITY))
    {
        return 1;
    }
    /* Exact buffer boundary: length + 1 fits, length does not. */
    if ((schedule_format_reminder(&schedule, 0U, text, expected_length + 1U) !=
         SCHEDULE_RESULT_OK) ||
        (schedule_format_reminder(&schedule, 0U, text, expected_length) !=
         SCHEDULE_RESULT_BUFFER_TOO_SMALL) ||
        (text[0] != '\0'))
    {
        return 1;
    }
    /*
     * Names with umlauts: the \u00e4 escape gives the UTF-8 bytes in the
     * reminder on every platform.
     *
     * Unescaped UTF-8 bytes depend on the platform: json-c in strict mode
     * (JSON_TOKENER_STRICT) rejects control characters with a test on the
     * plain char value. Where char is signed (x86), bytes >= 0x80 are
     * negative and count as control characters, so the raw name is a parse
     * error. Where char is unsigned (arm64, the Raspberry Pi), the same bytes
     * pass and the name reaches the reminder unchanged (verified on the Pi
     * with json-c 0.18). The production code is the same on both.
     */
    if (CHAR_MIN < 0)
    {
        if (parse_text(raw_utf8_config, &schedule) != SCHEDULE_RESULT_PARSE_ERROR)
        {
            return 1;
        }
    }
    else if ((parse_text(raw_utf8_config, &schedule) != SCHEDULE_RESULT_OK) ||
             (schedule_format_reminder(&schedule, 0U, text, sizeof(text)) != SCHEDULE_RESULT_OK) ||
             (strcmp(text, utf8_text) != 0))
    {
        return 1;
    }
    if ((parse_text(utf8_config, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule_format_reminder(&schedule, 0U, text, sizeof(text)) != SCHEDULE_RESULT_OK) ||
        (strcmp(text, utf8_text) != 0))
    {
        return 1;
    }
    if ((schedule_format_reminder(NULL, 0U, text, sizeof(text)) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_format_reminder(&schedule, 0U, NULL, sizeof(text)) !=
         SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_format_reminder(&schedule, 0U, text, 0U) != SCHEDULE_RESULT_INVALID_ARGUMENT))
    {
        return 1;
    }
    index = 99U;
    if (schedule_check_due(NULL, HOURS(6), HOURS(8), &index) ||
        schedule_check_due(&schedule, HOURS(6), HOURS(8), NULL) ||
        schedule_check_due(&schedule, HOURS(6), SCHEDULE_SECONDS_PER_DAY, &index) ||
        schedule_check_due(&schedule, SCHEDULE_SECONDS_PER_DAY, HOURS(8), &index) ||
        (index != 99U) || !schedule_check_due(&schedule, HOURS(6), HOURS(8), &index) ||
        (index != 0U))
    {
        return 1;
    }
    return 0;
}

/* Write the valid configuration to a new temporary file with the given mode. */
static int write_config_file(char *path, mode_t mode)
{
    int descriptor = mkstemp(path);
    size_t length = strlen(valid_config);
    int failed = 0;

    if (descriptor < 0)
    {
        return 1;
    }
    if ((write(descriptor, valid_config, length) != (ssize_t)length) ||
        (fchmod(descriptor, mode) != 0))
    {
        failed = 1;
    }
    (void)close(descriptor);
    return failed;
}

/* Requirement 4.6: only a regular file with mode 600 is accepted. */
static int test_load_file_permissions(void)
{
    char path[] = "/tmp/schedule_test_XXXXXX";
    char link_path[sizeof(path) + 5U];
    schedule_t schedule;
    int failed = 0;

    if (write_config_file(path, (mode_t)0600) != 0)
    {
        return 1;
    }
    (void)snprintf(link_path, sizeof(link_path), "%s.lnk", path);

    if (schedule_load(path, &schedule) != SCHEDULE_RESULT_OK)
    {
        failed = 1;
    }
    if ((chmod(path, (mode_t)0640) != 0) ||
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_PERMISSIONS))
    {
        failed = 1;
    }
    if ((chmod(path, (mode_t)0604) != 0) ||
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_PERMISSIONS))
    {
        failed = 1;
    }
    /* Symbolic links are not followed. */
    if ((chmod(path, (mode_t)0600) != 0) || (symlink(path, link_path) != 0) ||
        (schedule_load(link_path, &schedule) != SCHEDULE_RESULT_FILE_ERROR))
    {
        failed = 1;
    }
    if (schedule_load("/nonexistent/device.json", &schedule) != SCHEDULE_RESULT_FILE_ERROR)
    {
        failed = 1;
    }

    (void)unlink(link_path);
    (void)unlink(path);
    return failed;
}

/* Replace the content of an existing file and set its mode. */
static int rewrite_file(const char *path, const char *text, mode_t mode)
{
    FILE *file = fopen(path, "wb");
    size_t length = strlen(text);
    int failed = 0;

    if (file == NULL)
    {
        return 1;
    }
    if ((length > 0U) && (fwrite(text, 1U, length, file) != length))
    {
        failed = 1;
    }
    if ((fclose(file) != 0) || (chmod(path, mode) != 0))
    {
        failed = 1;
    }
    return failed;
}

/*
 * Requirements 1.10 and 4.6: an invalid JSON file, an empty file, invalid
 * content, a directory and (only when the test runs as root) a file of
 * another user are rejected and leave no schedule behind. In main() every
 * such result leads to the "invalid configuration" warning (gateway_events).
 */
static int test_load_file_errors(void)
{
    char path[] = "/tmp/schedule_test_XXXXXX";
    char directory[] = "/tmp/schedule_dir_XXXXXX";
    schedule_t schedule;
    int failed = 0;

    if ((write_config_file(path, (mode_t)0600) != 0) || (mkdtemp(directory) == NULL))
    {
        return 1;
    }
    if ((rewrite_file(path, "{\"medications\": [", (mode_t)0600) != 0) ||
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_PARSE_ERROR) ||
        (schedule.intake_count != 0U))
    {
        failed = 1;
    }
    if ((rewrite_file(path, "", (mode_t)0600) != 0) ||
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_FILE_ERROR))
    {
        failed = 1;
    }
    if ((rewrite_file(path, "{\"medications\": [], \"intakes\": []}", (mode_t)0600) != 0) ||
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_INVALID_CONTENT))
    {
        failed = 1;
    }
    if ((schedule_load(directory, &schedule) != SCHEDULE_RESULT_FILE_ERROR) ||
        (schedule_load(NULL, &schedule) != SCHEDULE_RESULT_INVALID_ARGUMENT) ||
        (schedule_load(path, NULL) != SCHEDULE_RESULT_INVALID_ARGUMENT))
    {
        failed = 1;
    }
    /*
     * Another owner can only be set up by root (e.g. in the CI container);
     * the check is skipped where chown() is not permitted.
     */
    if ((geteuid() == 0U) && (rewrite_file(path, valid_config, (mode_t)0600) == 0) &&
        (chown(path, (uid_t)65534, (gid_t)65534) == 0) &&
        (schedule_load(path, &schedule) != SCHEDULE_RESULT_PERMISSIONS))
    {
        failed = 1;
    }

    (void)unlink(path);
    (void)rmdir(directory);
    return failed;
}

/* The example configuration in the repository must be valid. */
static int test_example_configuration(void)
{
    static char text[SCHEDULE_MAX_FILE_SIZE];
    schedule_t schedule;
    FILE *file = fopen(EXAMPLE_CONFIG_PATH, "rb");
    size_t length;

    if (file == NULL)
    {
        return 1;
    }
    length = fread(text, 1U, sizeof(text), file);
    (void)fclose(file);

    if ((length == 0U) || (length >= sizeof(text)) ||
        (schedule_parse(text, length, &schedule) != SCHEDULE_RESULT_OK) ||
        (schedule.intake_count == 0U))
    {
        return 1;
    }
    return 0;
}

/* Run all schedule tests and report failures. */
int main(void)
{
    struct
    {
        const char *name;
        int (*run)(void);
    } tests[] = {
        {"valid_configuration", test_valid_configuration},
        {"invalid_configurations", test_invalid_configurations},
        {"time_switch_hour", test_time_switch_hour},
        {"build_startup", test_build_startup},
        {"target_weight_limits", test_target_weight_limits},
        {"build_startup_limits", test_build_startup_limits},
        {"startup_message_has_no_names", test_startup_message_has_no_names},
        {"check_due", test_check_due},
        {"format_reminder", test_format_reminder},
        {"reminder_limits", test_reminder_limits},
        {"load_file_permissions", test_load_file_permissions},
        {"load_file_errors", test_load_file_errors},
        {"example_configuration", test_example_configuration},
    };
    int failures = 0;
    size_t index;

    for (index = 0U; index < (sizeof(tests) / sizeof(tests[0])); index++)
    {
        if (tests[index].run() != 0)
        {
            printf("FAIL %s\n", tests[index].name);
            failures++;
        }
    }

    if (failures == 0)
    {
        printf("All schedule tests passed\n");
    }
    return (failures == 0) ? 0 : 1;
}
