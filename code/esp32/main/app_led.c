/*
 * The single owner of the RGB LED while the threads run (tasks 18 and 21):
 * flashing red while any fault indication is active, otherwise the colour
 * of the last evaluation result. A mutex (not a spinlock) protects the
 * state and the LED update together, because led_status_set() uses GPIO
 * and esp_timer calls that must not run in a critical section.
 */
#include "app_led.h"

#include <stddef.h>

#include "app_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *APP_LED_LOG_TAG = "app_led";

/* Fault indications, one bit each. */
#define APP_LED_FAULT_SENSOR 0x01U
#define APP_LED_FAULT_NO_SCHEDULE 0x02U
#define APP_LED_FAULT_FILLING 0x04U
#define APP_LED_FAULT_NO_TIME 0x08U

static SemaphoreHandle_t app_led_lock = NULL;
static StaticSemaphore_t app_led_lock_storage;
static uint32_t active_faults = 0U;
static led_status_t result_colour = LED_STATUS_OFF;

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
 * Change the state (fault bit and/or result colour) and set the LED:
 * flashing red if a fault is active, otherwise the result colour. Without
 * the lock nothing is changed (the current indication stays).
 * Design Document, Chapter 1, Section 1.2 (Table 1), and Chapter 6,
 * Section 6.1, Requirements 1.8, 2.6, 2.10 and 3.3.
 */
static void app_led_update(uint32_t fault_bit, bool fault_active, bool set_colour,
                           led_status_t colour)
{
    esp_err_t result;

    if ((app_led_lock == NULL) || (xSemaphoreTake(app_led_lock, portMAX_DELAY) != pdTRUE))
    {
        app_log_error(APP_LED_LOG_TAG, "LED lock not available");
        return;
    }
    if (fault_active)
    {
        active_faults |= fault_bit;
    }
    else
    {
        active_faults &= ~fault_bit;
    }
    if (set_colour)
    {
        result_colour = colour;
    }
    result = led_status_set((active_faults != 0U) ? LED_STATUS_FAULT_FLASH : result_colour);
    (void)xSemaphoreGive(app_led_lock);
    if (result != ESP_OK)
    {
        app_log_error_code(APP_LED_LOG_TAG, "LED update failed", (int32_t)result);
    }
}

/*
 * Set or clear the sensor-fault indication. Design Document, Chapter 6,
 * Section 6.1, Requirements 2.6 and 2.7.
 */
void app_led_set_sensor_fault(bool active)
{
    app_led_update(APP_LED_FAULT_SENSOR, active, false, LED_STATUS_OFF);
}

/*
 * Set or clear the "no schedule and time" indication. Design Document,
 * Chapter 6, Section 6.1, Requirement 3.3.
 */
void app_led_set_no_schedule(bool active)
{
    app_led_update(APP_LED_FAULT_NO_SCHEDULE, active, false, LED_STATUS_OFF);
}

/*
 * Set or clear the incorrect-filling indication. Design Document,
 * Chapter 6, Section 6.1, Requirement 2.10.
 */
void app_led_set_filling_error(bool active)
{
    app_led_update(APP_LED_FAULT_FILLING, active, false, LED_STATUS_OFF);
}

/*
 * Set or clear the "no valid time" indication. Design Document, Chapter 1,
 * Section 1.2 (Table 1), and Chapter 6, Section 6.1, Requirement 3.3.
 */
void app_led_set_no_time(bool active)
{
    app_led_update(APP_LED_FAULT_NO_TIME, active, false, LED_STATUS_OFF);
}

/*
 * Set the colour of the last evaluation result; only off, green, blue and
 * red are accepted. Design Document, Chapter 6, Section 6.1,
 * Requirement 1.8.
 */
void app_led_set_result(led_status_t colour)
{
    if ((colour == LED_STATUS_OFF) || (colour == LED_STATUS_GREEN) ||
        (colour == LED_STATUS_BLUE) || (colour == LED_STATUS_RED))
    {
        /* A fault bit of 0 changes no fault indication. */
        app_led_update(0U, false, true, colour);
    }
}
