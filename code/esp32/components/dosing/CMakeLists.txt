idf_component_register(
    SRCS "dosing.c"
    INCLUDE_DIRS "."
    REQUIRES startup_protocol
)

if(DEFINED CONFIG_DOSING_TOLERANCE_PERCENTAGE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        DOSING_TOLERANCE_PERCENTAGE=${CONFIG_DOSING_TOLERANCE_PERCENTAGE}
    )
endif()
