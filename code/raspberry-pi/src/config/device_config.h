#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#include "../../../protocol/include/secure_channel.h"

#include <stddef.h>
#include <stdint.h>

/*
 * Device settings of the gateway (Raspberry Pi), read from the same
 * configuration file as the intake schedule (config/device.example.json):
 * the Bluetooth address of the ESP32, the pre-shared key and the Telegram
 * bot credentials. The schedule itself is read by schedule_load().
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication and
 * encryption, Telegram connection), and Chapter 6, Section 6.2,
 * Requirements 4.6, 4.7 and 4.8.
 *
 * The structure holds secrets (PSK, bot token): never log any member, and
 * clear it with device_config_clear() when it is no longer needed.
 */

/* "XX:XX:XX:XX:XX:XX" plus NUL; same size as BLE_CENTRAL_ADDRESS_SIZE. */
#define DEVICE_CONFIG_ADDRESS_SIZE 18U
/* Same limits as the Telegram module (TELEGRAM_*_MAX_LENGTH) plus NUL. */
#define DEVICE_CONFIG_BOT_TOKEN_CAPACITY 129U
#define DEVICE_CONFIG_CHAT_ID_CAPACITY 129U
/* Largest accepted configuration file (same as SCHEDULE_MAX_FILE_SIZE). */
#define DEVICE_CONFIG_MAX_FILE_SIZE 65536U

typedef enum
{
    DEVICE_CONFIG_OK = 0,
    DEVICE_CONFIG_INVALID_ARGUMENT = -1,
    DEVICE_CONFIG_FILE_ERROR = -2,
    DEVICE_CONFIG_PERMISSIONS = -3,
    DEVICE_CONFIG_PARSE_ERROR = -4,
    /* A member is missing, a placeholder, or has the wrong format. */
    DEVICE_CONFIG_INVALID_CONTENT = -5
} device_config_result_t;

typedef struct
{
    /* Canonical upper-case address of the ESP32 (Requirement 4.8). */
    char ble_address[DEVICE_CONFIG_ADDRESS_SIZE];
    /* 256-bit pre-shared key (Requirement 4.7). */
    uint8_t psk[SECURE_CHANNEL_PSK_SIZE];
    char bot_token[DEVICE_CONFIG_BOT_TOKEN_CAPACITY];
    char chat_id[DEVICE_CONFIG_CHAT_ID_CAPACITY];
} device_config_t;

/*
 * Parse and validate the members "ble_address", "psk_hex" and
 * "telegram" {"bot_token", "chat_id"}; other members are ignored. The whole
 * text must be one JSON object. On any error *config is cleared.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.7 and 4.8.
 */
device_config_result_t device_config_parse(const char *json_text,
                                           size_t json_length,
                                           device_config_t *config);

/*
 * Read the configuration file and parse it with device_config_parse(). The
 * file must be a regular file (no symbolic link) owned by the current user
 * with no group or other permissions (mode 600). The read buffer is cleared
 * afterwards. Not reentrant: call it once at start-up.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.6, 4.7 and 4.8.
 */
device_config_result_t device_config_load(const char *path,
                                          device_config_t *config);

/*
 * Overwrite all members, including the key and the token, with zeros.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.7.
 */
void device_config_clear(device_config_t *config);

#endif
