idf_component_register(
    SRCS "app_log_entry.c" "app_log_esp32.c"
    INCLUDE_DIRS "."
    REQUIRES freertos log
)
