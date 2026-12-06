idf_component_register(SRCS "app_main.c" "weight_task.c" "day_end_sequence.c" "app_ble.c"
                            "app_led.c" "dose_task.c"
                       INCLUDE_DIRS "."
                       REQUIRES ble led weight weight_monitor persistence calibration wall_clock
                                report_buffer day_end psk_commissioning startup_session dose_monitor link_supervisor app_log esp_app_format
                                esp_timer esp_hw_support freertos mbedtls)
