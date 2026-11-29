#include "app_log_entry.h"

#include <stddef.h>
#include <string.h>

/* Module used when the caller's module name itself is invalid. */
static const char APP_LOG_OWN_MODULE[] = "app_log";
static const char APP_LOG_REJECTED[] = "Log message rejected";

/*
 * Length of text up to limit + 1 characters (stops early), so that an
 * overlong or unterminated-looking text is detected without reading far.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4.
 */
static size_t app_log_bounded_length(const char *text, size_t limit)
{
    size_t length = 0U;

    while ((length <= limit) && (text[length] != '\0'))
    {
        length++;
    }
    return length;
}

/*
 * True for a printable ASCII character (space to tilde).
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4.
 */
static bool app_log_is_printable(char character)
{
    return (character >= ' ') && (character <= '~');
}

/*
 * Module name: 1 to 15 characters from [a-z_].
 * Design Document, Chapter 6, Section 6.3, Requirement 5.2.
 */
bool app_log_module_is_valid(const char *module)
{
    bool valid = false;

    if (module != NULL)
    {
        size_t index;
        size_t length = app_log_bounded_length(module, APP_LOG_MODULE_MAX_LENGTH);
        valid = (length > 0U) && (length <= APP_LOG_MODULE_MAX_LENGTH);
        for (index = 0U; valid && (index < length); index++)
        {
            valid = ((module[index] >= 'a') && (module[index] <= 'z')) || (module[index] == '_');
        }
    }
    return valid;
}

/*
 * Message: 1 to 120 printable ASCII characters, no digits, no '%'.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4.
 */
bool app_log_message_is_valid(const char *message)
{
    bool valid = false;

    if (message != NULL)
    {
        size_t index;
        size_t length = app_log_bounded_length(message, APP_LOG_MESSAGE_MAX_LENGTH);
        valid = (length > 0U) && (length <= APP_LOG_MESSAGE_MAX_LENGTH);
        for (index = 0U; valid && (index < length); index++)
        {
            valid = app_log_is_printable(message[index]) &&
                    ((message[index] < '0') || (message[index] > '9')) &&
                    (message[index] != '%');
        }
    }
    return valid;
}

/*
 * Version: 1 to 31 printable ASCII characters, no '%'.
 * Design Document, Chapter 6, Section 6.3, Requirement 5.3.
 */
bool app_log_version_is_valid(const char *version)
{
    bool valid = false;

    if (version != NULL)
    {
        size_t index;
        size_t length = app_log_bounded_length(version, APP_LOG_VERSION_MAX_LENGTH);
        valid = (length > 0U) && (length <= APP_LOG_VERSION_MAX_LENGTH);
        for (index = 0U; valid && (index < length); index++)
        {
            valid = app_log_is_printable(version[index]) && (version[index] != '%');
        }
    }
    return valid;
}

/*
 * Copy a text that was checked before (length within capacity - 1).
 * Design Document, Chapter 6, Section 6.3, Requirement 5.2.
 */
static void app_log_copy(char *target, size_t capacity, const char *text)
{
    size_t length = app_log_bounded_length(text, capacity - 1U);

    if (length > (capacity - 1U))
    {
        length = capacity - 1U;
    }
    (void)memcpy(target, text, length);
    target[length] = '\0';
}

/*
 * Reset an entry and fill the replacement for a rejected message.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4.
 */
static void app_log_build_rejected(app_log_entry_t *entry, const char *module)
{
    (void)memset(entry, 0, sizeof(*entry));
    entry->level = APP_LOG_LEVEL_ERROR;
    entry->kind = APP_LOG_KIND_TEXT;
    app_log_copy(entry->module, sizeof(entry->module),
                 app_log_module_is_valid(module) ? module : APP_LOG_OWN_MODULE);
    app_log_copy(entry->message, sizeof(entry->message), APP_LOG_REJECTED);
}

/*
 * Build a text or code message, or its replacement.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4, and Section
 * 6.3, Requirement 5.2.
 */
bool app_log_build_message(app_log_entry_t *entry,
                           app_log_level_t level,
                           const char *module,
                           const char *message,
                           app_log_kind_t kind,
                           int32_t code)
{
    bool accepted = false;

    if (entry != NULL)
    {
        if (app_log_module_is_valid(module) && app_log_message_is_valid(message) &&
            ((kind == APP_LOG_KIND_TEXT) || (kind == APP_LOG_KIND_CODE)))
        {
            (void)memset(entry, 0, sizeof(*entry));
            entry->level = level;
            entry->kind = kind;
            entry->code = (kind == APP_LOG_KIND_CODE) ? code : 0;
            app_log_copy(entry->module, sizeof(entry->module), module);
            app_log_copy(entry->message, sizeof(entry->message), message);
            accepted = true;
        }
        else
        {
            app_log_build_rejected(entry, module);
        }
    }
    return accepted;
}

/*
 * Build the BLE address message, or its replacement.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.4 and 4.8.
 */
bool app_log_build_address(app_log_entry_t *entry,
                           const char *module,
                           const uint8_t address[APP_LOG_ADDRESS_SIZE],
                           bool public_address)
{
    bool accepted = false;

    if (entry != NULL)
    {
        if (app_log_module_is_valid(module) && (address != NULL))
        {
            (void)memset(entry, 0, sizeof(*entry));
            entry->level = APP_LOG_LEVEL_INFO;
            entry->kind = APP_LOG_KIND_ADDRESS;
            app_log_copy(entry->module, sizeof(entry->module), module);
            (void)memcpy(entry->address, address, APP_LOG_ADDRESS_SIZE);
            entry->public_address = public_address;
            accepted = true;
        }
        else
        {
            app_log_build_rejected(entry, module);
        }
    }
    return accepted;
}

/*
 * Build the start-up message with the version, or its replacement.
 * Design Document, Chapter 6, Section 6.3, Requirement 5.3.
 */
bool app_log_build_version(app_log_entry_t *entry, const char *module, const char *version)
{
    bool accepted = false;

    if (entry != NULL)
    {
        if (app_log_module_is_valid(module) && app_log_version_is_valid(version))
        {
            (void)memset(entry, 0, sizeof(*entry));
            entry->level = APP_LOG_LEVEL_INFO;
            entry->kind = APP_LOG_KIND_VERSION;
            app_log_copy(entry->module, sizeof(entry->module), module);
            app_log_copy(entry->message, sizeof(entry->message), version);
            accepted = true;
        }
        else
        {
            app_log_build_rejected(entry, module);
        }
    }
    return accepted;
}
