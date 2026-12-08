#include "time_sync.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * File of the last valid time: one positive decimal number, optionally
 * followed by one newline (the format written since the first version).
 * Up to 31 bytes are accepted, so leading zeros remain readable.
 */
#define TIME_SYNC_FILE_BUFFER_SIZE 32U
/* INT64_MAX has 19 digits; plus the newline. */
#define TIME_SYNC_MAX_FORMATTED_LENGTH 20U

/* Ensure the platform supplies all callbacks needed by the time service. */
static bool time_sync_ops_are_valid(const time_sync_ops_t *ops)
{
    return (ops != NULL) && (ops->request_sync != NULL) &&
           (ops->read_synchronized_time != NULL) &&
           (ops->send_unavailable_alert != NULL);
}

/*
 * Initialize time synchronization state and its platform callbacks.
 * Design Document, Chapter 2, Section 2.1 (intake schedule and time control)
 * and Chapter 6, Section 6.1, Requirements 1.1–1.4.
 */
int time_sync_init(time_sync_service_t *service, const time_sync_ops_t *ops)
{
    if ((service == NULL) || !time_sync_ops_are_valid(ops))
    {
        return -1;
    }

    service->ops = *ops;
    service->consecutive_failures = 0U;
    service->operation_stopped = false;
    service->has_synchronized_time = false;
    service->has_last_valid_time = false;
    service->last_valid_unix_time = 0;
    return 0;
}

/*
 * Read the current system time only while the service considers NTP valid.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.4.
 */
int time_sync_get_current_time(const time_sync_service_t *service,
                               int64_t *unix_time)
{
    if ((service == NULL) || (unix_time == NULL) ||
        service->operation_stopped || !service->has_synchronized_time ||
        !time_sync_ops_are_valid(&service->ops))
    {
        return -1;
    }

    if ((service->ops.read_synchronized_time(service->ops.context, unix_time) != 0) ||
        (*unix_time <= 0))
    {
        return -1;
    }

    return 0;
}

/*
 * Return the synchronized time for TLS validation, or the saved last-valid
 * epoch before NTP becomes available. Design Document, Chapter 2, Section 2.1
 * (Telegram connection) and Chapter 6, Section 6.2, Requirement 4.10.
 */
int time_sync_get_certificate_verification_time(
    const time_sync_service_t *service,
    int64_t *unix_time)
{
    int64_t current_time = 0;

    if ((service == NULL) || (unix_time == NULL) ||
        !service->has_last_valid_time || !time_sync_ops_are_valid(&service->ops))
    {
        return -1;
    }

    if (service->has_synchronized_time && !service->operation_stopped)
    {
        if (time_sync_get_current_time(service, &current_time) == 0)
        {
            *unix_time = current_time;
            return 0;
        }
    }

    *unix_time = service->last_valid_unix_time;
    return (*unix_time > 0) ? 0 : -1;
}

/*
 * Run one NTP attempt and select the retry interval or stopped state.
 * Design Document, Chapter 2, Section 2.1 (intake schedule and time control)
 * and Chapter 6, Section 6.1, Requirements 1.1–1.3.
 */
int time_sync_step(time_sync_service_t *service, uint32_t *next_delay_seconds)
{
    int64_t synchronized_time = 0;
    bool synchronized = false;

    if ((service == NULL) || (next_delay_seconds == NULL) ||
        !time_sync_ops_are_valid(&service->ops))
    {
        return -1;
    }

    if (service->ops.request_sync(service->ops.context) == 0)
    {
        synchronized =
            (service->ops.read_synchronized_time(service->ops.context,
                                                 &synchronized_time) == 0) &&
            (synchronized_time > 0);
    }

    if (synchronized)
    {
        service->consecutive_failures = 0U;
        service->operation_stopped = false;
        service->has_synchronized_time = true;
        service->has_last_valid_time = true;
        service->last_valid_unix_time = synchronized_time;
        *next_delay_seconds = TIME_SYNC_INTERVAL_SECONDS;
        return 0;
    }

    if (service->operation_stopped)
    {
        *next_delay_seconds = TIME_SYNC_OPERATIONAL_RETRY_SECONDS;
        return 0;
    }

    service->consecutive_failures++;
    if (service->consecutive_failures < TIME_SYNC_FAILURE_LIMIT)
    {
        *next_delay_seconds = TIME_SYNC_RETRY_SECONDS;
        return 0;
    }

    service->operation_stopped = true;
    service->has_synchronized_time = false;
    *next_delay_seconds = TIME_SYNC_OPERATIONAL_RETRY_SECONDS;
    if (service->ops.send_unavailable_alert(service->ops.context) != 0)
    {
        return -1;
    }

    return 0;
}

/*
 * Parse the content of the last-valid-time file: one or more decimal digits,
 * optionally followed by exactly one newline, value 1 ... INT64_MAX.
 * Returns false for anything else (empty, sign, spaces, other characters,
 * a second line, zero or overflow).
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
static bool time_sync_parse_epoch(const char *text, size_t length, int64_t *value)
{
    size_t digit_count = length;
    int64_t parsed = 0;
    bool valid;
    size_t index;

    if ((length > 0U) && (text[length - 1U] == '\n'))
    {
        digit_count = length - 1U;
    }
    valid = (digit_count > 0U);

    for (index = 0U; (index < digit_count) && valid; index++)
    {
        char character = text[index];

        if ((character < '0') || (character > '9'))
        {
            valid = false;
        }
        else
        {
            int64_t digit = (int64_t)character - (int64_t)'0';

            if (parsed > ((INT64_MAX - digit) / 10))
            {
                valid = false;
            }
            else
            {
                parsed = (parsed * 10) + digit;
            }
        }
    }

    if (valid && (parsed > 0))
    {
        *value = parsed;
    }
    else
    {
        valid = false;
    }

    return valid;
}

/*
 * Format a positive epoch as decimal digits followed by a newline (no NUL).
 * The buffer holds TIME_SYNC_MAX_FORMATTED_LENGTH bytes. Returns the length.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
static size_t time_sync_format_epoch(int64_t value, char text[TIME_SYNC_MAX_FORMATTED_LENGTH])
{
    static const char digit_characters[] = "0123456789";
    char reversed[TIME_SYNC_MAX_FORMATTED_LENGTH];
    int64_t remaining = value;
    size_t count = 0U;
    size_t index;

    do
    {
        int64_t digit = remaining % 10;

        reversed[count] = digit_characters[digit];
        count++;
        remaining /= 10;
    } while ((remaining > 0) && (count < (TIME_SYNC_MAX_FORMATTED_LENGTH - 1U)));

    for (index = 0U; index < count; index++)
    {
        text[index] = reversed[count - 1U - index];
    }
    text[count] = '\n';

    return count + 1U;
}

/*
 * Read the whole file into the buffer. Returns false on a read error or if
 * the file does not fit the buffer (it is then not a valid time file).
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
static bool time_sync_read_file(int descriptor, char *buffer, size_t capacity, size_t *length)
{
    size_t total = 0U;
    bool done = false;
    bool valid = true;

    while (!done && valid)
    {
        ssize_t count = read(descriptor, &buffer[total], capacity - total);

        if (count > 0)
        {
            total += (size_t)count;
            /* A full buffer means the file is too long. */
            valid = (total < capacity);
        }
        else if (count == 0)
        {
            done = true;
        }
        else if (errno == EINTR)
        {
            /* Interrupted by a signal: retry. */
        }
        else
        {
            valid = false;
        }
    }

    *length = total;
    return valid;
}

/*
 * Write all bytes, repeating partial writes. Returns false on an error.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10.
 */
static bool time_sync_write_all(int descriptor, const char *text, size_t length)
{
    size_t written = 0U;
    bool valid = true;

    while ((written < length) && valid)
    {
        ssize_t count = write(descriptor, &text[written], length - written);

        if (count > 0)
        {
            written += (size_t)count;
        }
        else if ((count < 0) && (errno == EINTR))
        {
            /* Interrupted by a signal: retry. */
        }
        else
        {
            valid = false;
        }
    }

    return valid;
}

/*
 * Restore the last valid epoch for pre-NTP TLS certificate checks.
 * Design Document, Chapter 2, Section 2.1 (Telegram connection) and Chapter
 * 6, Section 6.2, Requirement 4.10.
 */
int time_sync_load_last_valid_time(time_sync_service_t *service,
                                   const char *path)
{
    char buffer[TIME_SYNC_FILE_BUFFER_SIZE];
    size_t length = 0U;
    int64_t parsed_time = 0;
    int descriptor;
    bool valid;

    if ((service == NULL) || (path == NULL))
    {
        return -1;
    }

    descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
    {
        return -1;
    }

    valid = time_sync_read_file(descriptor, buffer, sizeof(buffer), &length);
    if (close(descriptor) != 0)
    {
        valid = false;
    }
    if (!valid || !time_sync_parse_epoch(buffer, length, &parsed_time))
    {
        return -1;
    }

    service->last_valid_unix_time = parsed_time;
    service->has_synchronized_time = false;
    service->has_last_valid_time = true;
    return 0;
}

/*
 * Persist the last valid epoch for TLS certificate checks after restart.
 * A new file is created with mode 600 (owner only).
 * Design Document, Chapter 2, Section 2.1 (Telegram connection) and Chapter
 * 6, Section 6.2, Requirement 4.10.
 */
int time_sync_save_last_valid_time(const time_sync_service_t *service,
                                   const char *path)
{
    char text[TIME_SYNC_MAX_FORMATTED_LENGTH];
    size_t length;
    int descriptor;
    bool valid;

    if ((service == NULL) || (path == NULL) ||
        !service->has_last_valid_time || (service->last_valid_unix_time <= 0))
    {
        return -1;
    }

    descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                      (mode_t)(S_IRUSR | S_IWUSR));
    if (descriptor < 0)
    {
        return -1;
    }

    length = time_sync_format_epoch(service->last_valid_unix_time, text);
    valid = time_sync_write_all(descriptor, text, length);
    if (close(descriptor) != 0)
    {
        valid = false;
    }

    return valid ? 0 : -1;
}
