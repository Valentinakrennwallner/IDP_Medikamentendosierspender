#include "../src/config/device_config.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Host tests for the device configuration loader (Bluetooth address, PSK,
 * Telegram credentials).
 * Design Document, Chapter 6, Section 6.2, Requirements 4.6, 4.7 and 4.8.
 */

#define TEST_ADDRESS "A1:B2:C3:D4:E5:F6"
#define TEST_PSK "00112233445566778899aabbccddeeff0f1e2d3c4b5a69788796a5b4c3d2e1f0"
#define TEST_TOKEN "123456789:AAbb_cc-DD"
#define TEST_CHAT "-1001234567"

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "device_config_test: check failed at line %d\n", line);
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

/* Build a configuration text from the four device values. */
static void build(char *buffer, size_t capacity, const char *address, const char *psk,
                  const char *token, const char *chat)
{
    (void)snprintf(buffer, capacity,
                   "{\"ble_address\":\"%s\",\"psk_hex\":\"%s\","
                   "\"telegram\":{\"bot_token\":\"%s\",\"chat_id\":\"%s\"},"
                   "\"medications\":[],\"intakes\":[]}",
                   address, psk, token, chat);
}

/* Parse a configuration built from the four values. */
static device_config_result_t parse_values(const char *address, const char *psk,
                                           const char *token, const char *chat,
                                           device_config_t *config)
{
    char text[1024];

    build(text, sizeof(text), address, psk, token, chat);
    return device_config_parse(text, strlen(text), config);
}

/* Return 1 if every byte of the structure is zero. */
static int is_cleared(const device_config_t *config)
{
    const unsigned char *bytes = (const unsigned char *)config;
    size_t index;

    for (index = 0U; index < sizeof(*config); ++index)
    {
        if (bytes[index] != 0U)
        {
            return 0;
        }
    }
    return 1;
}

/* Requirements 4.7, 4.8: a valid configuration is read completely. */
static int test_valid_configuration(void)
{
    device_config_t config;

    CHECK(parse_values(TEST_ADDRESS, TEST_PSK, TEST_TOKEN, TEST_CHAT, &config) ==
          DEVICE_CONFIG_OK);
    CHECK(strcmp(config.ble_address, TEST_ADDRESS) == 0);
    CHECK(config.psk[0] == 0x00U);
    CHECK(config.psk[1] == 0x11U);
    CHECK(config.psk[15] == 0xFFU);
    CHECK(config.psk[31] == 0xF0U);
    CHECK(strcmp(config.bot_token, TEST_TOKEN) == 0);
    CHECK(strcmp(config.chat_id, TEST_CHAT) == 0);
    device_config_clear(&config);
    CHECK(is_cleared(&config) != 0);
    return 0;
}

/* Requirement 4.8: lower case is accepted and stored in upper case. */
static int test_address_normalised(void)
{
    device_config_t config;

    CHECK(parse_values("a1:b2:c3:d4:e5:f6", TEST_PSK, TEST_TOKEN, "42", &config) ==
          DEVICE_CONFIG_OK);
    CHECK(strcmp(config.ble_address, TEST_ADDRESS) == 0);
    CHECK(strcmp(config.chat_id, "42") == 0);
    return 0;
}

/* Requirement 4.8: placeholder, broadcast and malformed addresses fail. */
static int test_invalid_addresses(void)
{
    static const char *const addresses[] = {
        "00:00:00:00:00:00", "FF:FF:FF:FF:FF:FF", "ff:ff:ff:ff:ff:ff",
        "A1:B2:C3:D4:E5",    "A1:B2:C3:D4:E5:F6:", "A1-B2-C3-D4-E5-F6",
        "G1:B2:C3:D4:E5:F6", "A1B2:C3:D4:E5:F6:7", ""};
    device_config_t config;
    size_t index;

    for (index = 0U; index < (sizeof(addresses) / sizeof(addresses[0])); ++index)
    {
        CHECK(parse_values(addresses[index], TEST_PSK, TEST_TOKEN, TEST_CHAT, &config) ==
              DEVICE_CONFIG_INVALID_CONTENT);
        CHECK(is_cleared(&config) != 0);
    }
    return 0;
}

/* Requirement 4.7: wrong length, non-hex, placeholder and trivial keys fail. */
static int test_invalid_keys(void)
{
    static const char *const keys[] = {
        "REPLACE_WITH_64_HEX_CHARACTERS",
        "00112233445566778899aabbccddeeff0f1e2d3c4b5a69788796a5b4c3d2e1f",
        "00112233445566778899aabbccddeeff0f1e2d3c4b5a69788796a5b4c3d2e1f0a",
        "00112233445566778899aabbccddeeff0f1e2d3c4b5a69788796a5b4c3d2e1fg",
        "0000000000000000000000000000000000000000000000000000000000000000",
        "abababababababababababababababababababababababababababababababab",
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f",
        "fffefdfcfbfaf9f8f7f6f5f4f3f2f1f0efeeedecebeae9e8e7e6e5e4e3e2e1e0",
        "fdfeff000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c"};
    device_config_t config;
    size_t index;

    for (index = 0U; index < (sizeof(keys) / sizeof(keys[0])); ++index)
    {
        CHECK(parse_values(TEST_ADDRESS, keys[index], TEST_TOKEN, TEST_CHAT, &config) ==
              DEVICE_CONFIG_INVALID_CONTENT);
        CHECK(is_cleared(&config) != 0);
    }
    return 0;
}

/* Telegram: placeholders and malformed tokens or chat ids fail. */
static int test_invalid_telegram(void)
{
    static const char *const tokens[] = {
        "REPLACE_WITH_BOT_TOKEN", ":abc", "123:", "12a:abc", "123:ab c", "123:a:b", ""};
    static const char *const chats[] = {"REPLACE_WITH_CHAT_ID", "-", "12a",
                                        "123456789012345678901", "+42", ""};
    device_config_t config;
    size_t index;

    for (index = 0U; index < (sizeof(tokens) / sizeof(tokens[0])); ++index)
    {
        CHECK(parse_values(TEST_ADDRESS, TEST_PSK, tokens[index], TEST_CHAT, &config) ==
              DEVICE_CONFIG_INVALID_CONTENT);
    }
    for (index = 0U; index < (sizeof(chats) / sizeof(chats[0])); ++index)
    {
        CHECK(parse_values(TEST_ADDRESS, TEST_PSK, TEST_TOKEN, chats[index], &config) ==
              DEVICE_CONFIG_INVALID_CONTENT);
    }
    return 0;
}

/* Missing members, wrong types, broken JSON and bad arguments fail. */
static int test_structure_errors(void)
{
    static const char *const texts[] = {
        "{\"psk_hex\":\"" TEST_PSK "\",\"telegram\":{\"bot_token\":\"" TEST_TOKEN
        "\",\"chat_id\":\"1\"}}",
        "{\"ble_address\":\"" TEST_ADDRESS "\",\"telegram\":{\"bot_token\":\"" TEST_TOKEN
        "\",\"chat_id\":\"1\"}}",
        "{\"ble_address\":\"" TEST_ADDRESS "\",\"psk_hex\":\"" TEST_PSK "\"}",
        "{\"ble_address\":\"" TEST_ADDRESS "\",\"psk_hex\":\"" TEST_PSK
        "\",\"telegram\":\"x\"}",
        "{\"ble_address\":7,\"psk_hex\":\"" TEST_PSK "\",\"telegram\":{\"bot_token\":\"" TEST_TOKEN
        "\",\"chat_id\":\"1\"}}",
        "{\"ble_address\":\"" TEST_ADDRESS "\",\"psk_hex\":\"" TEST_PSK
        "\",\"telegram\":{\"bot_token\":\"" TEST_TOKEN "\",\"chat_id\":1}}"};
    device_config_t config;
    size_t index;

    for (index = 0U; index < (sizeof(texts) / sizeof(texts[0])); ++index)
    {
        CHECK(device_config_parse(texts[index], strlen(texts[index]), &config) ==
              DEVICE_CONFIG_INVALID_CONTENT);
    }
    CHECK(device_config_parse("{\"ble_address\":", 15U, &config) == DEVICE_CONFIG_PARSE_ERROR);
    CHECK(device_config_parse("[]", 2U, &config) == DEVICE_CONFIG_PARSE_ERROR);
    CHECK(device_config_parse("{} x", 4U, &config) == DEVICE_CONFIG_PARSE_ERROR);
    CHECK(device_config_parse(NULL, 2U, &config) == DEVICE_CONFIG_INVALID_ARGUMENT);
    CHECK(device_config_parse("{}", 0U, &config) == DEVICE_CONFIG_INVALID_ARGUMENT);
    CHECK(device_config_parse("{}", 2U, NULL) == DEVICE_CONFIG_INVALID_ARGUMENT);
    return 0;
}

/* The shipped example contains only placeholders and must be rejected. */
static int test_example_file_rejected(void)
{
    static char text[DEVICE_CONFIG_MAX_FILE_SIZE];
    device_config_t config;
    FILE *file = fopen(EXAMPLE_CONFIG_PATH, "r");
    size_t length;

    CHECK(file != NULL);
    length = fread(text, 1U, sizeof(text), file);
    (void)fclose(file);
    CHECK(length > 0U);
    CHECK(device_config_parse(text, length, &config) == DEVICE_CONFIG_INVALID_CONTENT);
    return 0;
}

/* Write a file with the given mode; returns 0 on success. */
static int write_file(const char *path, const char *text, mode_t mode)
{
    int descriptor;
    ssize_t written;

    (void)unlink(path);
    descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, mode);
    if (descriptor < 0)
    {
        return -1;
    }
    written = write(descriptor, text, strlen(text));
    (void)close(descriptor);
    if ((written < 0) || ((size_t)written != strlen(text)) || (chmod(path, mode) != 0))
    {
        return -1;
    }
    return 0;
}

/*
 * Requirement 4.6: mode 600 is accepted; group/other access, links, empty
 * files, invalid JSON and (as root only) another owner fail.
 */
static int test_load_file_checks(void)
{
    char directory[] = "/tmp/device_config_testXXXXXX";
    char file_path[128];
    char link_path[128];
    char text[1024];
    device_config_t config;

    CHECK(mkdtemp(directory) != NULL);
    (void)snprintf(file_path, sizeof(file_path), "%s/device.json", directory);
    (void)snprintf(link_path, sizeof(link_path), "%s/link.json", directory);
    build(text, sizeof(text), TEST_ADDRESS, TEST_PSK, TEST_TOKEN, TEST_CHAT);

    CHECK(write_file(file_path, text, 0600) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_OK);
    CHECK(strcmp(config.ble_address, TEST_ADDRESS) == 0);

    CHECK(symlink(file_path, link_path) == 0);
    CHECK(device_config_load(link_path, &config) == DEVICE_CONFIG_FILE_ERROR);
    CHECK(is_cleared(&config) != 0);

    CHECK(chmod(file_path, 0640) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_PERMISSIONS);
    CHECK(chmod(file_path, 0604) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_PERMISSIONS);

    CHECK(write_file(file_path, "", 0600) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_FILE_ERROR);

    /* Invalid JSON in a file with the right mode. */
    CHECK(write_file(file_path, "{\"ble_address\": ", 0600) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_PARSE_ERROR);
    CHECK(is_cleared(&config) != 0);

    /*
     * Another owner can only be set up by root (e.g. in the CI container);
     * the check is skipped where chown() is not permitted.
     */
    if (geteuid() == 0U)
    {
        CHECK(write_file(file_path, text, 0600) == 0);
        if (chown(file_path, (uid_t)65534, (gid_t)65534) == 0)
        {
            CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_PERMISSIONS);
        }
    }

    CHECK(unlink(link_path) == 0);
    CHECK(unlink(file_path) == 0);
    CHECK(device_config_load(file_path, &config) == DEVICE_CONFIG_FILE_ERROR);
    CHECK(device_config_load(directory, &config) == DEVICE_CONFIG_FILE_ERROR);
    CHECK(device_config_load(NULL, &config) == DEVICE_CONFIG_INVALID_ARGUMENT);
    CHECK(rmdir(directory) == 0);
    return 0;
}

/* Run the device configuration tests on the host. */
int main(void)
{
    if ((test_valid_configuration() != 0) || (test_address_normalised() != 0) ||
        (test_invalid_addresses() != 0) || (test_invalid_keys() != 0) ||
        (test_invalid_telegram() != 0) || (test_structure_errors() != 0) ||
        (test_example_file_rejected() != 0) || (test_load_file_checks() != 0))
    {
        (void)fputs("device config tests failed\n", stderr);
        return EXIT_FAILURE;
    }

    (void)puts("device config tests passed");
    return EXIT_SUCCESS;
}
