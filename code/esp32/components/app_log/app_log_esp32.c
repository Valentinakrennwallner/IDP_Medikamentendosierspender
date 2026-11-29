/*
 * ESP32 binding of the logging (task 5): static FreeRTOS queue, logging
 * thread with the lowest application priority, output through the ESP-IDF
 * logging functions (Requirement 5.1). This file is the only place that
 * calls ESP_LOG_LEVEL(); all other modules use the app_log API.
 *
 * Callers copy their entry into the queue with xQueueSend() and a zero
 * timeout, so they never wait for the UART (Requirement 5.4). The logging
 * thread prints one entry at a time; while it prints, the queue is free.
 * Messages from ESP-IDF and NimBLE themselves (boot, stack) are still
 * printed directly by those components.
 */
#include "app_log.h"

#include <stddef.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

/* Poll interval of app_log_flush(). */
#define APP_LOG_FLUSH_POLL_MS 10U

static StaticQueue_t app_log_queue_storage;
static uint8_t app_log_queue_buffer[APP_LOG_QUEUE_LENGTH * sizeof(app_log_entry_t)];
static QueueHandle_t app_log_queue = NULL;
static TaskHandle_t app_log_task_handle = NULL;
/* Entry being printed by the logging thread (too large for its stack). */
static app_log_entry_t app_log_printing;

static portMUX_TYPE app_log_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t app_log_dropped_total = 0U;
static uint32_t app_log_dropped_unreported = 0U;
static bool app_log_busy = false;
static bool app_log_enabled = false;

/*
 * ESP-IDF level of an app_log level. Design Document, Chapter 6,
 * Section 6.3, Requirement 5.2.
 */
static esp_log_level_t app_log_esp_level(app_log_level_t level)
{
    esp_log_level_t esp_level;

    switch (level)
    {
        case APP_LOG_LEVEL_ERROR:
            esp_level = ESP_LOG_ERROR;
            break;
        case APP_LOG_LEVEL_WARN:
            esp_level = ESP_LOG_WARN;
            break;
        default:
            esp_level = ESP_LOG_INFO;
            break;
    }
    return esp_level;
}

/*
 * Print one entry with the ESP-IDF logging functions: timestamp (ms since
 * boot), level and module come from ESP-IDF (Requirement 5.2).
 * Design Document, Chapter 6, Section 6.3, Requirements 5.1 to 5.3.
 */
static void app_log_print(const app_log_entry_t *entry)
{
    esp_log_level_t level = app_log_esp_level(entry->level);

    switch (entry->kind)
    {
        case APP_LOG_KIND_CODE:
            ESP_LOG_LEVEL(level, entry->module, "%s (code %ld)", entry->message,
                          (long)entry->code);
            break;
        case APP_LOG_KIND_ADDRESS:
            /* NimBLE stores the address least significant byte first. */
            ESP_LOG_LEVEL(level, entry->module, "BLE address %02X:%02X:%02X:%02X:%02X:%02X (%s)",
                          (unsigned int)entry->address[5], (unsigned int)entry->address[4],
                          (unsigned int)entry->address[3], (unsigned int)entry->address[2],
                          (unsigned int)entry->address[1], (unsigned int)entry->address[0],
                          entry->public_address ? "public" : "random");
            break;
        case APP_LOG_KIND_VERSION:
            ESP_LOG_LEVEL(level, entry->module, "Firmware started, version %s", entry->message);
            break;
        default:
            ESP_LOG_LEVEL(level, entry->module, "%s", entry->message);
            break;
    }
}

/*
 * Body of the logging thread: print every queued entry, then report
 * dropped messages once. Never returns.
 * Design Document, Chapter 2, Section 2.3 (Table 2, priority low), and
 * Chapter 6, Section 6.3, Requirement 5.4.
 */
static void app_log_task(void *argument)
{
    uint32_t dropped;

    (void)argument;
    for (;;)
    {
        if (xQueueReceive(app_log_queue, &app_log_printing, portMAX_DELAY) == pdTRUE)
        {
            portENTER_CRITICAL(&app_log_lock);
            app_log_busy = true;
            portEXIT_CRITICAL(&app_log_lock);

            app_log_print(&app_log_printing);

            portENTER_CRITICAL(&app_log_lock);
            dropped = app_log_dropped_unreported;
            app_log_dropped_unreported = 0U;
            portEXIT_CRITICAL(&app_log_lock);
            if (dropped != 0U)
            {
                ESP_LOG_LEVEL(ESP_LOG_WARN, "app_log", "Log messages dropped (code %lu)",
                              (unsigned long)dropped);
            }

            portENTER_CRITICAL(&app_log_lock);
            app_log_busy = false;
            portEXIT_CRITICAL(&app_log_lock);
        }
    }
}

/*
 * Copy an entry into the queue without waiting; count it if the queue is
 * full. Does nothing while logging is off.
 * Design Document, Chapter 6, Section 6.3, Requirement 5.4.
 */
static void app_log_enqueue(const app_log_entry_t *entry)
{
    if (app_log_enabled && (xQueueSend(app_log_queue, entry, 0U) != pdTRUE))
    {
        portENTER_CRITICAL(&app_log_lock);
        app_log_dropped_total++;
        app_log_dropped_unreported++;
        portEXIT_CRITICAL(&app_log_lock);
    }
}

/*
 * Build and queue a text or code message.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.4, and Section
 * 6.3, Requirement 5.4.
 */
static void app_log_submit(app_log_level_t level, const char *module, const char *message,
                           app_log_kind_t kind, int32_t code)
{
    app_log_entry_t entry;

    if (app_log_enabled)
    {
        (void)app_log_build_message(&entry, level, module, message, kind, code);
        app_log_enqueue(&entry);
    }
}

/*
 * Create the queue and the thread, queue the start-up message first.
 * Design Document, Chapter 6, Section 6.3, Requirements 5.3 and 5.4.
 */
bool app_log_init(const char *module, const char *version)
{
    app_log_entry_t entry;

    if (app_log_queue == NULL)
    {
        app_log_queue = xQueueCreateStatic(APP_LOG_QUEUE_LENGTH, sizeof(app_log_entry_t),
                                           app_log_queue_buffer, &app_log_queue_storage);
    }
    if ((app_log_queue == NULL) || (app_log_task_handle != NULL))
    {
        return false;
    }
    /* The start-up message is queued before the thread runs: first line. */
    (void)app_log_build_version(&entry, module, version);
    (void)xQueueSend(app_log_queue, &entry, 0U);
    if (xTaskCreate(app_log_task, "app_log", APP_LOG_TASK_STACK_BYTES, NULL,
                    APP_LOG_TASK_PRIORITY, &app_log_task_handle) != pdPASS)
    {
        app_log_task_handle = NULL;
        return false;
    }
    app_log_enabled = true;
    return true;
}

/*
 * Queue an info, warning or error message. Design Document, Chapter 6,
 * Section 6.3, Requirements 5.2 and 5.4.
 */
void app_log_info(const char *module, const char *message)
{
    app_log_submit(APP_LOG_LEVEL_INFO, module, message, APP_LOG_KIND_TEXT, 0);
}

void app_log_warn(const char *module, const char *message)
{
    app_log_submit(APP_LOG_LEVEL_WARN, module, message, APP_LOG_KIND_TEXT, 0);
}

void app_log_error(const char *module, const char *message)
{
    app_log_submit(APP_LOG_LEVEL_ERROR, module, message, APP_LOG_KIND_TEXT, 0);
}

/*
 * Queue a message with an integer code. Design Document, Chapter 6,
 * Section 6.3, Requirements 5.2 and 5.4.
 */
void app_log_info_code(const char *module, const char *message, int32_t code)
{
    app_log_submit(APP_LOG_LEVEL_INFO, module, message, APP_LOG_KIND_CODE, code);
}

void app_log_warn_code(const char *module, const char *message, int32_t code)
{
    app_log_submit(APP_LOG_LEVEL_WARN, module, message, APP_LOG_KIND_CODE, code);
}

void app_log_error_code(const char *module, const char *message, int32_t code)
{
    app_log_submit(APP_LOG_LEVEL_ERROR, module, message, APP_LOG_KIND_CODE, code);
}

/*
 * Queue the own BLE address. Design Document, Chapter 6, Section 6.2,
 * Requirements 4.4 and 4.8.
 */
void app_log_ble_address(const char *module, const uint8_t address[APP_LOG_ADDRESS_SIZE],
                         bool public_address)
{
    app_log_entry_t entry;

    if (app_log_enabled)
    {
        (void)app_log_build_address(&entry, module, address, public_address);
        app_log_enqueue(&entry);
    }
}

/*
 * Wait until the queue is empty and the thread idle, at most timeout_ms.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7, and Section
 * 6.3, Requirement 5.4.
 */
bool app_log_flush(uint32_t timeout_ms)
{
    const TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);
    const TickType_t start_ticks = xTaskGetTickCount();
    bool empty = false;

    while (app_log_enabled && !empty)
    {
        bool busy;

        portENTER_CRITICAL(&app_log_lock);
        busy = app_log_busy;
        portEXIT_CRITICAL(&app_log_lock);
        empty = (uxQueueMessagesWaiting(app_log_queue) == 0U) && !busy;
        if (!empty)
        {
            if ((xTaskGetTickCount() - start_ticks) >= timeout_ticks)
            {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(APP_LOG_FLUSH_POLL_MS));
        }
    }
    return empty;
}

/*
 * Number of dropped messages. Design Document, Chapter 6, Section 6.3,
 * Requirement 5.4.
 */
uint32_t app_log_dropped_count(void)
{
    uint32_t dropped;

    portENTER_CRITICAL(&app_log_lock);
    dropped = app_log_dropped_total;
    portEXIT_CRITICAL(&app_log_lock);
    return dropped;
}
