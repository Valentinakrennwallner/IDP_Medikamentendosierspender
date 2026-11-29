#include "weight_monitor.h"

#include <math.h>
#include <stddef.h>

/*
 * Start in the normal state with an empty stability window and no
 * reference weight. Design Document, Chapter 2, Section 2.1, and Chapter 6,
 * Section 6.1, Requirements 2.4 and 2.7.
 */
void weight_monitor_init(weight_monitor_t *monitor)
{
    if (monitor != NULL)
    {
        sensor_fault_init(&monitor->fault);
        weight_stability_reset(&monitor->stability);
        monitor->has_reference = false;
        monitor->reference_grams = 0.0F;
        monitor->implausible_count = 0U;
        monitor->timer_started = false;
        monitor->last_stable_ms = 0U;
        monitor->no_stable_fault = false;
    }
}

/*
 * True if a measurement is due: every cycle in the normal state, every 10 s
 * during a sensor fault of the state machine. False on a missing argument.
 * Design Document, Chapter 6, Section 6.1, Requirement 2.7.
 */
bool weight_monitor_measurement_due(const weight_monitor_t *monitor, uint64_t now_ms)
{
    bool due = false;

    if (monitor != NULL)
    {
        due = sensor_fault_measurement_due(&monitor->fault, now_ms);
    }
    return due;
}

/*
 * True while any sensor fault is active: the state machine (single-sample
 * faults, confirmed implausible stable weights) or "no stable weight".
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6 and 2.7.
 */
static bool weight_monitor_fault_active(const weight_monitor_t *monitor)
{
    return (!sensor_fault_evaluation_allowed(&monitor->fault)) || monitor->no_stable_fault;
}

/*
 * Plausibility of a stable weight: within the range of the load cell
 * (Requirement 2.3) and, outside an intake window, at most 5 g from the
 * last accepted stable weight (Requirement 2.4).
 * Design Document, Chapter 6, Section 6.1, Requirements 2.3 and 2.4.
 */
static bool weight_monitor_stable_plausible(const weight_monitor_t *monitor,
                                            float stable_grams,
                                            bool intake_window_active)
{
    bool plausible = weight_in_range(stable_grams);

    if (plausible && (!intake_window_active) && monitor->has_reference &&
        (fabsf(stable_grams - monitor->reference_grams) >
         WEIGHT_MAXIMUM_OUTSIDE_WINDOW_CHANGE_GRAMS))
    {
        plausible = false;
    }
    return plausible;
}

/*
 * Feed a valid sample into the stability window and check a resulting
 * stable weight. Returns true and writes *stable_grams for a plausible
 * stable weight; returns false otherwise. Sets *confirmed_fault when the
 * third implausible stable weight in a row arrives (Requirement 2.5).
 * Design Document, Chapter 6, Section 6.1, Requirements 2.3 to 2.5.
 */
static bool weight_monitor_add_sample(weight_monitor_t *monitor,
                                      float sample_grams,
                                      bool intake_window_active,
                                      float *stable_grams,
                                      bool *confirmed_fault)
{
    bool accepted = false;

    *confirmed_fault = false;
    if (weight_stability_add(&monitor->stability, sample_grams, stable_grams))
    {
        if (weight_monitor_stable_plausible(monitor, *stable_grams, intake_window_active))
        {
            monitor->implausible_count = 0U;
            accepted = true;
        }
        else
        {
            monitor->implausible_count++;
            if (monitor->implausible_count >= WEIGHT_MONITOR_IMPLAUSIBLE_CONFIRMATIONS)
            {
                monitor->implausible_count = 0U;
                *confirmed_fault = true;
            }
        }
    }
    return accepted;
}

/*
 * Process the result of one weight_measure() call and fill *output.
 * Design Document, Chapter 3 (ESP32 flowchart), Chapter 4, Section 4.1
 * (Hazard 2), and Chapter 6, Section 6.1, Requirements 2.3 to 2.7.
 */
bool weight_monitor_process(weight_monitor_t *monitor,
                            weight_measure_status_t status,
                            const weight_measurement_t *measurement,
                            bool intake_window_active,
                            uint64_t now_ms,
                            weight_monitor_output_t *output)
{
    sensor_fault_action_t action;
    weight_measure_status_t effective_status = status;
    float stable_grams = 0.0F;
    bool accepted = false;
    bool confirmed_fault = false;
    bool fault_before;
    bool fault_after;

    if ((monitor == NULL) || (measurement == NULL) || (output == NULL))
    {
        return false;
    }

    output->led_request = WEIGHT_MONITOR_LED_NONE;
    output->report_sensor_fault = false;
    output->fault_no_stable_weight = false;
    output->sensor_recovered = false;
    output->stable_weight_available = false;
    output->stable_weight_grams = 0.0F;

    if (!monitor->timer_started)
    {
        monitor->timer_started = true;
        monitor->last_stable_ms = now_ms;
    }
    fault_before = weight_monitor_fault_active(monitor);

    if (status == WEIGHT_MEASURE_OK)
    {
        accepted = weight_monitor_add_sample(monitor, measurement->grams, intake_window_active,
                                             &stable_grams, &confirmed_fault);
        if (confirmed_fault)
        {
            /* Three implausible stable weights: sensor fault (Req. 2.5). */
            effective_status = WEIGHT_MEASURE_SENSOR_FAULT;
        }
    }
    else
    {
        /* No faulty sample may count towards a stable weight (Req. 2.5). */
        weight_stability_reset(&monitor->stability);
        monitor->implausible_count = 0U;
    }

    action = sensor_fault_update(&monitor->fault, effective_status, now_ms);
    if (action == SENSOR_FAULT_ACTION_ENTER_FAULT)
    {
        weight_stability_reset(&monitor->stability);
        monitor->implausible_count = 0U;
        monitor->has_reference = false;
        accepted = false;
    }
    else if (action == SENSOR_FAULT_ACTION_RESUME)
    {
        /* The 60 s without a stable weight count again from here. */
        monitor->last_stable_ms = now_ms;
    }
    else
    {
        /* SENSOR_FAULT_ACTION_NONE. */
    }

    if (accepted && sensor_fault_evaluation_allowed(&monitor->fault))
    {
        monitor->has_reference = true;
        monitor->reference_grams = stable_grams;
        monitor->last_stable_ms = now_ms;
        monitor->no_stable_fault = false;
        output->stable_weight_available = true;
        output->stable_weight_grams = stable_grams;
    }
    else if (sensor_fault_evaluation_allowed(&monitor->fault) && (!monitor->no_stable_fault) &&
             ((now_ms < monitor->last_stable_ms) ||
              ((now_ms - monitor->last_stable_ms) >= WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS)))
    {
        /* No stable weight for 60 s (fail closed). */
        monitor->no_stable_fault = true;
        monitor->has_reference = false;
    }
    else
    {
        /* Nothing new. */
    }

    fault_after = weight_monitor_fault_active(monitor);
    if ((!fault_before) && fault_after)
    {
        output->led_request = WEIGHT_MONITOR_LED_FAULT_FLASH;
        output->report_sensor_fault = true;
        output->fault_no_stable_weight = sensor_fault_evaluation_allowed(&monitor->fault);
    }
    else if (fault_before && (!fault_after))
    {
        output->led_request = WEIGHT_MONITOR_LED_OFF;
        output->sensor_recovered = true;
    }
    else
    {
        /* No change of the fault state. */
    }
    return true;
}
