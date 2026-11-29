#ifndef WEIGHT_MONITOR_H
#define WEIGHT_MONITOR_H

/*
 * Per-cycle logic of the weight-measurement thread, without FreeRTOS or
 * hardware dependencies: combines the sensor-fault state machine
 * (components/sensor_fault), the stability window (components/weight) and
 * the plausibility checks of the stable weight. The FreeRTOS task in
 * main/weight_task.c calls weight_measure() (electrical checks of single
 * samples) and passes the result here.
 *
 * The range check (Requirement 2.3) and the 5 g change check outside an
 * intake window (Requirement 2.4) apply to the STABLE weight, the 5 g check
 * against the last accepted stable weight. Short forces while a tablet is
 * taken out therefore do not count as a sensor fault (fix after the task 21
 * hardware test). An implausible stable weight is confirmed with the next
 * two stable weights (Requirement 2.5). In addition, no stable weight for
 * WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS counts as a sensor fault; it ends with
 * the first plausible stable weight.
 *
 * Design Document, Chapter 2, Section 2.1 (weight measurement module) and
 * Section 2.3 (Table 2, thread priorities), Chapter 3 (ESP32 flowchart),
 * and Chapter 6, Section 6.1, Requirements 2.3 to 2.7.
 */

#include <stdbool.h>
#include <stdint.h>

#include "sensor_fault.h"
#include "weight.h"

/* Stable weights that must all be implausible for a sensor fault (Req. 2.5). */
#define WEIGHT_MONITOR_IMPLAUSIBLE_CONFIRMATIONS 3U
/* No stable weight for this long counts as a sensor fault (group decision). */
#define WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS UINT64_C(60000)

/* LED change the caller must make after weight_monitor_process(). */
typedef enum
{
    /* Leave the LED as it is. */
    WEIGHT_MONITOR_LED_NONE = 0,
    /* A sensor fault starts: flashing red (Requirement 2.6). */
    WEIGHT_MONITOR_LED_FAULT_FLASH = 1,
    /* The sensor fault has ended: clear the sensor-fault indication. */
    WEIGHT_MONITOR_LED_OFF = 2
} weight_monitor_led_t;

typedef struct
{
    sensor_fault_t fault;
    weight_stability_t stability;
    /* Last accepted stable weight, reference of the 5 g check (Req. 2.4). */
    bool has_reference;
    float reference_grams;
    /* Consecutive implausible stable weights (Requirement 2.5). */
    uint32_t implausible_count;
    /* Monotonic time of the last accepted stable weight (or start/resume). */
    bool timer_started;
    uint64_t last_stable_ms;
    /* Sensor fault "no stable weight for 60 s" is active. */
    bool no_stable_fault;
} weight_monitor_t;

/* Result of one measurement cycle for the caller. */
typedef struct
{
    weight_monitor_led_t led_request;
    /* True once per fault: report the sensor fault to the Raspberry Pi. */
    bool report_sensor_fault;
    /*
     * With report_sensor_fault: true if the cause is "no stable weight for
     * 60 s" (measured every cycle until a stable weight), false for a fault
     * of the state machine (rechecked every 10 s).
     */
    bool fault_no_stable_weight;
    /* True once when the fault has ended (evaluation resumes). */
    bool sensor_recovered;
    /* True if a new plausible stable weight may be passed on. */
    bool stable_weight_available;
    /* Only valid if stable_weight_available is true. */
    float stable_weight_grams;
} weight_monitor_output_t;

/*
 * Start in the normal state with an empty stability window and no
 * reference weight. Design Document, Chapter 2, Section 2.1, and Chapter 6,
 * Section 6.1, Requirements 2.4 and 2.7.
 */
void weight_monitor_init(weight_monitor_t *monitor);

/*
 * True if a measurement is due: every cycle in the normal state (also
 * during the "no stable weight" fault), every 10 s during a sensor fault of
 * the state machine. False on a missing argument.
 * Design Document, Chapter 6, Section 6.1, Requirement 2.7.
 */
bool weight_monitor_measurement_due(const weight_monitor_t *monitor, uint64_t now_ms);

/*
 * Process the result of one weight_measure() call and fill *output.
 * - A faulty status empties the stability window.
 * - A valid sample enters the stability window; a resulting stable weight
 *   is checked: within -5 g to 100 g and, outside an intake window, at most
 *   5 g from the last accepted stable weight. A plausible stable weight is
 *   accepted (new reference) and passed on; three implausible stable
 *   weights in a row count as a sensor fault.
 * - No accepted stable weight for WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS is a
 *   sensor fault that ends with the next plausible stable weight.
 * Entering a sensor fault drops the reference weight, so the first stable
 * weight after the fault is accepted. Returns false and changes nothing on
 * a missing argument. Design Document, Chapter 3 (ESP32 flowchart),
 * Chapter 4, Section 4.1 (Hazard 2), and Chapter 6, Section 6.1,
 * Requirements 2.3 to 2.7.
 */
bool weight_monitor_process(weight_monitor_t *monitor,
                            weight_measure_status_t status,
                            const weight_measurement_t *measurement,
                            bool intake_window_active,
                            uint64_t now_ms,
                            weight_monitor_output_t *output);

#endif
