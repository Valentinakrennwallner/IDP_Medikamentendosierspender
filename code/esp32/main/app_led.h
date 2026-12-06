#ifndef APP_LED_H
#define APP_LED_H

/*
 * The single owner of the RGB LED while the threads run (Design Document,
 * Chapter 1, Section 1.2, Table 1). It combines:
 *
 * - four fault indications, each shown as flashing red: sensor fault
 *   (weight-measurement thread, Requirement 2.6), "no schedule and time"
 *   (BLE thread, Requirement 3.3), incorrect filling (Requirement 2.10) and
 *   "no valid time" during the evaluation (dose-evaluation thread, Table 1);
 * - the colour of the last evaluation result (dose-evaluation thread,
 *   Requirement 1.8): off, green, blue or red.
 *
 * While at least one fault is active the LED flashes red; when all faults
 * are cleared it shows the last result again. The day-end sequence sets the
 * LED directly with led_status_prepare_for_deep_sleep() after the threads
 * have stopped evaluating.
 * Design Document, Chapter 2, Section 2.1 (LED status display), and
 * Chapter 6, Section 6.1, Requirements 1.8, 2.6, 2.10 and 3.3.
 */

#include <stdbool.h>

#include "led_status.h"

/*
 * Create the lock; call once after led_status_init(), before the threads
 * start. Returns false if the lock could not be created.
 * Design Document, Chapter 2, Section 2.3.
 */
bool app_led_init(void);

/*
 * Set or clear the sensor-fault indication (weight-measurement thread).
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6 and 2.7.
 */
void app_led_set_sensor_fault(bool active);

/*
 * Set or clear the "no schedule and time" indication (BLE thread).
 * Design Document, Chapter 6, Section 6.1, Requirement 3.3.
 */
void app_led_set_no_schedule(bool active);

/*
 * Set or clear the incorrect-filling indication (dose-evaluation thread).
 * Design Document, Chapter 6, Section 6.1, Requirement 2.10.
 */
void app_led_set_filling_error(bool active);

/*
 * Set or clear the "no valid time" indication during the evaluation
 * (dose-evaluation thread). Design Document, Chapter 1, Section 1.2
 * (Table 1), and Chapter 6, Section 6.1, Requirement 3.3.
 */
void app_led_set_no_time(bool active);

/*
 * Set the colour of the last evaluation result: LED_STATUS_OFF, _GREEN,
 * _BLUE or _RED (other values are ignored). Shown while no fault is active.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.8.
 */
void app_led_set_result(led_status_t colour);

#endif
