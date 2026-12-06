idf_component_register(
    SRCS "dose_monitor.c"
    INCLUDE_DIRS "."
    REQUIRES dosing day_end wall_clock startup_protocol
)
