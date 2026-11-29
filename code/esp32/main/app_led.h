#ifndef APP_LED_H
#define APP_LED_H

/*
 * Combination of the two fault indications that use the flashing red LED
 * (Design Document, Chapter 1, Section 1.2, Table 1): sensor fault
 * (weight-measurement thread, Requirement 2.6) and "no schedule and time"
 * (BLE thread, Requirement 3.3). The LED flashes while at least one is
 * active and is switched off only when both are cleared, so one thread
 * cannot switch off the other thread's indication. The dose evaluation
 * (task 21) extends this with its own LED states.
 * Design Document, Chapter 2, Section 2.1 (LED status display), and
 * Chapter 6, Section 6.1, Requirements 2.6 and 3.3.
 */

#include <stdbool.h>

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

#endif
