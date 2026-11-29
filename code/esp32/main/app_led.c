/*
 * Combined fault indication on the RGB LED (task 18, decision "flag no
 * schedule"): flashing red while a sensor fault or "no schedule and time"
 * is active, off when both are cleared. A mutex (not a spinlock) protects
 * the flags and the LED update together, because led_status_set() uses
 * GPIO and esp_timer calls that must not run in a critical section.
 */
#include "app_led.h"

#include <stddef.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "led_status.h"

static const char *APP_LED_LOG_TAG = "app_led";

static SemaphoreHandle_t app_led_lock = NULL;
static StaticSemaphore_t app_led_lock_storage;
static bool sensor_fault_active = false;
static bool no_schedule_active = false;

/*
 * Create the lock once. Design Document, Chapter 2, Section 2.3.
 */
bool app_led_init(void)
{
    if (app_led_lock == NULL)
    {
        app_led_lock = xSemaphoreCreateMutexStatic(&app_led_lock_storage);
    }
    return (app_led_lock != NULL);
}

/*
 * Store one flag and set the LED from both flags: flashing red if one is
 * active, otherwise off. Without the lock nothing is changed (fail closed:
 * the current indication stays). Design Document, Chapter 1, Section 1.2
 * (Table 1), and Chapter 6, Section 6.1, Requirements 2.6 and 3.3.
 */
static void app_led_update(bool *flag, bool active)
{
    esp_err_t result;

    if ((app_led_lock == NULL) || (xSemaphoreTake(app_led_lock, portMAX_DELAY) != pdTRUE))
    {
        ESP_LOGE(APP_LED_LOG_TAG, "LED lock not available");
        return;
    }
    *flag = active;
    result = led_status_set((sensor_fault_active || no_schedule_active) ? LED_STATUS_FAULT_FLASH
                                                                         : LED_STATUS_OFF);
    (void)xSemaphoreGive(app_led_lock);
    if (result != ESP_OK)
    {
        ESP_LOGE(APP_LED_LOG_TAG, "LED update failed: %s", esp_err_to_name(result));
    }
}

/*
 * Set or clear the sensor-fault indication. Design Document, Chapter 6,
 * Section 6.1, Requirements 2.6 and 2.7.
 */
void app_led_set_sensor_fault(bool active)
{
    app_led_update(&sensor_fault_active, active);
}

/*
 * Set or clear the "no schedule and time" indication. Design Document,
 * Chapter 6, Section 6.1, Requirement 3.3.
 */
void app_led_set_no_schedule(bool active)
{
    app_led_update(&no_schedule_active, active);
}
