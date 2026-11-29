cmake_minimum_required(VERSION 3.16)

# Software version for the start-up log message and the app description
# (Design Document, Chapter 6, Section 6.3, Requirement 5.3).
set(PROJECT_VER "0.1.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(medication_dispenser_esp32)

include(CTest)

if(BUILD_TESTING)
    # sys/queue.h of the toolchain (STAILQ_HEAD for the NimBLE headers), taken
    # from the compiler path; cppcheck does not know the compiler's built-in
    # system include paths. Without it the screening fails with a syntax
    # error in os/os_mbuf.h instead of skipping ble_secure_transport.c.
    get_filename_component(MISRA_TOOLCHAIN_BIN "${CMAKE_C_COMPILER}" DIRECTORY)
    set(MISRA_QUEUE_HEADER "${MISRA_TOOLCHAIN_BIN}/../xtensa-esp-elf/include/sys/queue.h")
    if(NOT EXISTS "${MISRA_QUEUE_HEADER}")
        message(WARNING "MISRA screening: ${MISRA_QUEUE_HEADER} not found")
        set(MISRA_QUEUE_HEADER "")
    endif()

    add_test(
        NAME misra_c_screening
        COMMAND "${CMAKE_COMMAND}"
            "-DCPPCHECK_EXECUTABLE=cppcheck"
            "-DDEVICE=esp32"
            "-DCOMPILE_COMMANDS=${CMAKE_BINARY_DIR}/compile_commands.json"
            "-DREPORT_DIR=${CMAKE_BINARY_DIR}"
            "-DEXCLUDE_HEADERS_DIR=$ENV{IDF_PATH}"
            "-DFORCE_INCLUDE_FILES=${MISRA_QUEUE_HEADER}"
            -P "${CMAKE_SOURCE_DIR}/../tests/misra/check.cmake"
    )

    add_test(
        NAME misra_deviation_list
        COMMAND "${CMAKE_COMMAND}"
            -P "${CMAKE_SOURCE_DIR}/../tests/misra/check_deviations.cmake"
    )
endif()
