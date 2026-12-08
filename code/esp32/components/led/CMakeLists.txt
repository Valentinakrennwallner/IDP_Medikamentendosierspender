idf_component_register(
    SRCS "led_status.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_gpio esp_timer app_log freertos
)
