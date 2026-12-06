#include <stdio.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "weight_monitor.h"

/*
 * Host tests for the per-cycle logic of the weight-measurement thread
 * (components/weight_monitor). The measurement results are passed in
 * directly and the clock is injected in milliseconds, so no HX711, timer
 * or FreeRTOS is needed. Design Document, Chapter 3 (ESP32 flowchart) and
 * Chapter 6, Section 6.1, Requirements 2.3 to 2.7.
 */

#define PERIOD_MS 1000U

/*
 * Link-only stubs for the HX711 driver in weight.c. weight_monitor only
 * uses the stability window, so the sensor is never accessed; a call
 * aborts the test.
 */
esp_err_t gpio_config(const gpio_config_t *config)
{
    (void)config;
    abort();
}

esp_err_t gpio_set_level(gpio_num_t gpio, uint32_t level)
{
    (void)gpio;
    (void)level;
    abort();
}

int gpio_get_level(gpio_num_t gpio)
{
    (void)gpio;
    abort();
}

void esp_rom_delay_us(unsigned int microseconds)
{
    (void)microseconds;
    abort();
}

int64_t esp_timer_get_time(void)
{
    abort();
}

/* Report a failed check with its line number and return 1. */
static int fail(int line)
{
    (void)fprintf(stderr, "weight_monitor_test: check failed at line %d\n", line);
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

/* Feed one valid sample of the given weight. */
static bool feed_ok(weight_monitor_t *monitor, float grams, bool window, uint64_t now_ms,
                    weight_monitor_output_t *output)
{
    weight_measurement_t measurement = {0, grams};

    return weight_monitor_process(monitor, WEIGHT_MEASURE_OK, &measurement, window, now_ms,
                                  output);
}

/* Feed one failed measurement (sensor fault after the retries). */
static bool feed_fault(weight_monitor_t *monitor, uint64_t now_ms,
                       weight_monitor_output_t *output)
{
    weight_measurement_t measurement = {0, 0.0F};

    return weight_monitor_process(monitor, WEIGHT_MEASURE_SENSOR_FAULT, &measurement, false,
                                  now_ms, output);
}

/* Feed count equal samples, one per period from *now_ms; true if no fault started. */
static bool feed_samples(weight_monitor_t *monitor, float grams, bool window, uint32_t count,
                         uint64_t *now_ms, weight_monitor_output_t *output)
{
    uint32_t i;
    bool no_fault = true;

    for (i = 0U; i < count; ++i)
    {
        *now_ms += PERIOD_MS;
        if ((!feed_ok(monitor, grams, window, *now_ms, output)) || output->report_sensor_fault)
        {
            no_fault = false;
        }
    }
    return no_fault;
}

/* After init: measurement due, nothing stable. */
static int test_initial_state(void)
{
    weight_monitor_t monitor;

    weight_monitor_init(&monitor);
    CHECK(weight_monitor_measurement_due(&monitor, 0U));
    CHECK(!monitor.has_reference);
    return 0;
}

/*
 * A stable weight is passed on only after WEIGHT_STABLE_SAMPLE_COUNT
 * consistent samples, and then once per further sample.
 */
static int test_stable_weight_after_five_measurements(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint32_t i;

    weight_monitor_init(&monitor);
    for (i = 1U; i < WEIGHT_STABLE_SAMPLE_COUNT; ++i)
    {
        CHECK(feed_ok(&monitor, 20.0F, false, (uint64_t)i * PERIOD_MS, &output));
        CHECK(!output.stable_weight_available);
        CHECK(output.led_request == WEIGHT_MONITOR_LED_NONE);
        CHECK(!output.report_sensor_fault);
        CHECK(!output.sensor_recovered);
    }
    CHECK(feed_ok(&monitor, 20.0F, false, 5U * PERIOD_MS, &output));
    CHECK(output.stable_weight_available);
    CHECK((output.stable_weight_grams > 19.999F) && (output.stable_weight_grams < 20.001F));
    CHECK(monitor.has_reference);
    CHECK(feed_ok(&monitor, 20.0F, false, 6U * PERIOD_MS, &output));
    CHECK(output.stable_weight_available);
    return 0;
}

/* A short outlier (spread above 0.04 g) is not passed on as stable. */
static int test_outlier_is_not_stable(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(output.stable_weight_available);
    CHECK(feed_samples(&monitor, 20.5F, false, 1U, &now_ms, &output));
    CHECK(!output.stable_weight_available);
    return 0;
}

/*
 * The fault found in the task 21 hardware test: taking out a coin outside
 * an intake window gives single samples far above 5 g (gripping force),
 * then a new stable weight 2.3 g lower. No sensor fault, the new weight is
 * accepted (Requirement 2.4 applies to the stable weight).
 */
static int test_short_force_outside_window_is_no_fault(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(feed_samples(&monitor, 35.0F, false, 1U, &now_ms, &output));
    CHECK(feed_samples(&monitor, -8.0F, false, 1U, &now_ms, &output));
    CHECK(feed_samples(&monitor, 120.0F, false, 1U, &now_ms, &output));
    CHECK(!output.stable_weight_available);
    CHECK(feed_samples(&monitor, 17.7F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(output.stable_weight_available);
    CHECK((output.stable_weight_grams > 17.69F) && (output.stable_weight_grams < 17.71F));
    CHECK(monitor.reference_grams == output.stable_weight_grams);
    return 0;
}

/*
 * Requirements 2.4 and 2.5: a stable change above 5 g outside a window is
 * implausible; the sensor fault follows only with the third implausible
 * stable weight in a row. Inside a window the same change is accepted.
 */
static int test_stable_change_outside_window(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    /* Five samples give the first implausible stable weight, then two more. */
    CHECK(feed_samples(&monitor, 25.5F, false, WEIGHT_STABLE_SAMPLE_COUNT + 1U, &now_ms,
                       &output));
    CHECK(!output.stable_weight_available);
    CHECK(feed_ok(&monitor, 25.5F, false, now_ms + PERIOD_MS, &output));
    CHECK(output.report_sensor_fault);
    CHECK(!output.fault_no_stable_weight);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_FAULT_FLASH);
    CHECK(!output.stable_weight_available);
    CHECK(!monitor.has_reference);

    /* Exactly 5 g is still plausible; inside a window any change is. */
    weight_monitor_init(&monitor);
    now_ms = 0U;
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(feed_samples(&monitor, 25.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(output.stable_weight_available);
    CHECK(feed_samples(&monitor, 60.0F, true, WEIGHT_STABLE_SAMPLE_COUNT + 3U, &now_ms,
                       &output));
    CHECK(output.stable_weight_available);
    return 0;
}

/* A plausible stable weight between implausible ones restarts the count. */
static int test_implausible_count_restarts(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(feed_samples(&monitor, 30.0F, false, WEIGHT_STABLE_SAMPLE_COUNT + 1U, &now_ms,
                       &output));
    CHECK(monitor.implausible_count == 2U);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    CHECK(output.stable_weight_available);
    CHECK(monitor.implausible_count == 0U);
    return 0;
}

/* Requirement 2.3: a stable weight outside -5 g to 100 g, also in a window. */
static int test_stable_out_of_range(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 101.0F, true, WEIGHT_STABLE_SAMPLE_COUNT + 1U, &now_ms,
                       &output));
    CHECK(feed_ok(&monitor, 101.0F, true, now_ms + PERIOD_MS, &output));
    CHECK(output.report_sensor_fault && !output.stable_weight_available);

    weight_monitor_init(&monitor);
    now_ms = 0U;
    CHECK(feed_samples(&monitor, -5.5F, true, WEIGHT_STABLE_SAMPLE_COUNT + 1U, &now_ms,
                       &output));
    CHECK(feed_ok(&monitor, -5.5F, true, now_ms + PERIOD_MS, &output));
    CHECK(output.report_sensor_fault);
    return 0;
}

/*
 * Requirement 2.6: a sensor fault asks once for the flashing red LED and
 * the fault report, drops the reference weight and passes nothing on.
 * Requirement 2.7: failed rechecks every 10 s report nothing new.
 */
static int test_fault_flashes_and_reports_once(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    now_ms += PERIOD_MS;
    CHECK(feed_fault(&monitor, now_ms, &output));
    CHECK(output.led_request == WEIGHT_MONITOR_LED_FAULT_FLASH);
    CHECK(output.report_sensor_fault);
    CHECK(!output.fault_no_stable_weight);
    CHECK(!output.sensor_recovered);
    CHECK(!output.stable_weight_available);
    CHECK(!monitor.has_reference);

    CHECK(!weight_monitor_measurement_due(&monitor, now_ms + PERIOD_MS));
    CHECK(!weight_monitor_measurement_due(&monitor, now_ms + 9999U));
    CHECK(weight_monitor_measurement_due(&monitor, now_ms + 10000U));
    CHECK(feed_fault(&monitor, now_ms + 10000U, &output));
    CHECK(output.led_request == WEIGHT_MONITOR_LED_NONE);
    CHECK(!output.report_sensor_fault);
    CHECK(!output.sensor_recovered);
    return 0;
}

/*
 * After a valid recheck the recovery is signalled once; 5 fresh samples are
 * needed for the next stable weight, and without a reference the first one
 * is accepted even if it differs by more than 5 g.
 */
static int test_resume_needs_fresh_stable_window(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    now_ms += PERIOD_MS;
    CHECK(feed_fault(&monitor, now_ms, &output));
    now_ms += SENSOR_FAULT_RECHECK_INTERVAL_MS;

    CHECK(weight_monitor_measurement_due(&monitor, now_ms));
    CHECK(feed_ok(&monitor, 30.0F, false, now_ms, &output));
    CHECK(output.led_request == WEIGHT_MONITOR_LED_OFF);
    CHECK(output.sensor_recovered);
    CHECK(!output.report_sensor_fault);
    CHECK(!output.stable_weight_available);
    CHECK(weight_monitor_measurement_due(&monitor, now_ms + PERIOD_MS));

    CHECK(feed_samples(&monitor, 30.0F, false, WEIGHT_STABLE_SAMPLE_COUNT - 2U, &now_ms,
                       &output));
    CHECK(!output.stable_weight_available);
    CHECK(feed_samples(&monitor, 30.0F, false, 1U, &now_ms, &output));
    CHECK(output.stable_weight_available);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_NONE);
    return 0;
}

/* A second fault after resuming is reported again. */
static int test_second_fault_reported_again(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;

    weight_monitor_init(&monitor);
    CHECK(feed_fault(&monitor, 0U, &output));
    CHECK(output.report_sensor_fault);
    CHECK(feed_ok(&monitor, 20.0F, false, SENSOR_FAULT_RECHECK_INTERVAL_MS, &output));
    CHECK(output.led_request == WEIGHT_MONITOR_LED_OFF);
    CHECK(feed_fault(&monitor, SENSOR_FAULT_RECHECK_INTERVAL_MS + PERIOD_MS, &output));
    CHECK(output.led_request == WEIGHT_MONITOR_LED_FAULT_FLASH);
    CHECK(output.report_sensor_fault);
    return 0;
}

/*
 * No stable weight for 60 s is a sensor fault (reported once); measuring
 * continues every cycle, and the fault ends with the first plausible
 * stable weight, which is passed on.
 */
static int test_no_stable_weight_for_60_s(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms;
    bool flip = false;

    weight_monitor_init(&monitor);
    for (now_ms = 0U; now_ms < WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS; now_ms += PERIOD_MS)
    {
        CHECK(feed_ok(&monitor, flip ? 20.0F : 21.0F, false, now_ms, &output));
        CHECK(!output.report_sensor_fault);
        flip = !flip;
    }
    CHECK(feed_ok(&monitor, 20.0F, false, now_ms, &output));
    CHECK(output.report_sensor_fault);
    CHECK(output.fault_no_stable_weight);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_FAULT_FLASH);
    /* Still unsteady: no repeat, measuring every cycle. */
    CHECK(weight_monitor_measurement_due(&monitor, now_ms + PERIOD_MS));
    now_ms += PERIOD_MS;
    CHECK(feed_ok(&monitor, 21.0F, false, now_ms, &output));
    CHECK(!output.report_sensor_fault && !output.sensor_recovered);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_NONE);
    /* Calm again: recovered with the first stable weight. */
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT - 1U, &now_ms,
                       &output));
    CHECK(!output.sensor_recovered);
    CHECK(feed_samples(&monitor, 20.0F, false, 1U, &now_ms, &output));
    CHECK(output.sensor_recovered);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_OFF);
    CHECK(output.stable_weight_available);
    return 0;
}

/* The 60 s count from the last stable weight, not from the start. */
static int test_no_stable_timer_restarts(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    uint64_t now_ms = 0U;
    uint64_t last_stable_ms;
    bool flip = false;

    weight_monitor_init(&monitor);
    CHECK(feed_samples(&monitor, 20.0F, false, WEIGHT_STABLE_SAMPLE_COUNT, &now_ms, &output));
    last_stable_ms = now_ms;
    while (now_ms < (last_stable_ms + WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS - PERIOD_MS))
    {
        now_ms += PERIOD_MS;
        CHECK(feed_ok(&monitor, flip ? 20.0F : 21.0F, false, now_ms, &output));
        CHECK(!output.report_sensor_fault);
        flip = !flip;
    }
    CHECK(feed_ok(&monitor, 21.0F, false, last_stable_ms + WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS,
                  &output));
    CHECK(output.report_sensor_fault);
    return 0;
}

/* Programming errors of weight_measure() count as a sensor fault (fail closed). */
static int test_programming_errors_count_as_fault(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    weight_measurement_t measurement = {0, 20.0F};

    weight_monitor_init(&monitor);
    CHECK(weight_monitor_process(&monitor, WEIGHT_MEASURE_NOT_INITIALIZED, &measurement, false,
                                 0U, &output));
    CHECK(output.report_sensor_fault);
    CHECK(output.led_request == WEIGHT_MONITOR_LED_FAULT_FLASH);

    weight_monitor_init(&monitor);
    CHECK(weight_monitor_process(&monitor, WEIGHT_MEASURE_INVALID_ARGUMENT, &measurement, false,
                                 0U, &output));
    CHECK(output.report_sensor_fault);
    CHECK(!output.stable_weight_available);
    return 0;
}

/* Missing arguments are rejected and change nothing. */
static int test_missing_arguments(void)
{
    weight_monitor_t monitor;
    weight_monitor_output_t output;
    weight_measurement_t measurement = {0, 20.0F};

    weight_monitor_init(NULL);
    weight_monitor_init(&monitor);
    CHECK(!weight_monitor_measurement_due(NULL, 0U));
    CHECK(!weight_monitor_process(NULL, WEIGHT_MEASURE_OK, &measurement, false, 0U, &output));
    CHECK(!weight_monitor_process(&monitor, WEIGHT_MEASURE_OK, NULL, false, 0U, &output));
    CHECK(!weight_monitor_process(&monitor, WEIGHT_MEASURE_OK, &measurement, false, 0U, NULL));
    CHECK(monitor.stability.sample_count == 0U);
    CHECK(!monitor.timer_started);
    return 0;
}

/* Run all weight-monitor tests; exit status 0 only if all pass. */
int main(void)
{
    int failures = 0;

    failures += test_initial_state();
    failures += test_stable_weight_after_five_measurements();
    failures += test_outlier_is_not_stable();
    failures += test_short_force_outside_window_is_no_fault();
    failures += test_stable_change_outside_window();
    failures += test_implausible_count_restarts();
    failures += test_stable_out_of_range();
    failures += test_fault_flashes_and_reports_once();
    failures += test_resume_needs_fresh_stable_window();
    failures += test_second_fault_reported_again();
    failures += test_no_stable_weight_for_60_s();
    failures += test_no_stable_timer_restarts();
    failures += test_programming_errors_count_as_fault();
    failures += test_missing_arguments();

    if (failures != 0)
    {
        (void)fprintf(stderr, "weight_monitor_test: %d test(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    (void)printf("weight_monitor_test: all tests passed\n");
    return EXIT_SUCCESS;
}
