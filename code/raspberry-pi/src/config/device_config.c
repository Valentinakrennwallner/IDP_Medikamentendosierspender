/*
 * _POSIX_C_SOURCE is set by CMake (target_compile_definitions) for open()
 * flags, fstat() and geteuid(), so this file needs no reserved-macro
 * #define (MISRA C:2012 Rule 21.1).
 */
#include "device_config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * JSON parsing uses the json-c library (https://github.com/json-c/json-c,
 * MIT licence), as in the schedule module. It allocates memory internally;
 * parsing happens once at start-up, outside the safety-critical runtime path.
 */
#include <json-c/json.h>

#define DEVICE_CONFIG_PSK_HEX_LENGTH (2U * SECURE_CHANNEL_PSK_SIZE)
#define DEVICE_CONFIG_ADDRESS_LENGTH (DEVICE_CONFIG_ADDRESS_SIZE - 1U)
#define DEVICE_CONFIG_CHAT_ID_MAX_DIGITS 20U

/* File buffer; device_config_load() is called once at start-up. */
static char device_config_file_buffer[DEVICE_CONFIG_MAX_FILE_SIZE + 1U];

/*
 * Overwrite bytes or characters through a volatile pointer, so that the
 * compiler cannot remove the clearing of secrets as a dead store.
 */
static void device_config_wipe_bytes(volatile uint8_t *bytes, size_t size)
{
    size_t index;

    for (index = 0U; index < size; ++index)
    {
        bytes[index] = 0U;
    }
}

static void device_config_wipe_chars(volatile char *characters, size_t size)
{
    size_t index;

    for (index = 0U; index < size; ++index)
    {
        characters[index] = '\0';
    }
}

/* Return the value 0-15 of a hexadecimal digit, or -1 for other characters. */
static int device_config_hex_value(char character)
{
    int value = -1;

    if ((character >= '0') && (character <= '9'))
    {
        value = (int)character - (int)'0';
    }
    else if ((character >= 'a') && (character <= 'f'))
    {
        value = ((int)character - (int)'a') + 10;
    }
    else if ((character >= 'A') && (character <= 'F'))
    {
        value = ((int)character - (int)'A') + 10;
    }
    else
    {
        /* Not a hexadecimal digit. */
    }

    return value;
}

/*
 * Return the string of a member of root if it exists, is a JSON string and
 * its length is in [1, max_length]; NULL otherwise.
 */
static const char *device_config_get_string(const json_object *root, const char *key,
                                            size_t max_length, size_t *length)
{
    json_object *value = NULL;
    const char *text = NULL;

    if (json_object_object_get_ex(root, key, &value) &&
        json_object_is_type(value, json_type_string))
    {
        size_t text_length = (size_t)json_object_get_string_len(value);

        if ((text_length > 0U) && (text_length <= max_length))
        {
            text = json_object_get_string(value);
            *length = text_length;
        }
    }

    return text;
}

/*
 * Accept a XX:XX:XX:XX:XX:XX address, store it in upper case and reject
 * 00:00:00:00:00:00 (placeholder of the example file) and
 * FF:FF:FF:FF:FF:FF (broadcast).
 * Design Document, Chapter 6, Section 6.2, Requirement 4.8.
 */
static bool device_config_parse_address(const json_object *root, device_config_t *config)
{
    size_t length = 0U;
    const char *text = device_config_get_string(root, "ble_address",
                                                DEVICE_CONFIG_ADDRESS_LENGTH, &length);
    static const char upper_digits[] = "0123456789ABCDEF";
    bool valid = (text != NULL) && (length == DEVICE_CONFIG_ADDRESS_LENGTH);
    bool all_zero = true;
    bool all_ff = true;
    size_t index;

    for (index = 0U; valid && (index < DEVICE_CONFIG_ADDRESS_LENGTH); ++index)
    {
        char character = text[index];
        int digit = device_config_hex_value(character);

        if (((index + 1U) % 3U) == 0U)
        {
            valid = (character == ':');
        }
        else if (digit < 0)
        {
            valid = false;
        }
        else
        {
            /* Store the digit in upper case. */
            character = upper_digits[digit];
            all_zero = all_zero && (digit == 0);
            all_ff = all_ff && (digit == 15);
        }
        config->ble_address[index] = character;
    }
    config->ble_address[DEVICE_CONFIG_ADDRESS_LENGTH] = '\0';

    return valid && !all_zero && !all_ff;
}

/*
 * Reject a key whose bytes all have the same difference (all equal,
 * counting up or down by one), the same rule as persistence_psk_is_acceptable()
 * on the ESP32, so that both devices refuse the same trivial keys.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
static bool device_config_psk_is_acceptable(const uint8_t psk[SECURE_CHANNEL_PSK_SIZE])
{
    uint8_t step = (uint8_t)(psk[1] - psk[0]);
    bool constant_step = true;
    size_t index;

    for (index = 2U; (index < SECURE_CHANNEL_PSK_SIZE) && constant_step; ++index)
    {
        constant_step = ((uint8_t)(psk[index] - psk[index - 1U]) == step);
    }

    return !(constant_step && ((step == 0U) || (step == 1U) || (step == 0xFFU)));
}

/*
 * Decode the 64 hexadecimal characters of "psk_hex" into the 32-byte key.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
static bool device_config_parse_psk(const json_object *root, device_config_t *config)
{
    size_t length = 0U;
    const char *text = device_config_get_string(root, "psk_hex",
                                                DEVICE_CONFIG_PSK_HEX_LENGTH, &length);
    bool valid = (text != NULL) && (length == DEVICE_CONFIG_PSK_HEX_LENGTH);
    size_t index;

    for (index = 0U; valid && (index < SECURE_CHANNEL_PSK_SIZE); ++index)
    {
        int high = device_config_hex_value(text[2U * index]);
        int low = device_config_hex_value(text[(2U * index) + 1U]);

        if ((high < 0) || (low < 0))
        {
            valid = false;
        }
        else
        {
            config->psk[index] = (uint8_t)(((uint32_t)high * 16U) + (uint32_t)low);
        }
    }

    return valid && device_config_psk_is_acceptable(config->psk);
}

/*
 * Accept a bot token of the form <digits>:<letters, digits, '_' or '-'>,
 * the alphabet the Telegram module accepts; the placeholder of the example
 * file has no ':' and is rejected.
 */
static bool device_config_token_is_valid(const char *token, size_t length)
{
    size_t index;
    size_t separator = length;
    bool valid = true;

    for (index = 0U; valid && (index < length); ++index)
    {
        char character = token[index];
        bool is_digit = (character >= '0') && (character <= '9');
        bool is_letter = ((character >= 'A') && (character <= 'Z')) ||
                         ((character >= 'a') && (character <= 'z'));

        if (character == ':')
        {
            valid = (separator == length);
            separator = index;
        }
        else if (separator == length)
        {
            valid = is_digit;
        }
        else
        {
            valid = is_digit || is_letter || (character == '_') || (character == '-');
        }
    }

    return valid && (separator > 0U) && ((separator + 1U) < length);
}

/* Accept a numeric chat id with an optional leading '-' (group chats). */
static bool device_config_chat_id_is_valid(const char *chat_id, size_t length)
{
    size_t start = (chat_id[0] == '-') ? 1U : 0U;
    size_t index;
    bool valid = (length > start) && ((length - start) <= DEVICE_CONFIG_CHAT_ID_MAX_DIGITS);

    for (index = start; valid && (index < length); ++index)
    {
        valid = (chat_id[index] >= '0') && (chat_id[index] <= '9');
    }

    return valid;
}

/*
 * Read the "telegram" object with "bot_token" and "chat_id".
 * Design Document, Chapter 2, Section 2.1 (Telegram connection).
 */
static bool device_config_parse_telegram(const json_object *root, device_config_t *config)
{
    json_object *telegram = NULL;
    const char *token = NULL;
    const char *chat_id = NULL;
    size_t token_length = 0U;
    size_t chat_id_length = 0U;
    bool valid = json_object_object_get_ex(root, "telegram", &telegram) &&
                 json_object_is_type(telegram, json_type_object);

    if (valid)
    {
        token = device_config_get_string(telegram, "bot_token",
                                         DEVICE_CONFIG_BOT_TOKEN_CAPACITY - 1U, &token_length);
        chat_id = device_config_get_string(telegram, "chat_id",
                                           DEVICE_CONFIG_CHAT_ID_CAPACITY - 1U, &chat_id_length);
        valid = (token != NULL) && (chat_id != NULL) &&
                device_config_token_is_valid(token, token_length) &&
                device_config_chat_id_is_valid(chat_id, chat_id_length);
    }
    if (valid)
    {
        (void)memcpy(config->bot_token, token, token_length);
        config->bot_token[token_length] = '\0';
        (void)memcpy(config->chat_id, chat_id, chat_id_length);
        config->chat_id[chat_id_length] = '\0';
    }

    return valid;
}

/*
 * Clear all members of the device configuration.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
void device_config_clear(device_config_t *config)
{
    if (config != NULL)
    {
        device_config_wipe_chars(config->ble_address, sizeof(config->ble_address));
        device_config_wipe_bytes(config->psk, sizeof(config->psk));
        device_config_wipe_chars(config->bot_token, sizeof(config->bot_token));
        device_config_wipe_chars(config->chat_id, sizeof(config->chat_id));
    }
}

/*
 * Parse the device members of the configuration text; on any error the
 * output is cleared so that no partial key or token remains.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.7 and 4.8.
 */
device_config_result_t device_config_parse(const char *json_text,
                                           size_t json_length,
                                           device_config_t *config)
{
    device_config_result_t result = DEVICE_CONFIG_OK;
    json_tokener *tokener = NULL;
    json_object *root = NULL;

    if ((json_text == NULL) || (config == NULL) || (json_length == 0U) ||
        (json_length > DEVICE_CONFIG_MAX_FILE_SIZE))
    {
        result = DEVICE_CONFIG_INVALID_ARGUMENT;
    }
    else
    {
        device_config_clear(config);
        tokener = json_tokener_new();
        if (tokener == NULL)
        {
            result = DEVICE_CONFIG_PARSE_ERROR;
        }
    }

    if (result == DEVICE_CONFIG_OK)
    {
        json_tokener_set_flags(tokener, JSON_TOKENER_STRICT);
        root = json_tokener_parse_ex(tokener, json_text, (int)json_length);
        if ((root == NULL) || (json_tokener_get_error(tokener) != json_tokener_success) ||
            (json_tokener_get_parse_end(tokener) != json_length) ||
            !json_object_is_type(root, json_type_object))
        {
            result = DEVICE_CONFIG_PARSE_ERROR;
        }
        else if (!device_config_parse_address(root, config) ||
                 !device_config_parse_psk(root, config) ||
                 !device_config_parse_telegram(root, config))
        {
            result = DEVICE_CONFIG_INVALID_CONTENT;
        }
        else
        {
            /* All device members are valid. */
        }
    }

    if (root != NULL)
    {
        (void)json_object_put(root);
    }
    if (tokener != NULL)
    {
        json_tokener_free(tokener);
    }
    if ((result != DEVICE_CONFIG_OK) && (config != NULL))
    {
        device_config_clear(config);
    }

    return result;
}

/* Read the whole file into device_config_file_buffer; false on error. */
static bool device_config_read_all(int descriptor, size_t size)
{
    size_t total = 0U;
    bool valid = true;

    while ((total < size) && valid)
    {
        ssize_t count = read(descriptor, &device_config_file_buffer[total], size - total);

        if (count > 0)
        {
            total += (size_t)count;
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
 * Open the configuration file without following symbolic links, require a
 * regular file owned by the current user with mode 600, read and parse it,
 * and clear the read buffer, which holds the key and the token.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.6, 4.7 and 4.8.
 */
device_config_result_t device_config_load(const char *path,
                                          device_config_t *config)
{
    device_config_result_t result = DEVICE_CONFIG_OK;
    struct stat status;
    int descriptor = -1;

    if ((path == NULL) || (config == NULL))
    {
        result = DEVICE_CONFIG_INVALID_ARGUMENT;
    }
    else
    {
        device_config_clear(config);
        descriptor = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if ((descriptor < 0) || (fstat(descriptor, &status) != 0) || !S_ISREG(status.st_mode))
        {
            result = DEVICE_CONFIG_FILE_ERROR;
        }
    }

    if (result == DEVICE_CONFIG_OK)
    {
        if ((status.st_uid != geteuid()) ||
            ((status.st_mode & (mode_t)(S_IRWXG | S_IRWXO)) != 0U))
        {
            result = DEVICE_CONFIG_PERMISSIONS;
        }
        else if ((status.st_size <= 0) ||
                 (status.st_size > (off_t)DEVICE_CONFIG_MAX_FILE_SIZE) ||
                 !device_config_read_all(descriptor, (size_t)status.st_size))
        {
            result = DEVICE_CONFIG_FILE_ERROR;
        }
        else
        {
            device_config_file_buffer[(size_t)status.st_size] = '\0';
            result = device_config_parse(device_config_file_buffer,
                                         (size_t)status.st_size, config);
        }
    }

    if (descriptor >= 0)
    {
        (void)close(descriptor);
    }
    device_config_wipe_chars(device_config_file_buffer, sizeof(device_config_file_buffer));

    return result;
}
