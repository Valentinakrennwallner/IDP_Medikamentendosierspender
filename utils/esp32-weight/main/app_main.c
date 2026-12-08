/*
 * Bench-only HX711 reader. Unlike the product firmware, this diagnostic
 * deliberately prints weights. Never use it with medication or patient data.
 */
#include <stdio.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "weight.h"

#define SAMPLE_PERIOD_MS 1000U
#define SENSOR_SETTLE_MS 1000U

static const char *const TAG = "weight_reader";

/*
 * Tare the unloaded scale, then print individual measurements in grams.
 * Reuses the sensor interface from Design Document, Chapter 2, Section 2.1;
 * this utility does not implement the dispenser's safety or privacy behavior.
 */
void app_main(void)
{
    weight_calibration_t calibration = {
        .tare_offset_counts = 0,
        .counts_per_gram = WEIGHT_COUNTS_PER_GRAM,
    };
    weight_result_t result = weight_init();

    if (result != WEIGHT_RESULT_OK)
    {
        ESP_LOGE(TAG, "HX711 initialization failed (%d)", (int)result);
        return;
    }

    ESP_LOGI(TAG, "Keep the scale unloaded: taring at startup");
    vTaskDelay(pdMS_TO_TICKS(SENSOR_SETTLE_MS));
    result = weight_measure_tare(&calibration.tare_offset_counts);
    if (result != WEIGHT_RESULT_OK)
    {
        ESP_LOGE(TAG, "Tare failed (%d); check wiring and reset to retry", (int)result);
        return;
    }

    ESP_LOGI(TAG, "Tare complete; reading weight in grams");
    for (;;)
    {
        weight_measurement_t measurement;
        weight_measure_status_t status = weight_measure(&calibration, &measurement);

        if (status == WEIGHT_MEASURE_OK)
        {
            if ((printf("%.2f g\n", (double)measurement.grams) < 0) ||
                (fflush(stdout) != 0))
            {
                ESP_LOGE(TAG, "Failed to write measurement to stdout");
                return;
            }
        }
        else
        {
            ESP_LOGE(TAG, "Measurement failed (%d); retrying", (int)status);
        }
        vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}
