idf_component_register(
    SRCS "startup_session.c"
    INCLUDE_DIRS "."
    REQUIRES dosing wall_clock ble startup_protocol
)
