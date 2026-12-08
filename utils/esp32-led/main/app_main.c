#include <stddef.h>

#include "app_log.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_status.h"

#define FLASH_DURATION_MS 500U

/*
 * Flash each RGB channel in sequence forever for a visual wiring check.
 * Uses the LED interface from Design Document, Chapter 2, Section 2.1.
 */
void app_main(void)
{
    static const led_status_t colors[] = {
        LED_STATUS_RED,
        LED_STATUS_GREEN,
        LED_STATUS_BLUE,
    };

    if (!app_log_init("led_test", "0.1.0"))
    {
        ESP_LOGE("led_test", "Failed to initialize logging");
        return;
    }
    ESP_ERROR_CHECK(led_status_init());

    for (;;)
    {
        for (size_t index = 0U; index < (sizeof(colors) / sizeof(colors[0])); ++index)
        {
            ESP_ERROR_CHECK(led_status_set(colors[index]));
            vTaskDelay(pdMS_TO_TICKS(FLASH_DURATION_MS));
            ESP_ERROR_CHECK(led_status_set(LED_STATUS_OFF));
            vTaskDelay(pdMS_TO_TICKS(FLASH_DURATION_MS));
        }
    }
}
