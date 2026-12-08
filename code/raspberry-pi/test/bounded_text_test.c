#include "../src/text/bounded_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                               \
    do                                                                 \
    {                                                                  \
        if (!(condition))                                              \
        {                                                              \
            (void)fprintf(stderr, "check failed at line %d\n", __LINE__); \
            return 1;                                                  \
        }                                                              \
    } while (0)

/*
 * bounded_text_copy() must give the same bytes as snprintf("%s") (the call
 * it replaces in bluez_central.c) for every capacity from 0 to longer than
 * the source, and report truncation.
 */
static int test_copy_matches_snprintf(void)
{
    static const char *const sources[] = {
        "",
        "A",
        "AA:BB:CC:DD:EE:FF",
        "/org/bluez/hci0",
        "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010/char0011",
    };
    size_t source_index;

    for (source_index = 0U; source_index < (sizeof(sources) / sizeof(sources[0]));
         source_index++)
    {
        const char *source = sources[source_index];
        size_t length = strlen(source);
        size_t capacity;

        for (capacity = 0U; capacity <= (length + 3U); capacity++)
        {
            char expected[80];
            char actual[80];
            bool complete;

            (void)memset(expected, 'x', sizeof(expected));
            (void)memset(actual, 'x', sizeof(actual));
            (void)snprintf(expected, capacity, "%s", source);
            complete = bounded_text_copy(actual, capacity, source);
            CHECK(memcmp(expected, actual, sizeof(actual)) == 0);
            CHECK(complete == ((capacity > 0U) && (length < capacity)));
        }
    }
    return 0;
}

/* NULL arguments write nothing and report failure. */
static int test_copy_invalid_arguments(void)
{
    char buffer[4] = {'x', 'x', 'x', 'x'};

    CHECK(!bounded_text_copy(NULL, sizeof(buffer), "A"));
    CHECK(!bounded_text_copy(buffer, sizeof(buffer), NULL));
    CHECK(buffer[0] == 'x');
    return 0;
}

/* Append whole parts only; exact boundary; failure leaves text unchanged. */
static int test_append(void)
{
    char text[8];
    size_t length = 0U;

    text[0] = '\0';
    CHECK(bounded_text_append(text, sizeof(text), &length, "abc"));
    CHECK(bounded_text_append(text, sizeof(text), &length, ""));
    CHECK((length == 3U) && (strcmp(text, "abc") == 0));
    /* 3 + 4 = 7 characters plus NUL fill the 8 bytes exactly. */
    CHECK(bounded_text_append(text, sizeof(text), &length, "defg"));
    CHECK((length == 7U) && (strcmp(text, "abcdefg") == 0));
    CHECK(!bounded_text_append(text, sizeof(text), &length, "h"));
    CHECK((length == 7U) && (strcmp(text, "abcdefg") == 0));

    length = 3U;
    text[3] = '\0';
    CHECK(!bounded_text_append(text, sizeof(text), &length, "defgh"));
    CHECK((length == 3U) && (strcmp(text, "abc") == 0));

    CHECK(!bounded_text_append(NULL, sizeof(text), &length, "a"));
    CHECK(!bounded_text_append(text, sizeof(text), NULL, "a"));
    CHECK(!bounded_text_append(text, sizeof(text), &length, NULL));
    length = sizeof(text);
    CHECK(!bounded_text_append(text, sizeof(text), &length, ""));
    CHECK(!bounded_text_append(text, 0U, &length, ""));
    return 0;
}

/* Run the bounded text tests on the host. */
int main(void)
{
    if ((test_copy_matches_snprintf() != 0) || (test_copy_invalid_arguments() != 0) ||
        (test_append() != 0))
    {
        (void)fputs("bounded text tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("bounded text tests passed");
    return EXIT_SUCCESS;
}
