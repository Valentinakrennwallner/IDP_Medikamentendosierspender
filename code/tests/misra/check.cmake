# MISRA C screening with cppcheck and its MISRA addon (one device per run).
#
# Usage (registered as CTest "misra_c_screening" by both device builds):
#   cmake -DDEVICE=raspberry-pi|esp32
#         -DCOMPILE_COMMANDS=<build>/compile_commands.json
#         -DREPORT_DIR=<build>
#         [-DCPPCHECK_EXECUTABLE=cppcheck] [-DEXCLUDE_HEADERS_DIR=<SDK dir>]
#         [-DFORCE_INCLUDE_FILES=<header>[;<header>...]]
#         -P check.cmake
#
# - Only production code of the selected device and the shared protocol is
#   checked. Build, test, and mock directories are excluded. Include paths and
#   defines are taken from the build's compile_commands.json.
# - Findings are classified with rule_categories.txt (rule numbers and
#   categories only). The test FAILS on Mandatory findings, as required by
#   the assignment. Required and Advisory findings are listed and written to
#   <REPORT_DIR>/misra_report_<DEVICE>.txt; they must be fixed or documented
#   as deviations (see docs/code-style.md).
# - Rule 17.3 (implicit function declarations) is not reported by cppcheck
#   here: without all SDK/library headers cppcheck reports false positives.
#   The rule is enforced by the compiler instead: GCC 14 and later reject
#   implicit function declarations as an error (ESP32: GCC 14.2.0,
#   Raspberry Pi: GCC 15.2.0, see README).
# - misra-config messages (unknown identifiers from headers cppcheck does not
#   parse) are tool configuration notes, not rule violations; they are
#   counted in the report but do not fail the test.
# - The advisory rules listed in deviated_rules.cmake are skipped; each has a
#   deviation record in docs/misra-deviations.md.
# - No file may be skipped silently: a critical cppcheck error (syntax error,
#   preprocessor #error, internal error, unknown macro) in any file, also in
#   an SDK header, ends the analysis of that translation unit, so the test
#   FAILS and names the error. In SDK and build headers only MISRA findings
#   are suppressed (and other non-critical findings dropped), never critical
#   errors. Before this rule, a syntax error in a NimBLE header made cppcheck
#   skip components/ble/ble_secure_transport.c without any message.
# - FORCE_INCLUDE_FILES are passed as --include=<file> (included before every
#   checked file). The ESP32 build passes sys/queue.h of the toolchain:
#   NimBLE headers use STAILQ_HEAD from it, and cppcheck does not know the
#   compiler's built-in system include paths.
# The cppcheck MISRA addon is a preliminary screen covering a subset of the
# rules; it is not proof of MISRA C compliance.

if(NOT DEFINED CPPCHECK_EXECUTABLE)
    find_program(CPPCHECK_EXECUTABLE NAMES cppcheck)
endif()
if(NOT CPPCHECK_EXECUTABLE)
    message(FATAL_ERROR
        "cppcheck is required for the MISRA C screening test. Install cppcheck with its MISRA addon.")
endif()

foreach(REQUIRED_VARIABLE IN ITEMS DEVICE COMPILE_COMMANDS REPORT_DIR)
    if(NOT DEFINED ${REQUIRED_VARIABLE})
        message(FATAL_ERROR "check.cmake: ${REQUIRED_VARIABLE} is not set.")
    endif()
endforeach()
if(NOT EXISTS "${COMPILE_COMMANDS}")
    message(FATAL_ERROR
        "check.cmake: ${COMPILE_COMMANDS} not found. Build the ${DEVICE} project first.")
endif()

if(DEVICE STREQUAL "raspberry-pi")
    set(FILE_FILTERS "*/raspberry-pi/src/*" "*/protocol/src/*")
elseif(DEVICE STREQUAL "esp32")
    set(FILE_FILTERS "*/esp32/components/*" "*/esp32/main/*" "*/protocol/src/*")
else()
    message(FATAL_ERROR "check.cmake: unknown DEVICE '${DEVICE}' (raspberry-pi or esp32).")
endif()

# Locate the MISRA addon script of the installed cppcheck. Newer cppcheck
# versions resolve a relative "script" entry relative to the JSON file, so the
# absolute path is passed. Override with -DMISRA_SCRIPT=<path> if needed.
if(NOT IS_ABSOLUTE "${CPPCHECK_EXECUTABLE}")
    find_program(CPPCHECK_PATH NAMES "${CPPCHECK_EXECUTABLE}")
    if(NOT CPPCHECK_PATH)
        message(FATAL_ERROR "cppcheck ('${CPPCHECK_EXECUTABLE}') was not found on PATH.")
    endif()
    set(CPPCHECK_EXECUTABLE "${CPPCHECK_PATH}")
endif()
if(NOT DEFINED MISRA_SCRIPT)
    get_filename_component(CPPCHECK_DIR "${CPPCHECK_EXECUTABLE}" REALPATH)
    get_filename_component(CPPCHECK_DIR "${CPPCHECK_DIR}" DIRECTORY)
    file(GLOB SYSTEM_ADDON_DIRS LIST_DIRECTORIES true "/usr/lib/*/cppcheck/addons")
    find_file(MISRA_SCRIPT misra.py
        PATHS
            "${CPPCHECK_DIR}/addons"
            "${CPPCHECK_DIR}/../share/cppcheck/addons"
            "${CPPCHECK_DIR}/../lib/cppcheck/addons"
            ${SYSTEM_ADDON_DIRS}
            "/usr/share/cppcheck/addons"
        NO_DEFAULT_PATH)
endif()
if(NOT MISRA_SCRIPT OR NOT EXISTS "${MISRA_SCRIPT}")
    message(FATAL_ERROR
        "MISRA addon (misra.py) not found next to ${CPPCHECK_EXECUTABLE}. "
        "Pass -DMISRA_SCRIPT=<path to misra.py>.")
endif()

# The addon receives the rule category file through a JSON addon description.
set(RULE_CATEGORIES "${CMAKE_CURRENT_LIST_DIR}/rule_categories.txt")
set(ADDON_JSON "${REPORT_DIR}/misra_addon_${DEVICE}.json")
file(WRITE "${ADDON_JSON}"
    "{\"script\": \"${MISRA_SCRIPT}\", \"args\": [\"--rule-texts=${RULE_CATEGORIES}\"]}\n")

set(CPPCHECK_ARGUMENTS
    "--project=${COMPILE_COMMANDS}"
    "--addon=${ADDON_JSON}"
    --language=c
    --std=c11
    --enable=style
    --inline-suppr
    --quiet
    "--template={file}:{line}:{id}:{message}"
    --suppress=missingIncludeSystem
    --suppress=missingInclude
    --suppress=toomanyconfigs
    --suppress=unmatchedSuppression
    --suppress=misra-c2012-17.3
)
foreach(FILTER IN LISTS FILE_FILTERS)
    list(APPEND CPPCHECK_ARGUMENTS "--file-filter=${FILTER}")
endforeach()
<<<<<<< HEAD
# Do not analyse generated sources or test and mock translation units, even if
# they are present in the compilation database.
list(APPEND CPPCHECK_ARGUMENTS
    -i "${REPORT_DIR}"
    -i build
    -i test
    -i tests
    -i mocks
)
=======
set(FORCE_INCLUDE_DIRS)
foreach(FORCE_INCLUDE IN LISTS FORCE_INCLUDE_FILES)
    file(TO_CMAKE_PATH "${FORCE_INCLUDE}" FORCE_INCLUDE)
    if(NOT EXISTS "${FORCE_INCLUDE}")
        message(FATAL_ERROR "check.cmake: FORCE_INCLUDE_FILES entry ${FORCE_INCLUDE} not found.")
    endif()
    list(APPEND CPPCHECK_ARGUMENTS "--include=${FORCE_INCLUDE}")
    # The forced header is not project code either (see FOREIGN_HEADER_DIRS).
    get_filename_component(FORCE_INCLUDE_DIR "${FORCE_INCLUDE}" DIRECTORY)
    list(APPEND FORCE_INCLUDE_DIRS "${FORCE_INCLUDE_DIR}")
endforeach()
# The checkers report states whether a critical error ended an analysis.
set(CHECKERS_REPORT "${REPORT_DIR}/misra_checkers_${DEVICE}.txt")
file(REMOVE "${CHECKERS_REPORT}")
list(APPEND CPPCHECK_ARGUMENTS "--checkers-report=${CHECKERS_REPORT}")
>>>>>>> c443b723a6faca010a86b775502cc552dc0de18e
# Skip only the advisory rules with a deviation record in
# docs/misra-deviations.md (the misra_deviation_list test checks that the
# list and the records match).
include("${CMAKE_CURRENT_LIST_DIR}/deviated_rules.cmake")
foreach(RULE IN LISTS MISRA_DEVIATED_RULES)
    list(APPEND CPPCHECK_ARGUMENTS "--suppress=misra-c2012-${RULE}")
endforeach()
# Generated headers in the build directory (e.g. ESP-IDF sdkconfig.h with
# about 1000 CONFIG_ macros), SDK headers and the forced toolchain headers
# (FORCE_INCLUDE_FILES) are not project code: their MISRA
# findings are suppressed and their other non-critical findings are dropped
# below. Critical errors are NOT suppressed (see the header comment).
string(REPLACE "\\" "/" BUILD_DIR_PATTERN "${REPORT_DIR}")
set(FOREIGN_HEADER_DIRS "${BUILD_DIR_PATTERN}")
list(APPEND CPPCHECK_ARGUMENTS "--suppress=misra-c2012-*:${BUILD_DIR_PATTERN}/*")
foreach(FORCE_INCLUDE_DIR IN LISTS FORCE_INCLUDE_DIRS)
    list(APPEND FOREIGN_HEADER_DIRS "${FORCE_INCLUDE_DIR}")
    list(APPEND CPPCHECK_ARGUMENTS "--suppress=misra-c2012-*:${FORCE_INCLUDE_DIR}/*")
endforeach()
if(DEFINED EXCLUDE_HEADERS_DIR AND NOT EXCLUDE_HEADERS_DIR STREQUAL "")
    file(TO_CMAKE_PATH "${EXCLUDE_HEADERS_DIR}" EXCLUDE_HEADERS_DIR)
    list(APPEND FOREIGN_HEADER_DIRS "${EXCLUDE_HEADERS_DIR}")
    list(APPEND CPPCHECK_ARGUMENTS
        "--config-exclude=${EXCLUDE_HEADERS_DIR}"
        "--suppress=misra-c2012-*:${EXCLUDE_HEADERS_DIR}/*")
endif()
# cppcheck error ids that end the analysis of a translation unit.
set(CRITICAL_ID_PATTERN
    ":(syntaxError|cppcheckError|internalAstError|internalError|preprocessorErrorDirective|unknownMacro|syntaxErrorBadType|internalCheckFailed):")

execute_process(
    COMMAND "${CPPCHECK_EXECUTABLE}" ${CPPCHECK_ARGUMENTS}
    RESULT_VARIABLE CPPCHECK_RESULT
    OUTPUT_VARIABLE CPPCHECK_OUTPUT
    ERROR_VARIABLE CPPCHECK_ERROR
)
if(NOT CPPCHECK_RESULT STREQUAL "0")
    message(FATAL_ERROR
        "cppcheck failed (exit code ${CPPCHECK_RESULT}):\n${CPPCHECK_OUTPUT}${CPPCHECK_ERROR}")
endif()

# cppcheck prints findings on stderr; the same file can appear in several
# compile_commands entries, so duplicates are removed.
string(REPLACE "\r" "" CPPCHECK_ERROR "${CPPCHECK_ERROR}")
string(REPLACE ";" "," CPPCHECK_ERROR "${CPPCHECK_ERROR}")
string(REPLACE "\n" ";" FINDING_LINES "${CPPCHECK_ERROR}")
list(REMOVE_DUPLICATES FINDING_LINES)

get_filename_component(CODE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(TO_CMAKE_PATH "${CODE_ROOT}" CODE_ROOT)

set(CRITICAL_FINDINGS)
set(MANDATORY_FINDINGS)
set(REQUIRED_FINDINGS)
set(ADVISORY_FINDINGS)
set(OTHER_FINDINGS)
set(CONFIG_NOTES 0)
foreach(LINE IN LISTS FINDING_LINES)
    # Normalise Windows path separators; file(TO_CMAKE_PATH) is not used
    # because it treats ':' as a list separator on Linux.
    string(REPLACE "\\" "/" LINE "${LINE}")
    # SDK or build header? (checked on the full path, before shortening)
    set(IN_FOREIGN_HEADER FALSE)
    foreach(FOREIGN_DIR IN LISTS FOREIGN_HEADER_DIRS)
        string(FIND "${LINE}" "${FOREIGN_DIR}/" FOREIGN_POSITION)
        if(FOREIGN_POSITION EQUAL 0)
            set(IN_FOREIGN_HEADER TRUE)
        endif()
    endforeach()
    string(REPLACE "${CODE_ROOT}/" "" LINE "${LINE}")
    string(REGEX REPLACE "^(\\.\\./)+[^:]*/code/" "" LINE "${LINE}")
    if(LINE MATCHES "${CRITICAL_ID_PATTERN}")
        list(APPEND CRITICAL_FINDINGS "${LINE}")
    elseif(IN_FOREIGN_HEADER)
        # Non-critical finding in an SDK or build header: not project code.
    elseif(LINE MATCHES ":misra-config:")
        math(EXPR CONFIG_NOTES "${CONFIG_NOTES} + 1")
    elseif(LINE MATCHES ":misra-c2012-[0-9.]+:Mandatory rule")
        list(APPEND MANDATORY_FINDINGS "${LINE}")
    elseif(LINE MATCHES ":misra-c2012-[0-9.]+:Required rule")
        list(APPEND REQUIRED_FINDINGS "${LINE}")
    elseif(LINE MATCHES ":misra-c2012-[0-9.]+:Advisory rule")
        list(APPEND ADVISORY_FINDINGS "${LINE}")
    elseif(LINE MATCHES ":[a-zA-Z0-9_.-]+:")
        list(APPEND OTHER_FINDINGS "${LINE}")
    endif()
endforeach()

list(LENGTH CRITICAL_FINDINGS CRITICAL_COUNT)
list(LENGTH MANDATORY_FINDINGS MANDATORY_COUNT)
list(LENGTH REQUIRED_FINDINGS REQUIRED_COUNT)
list(LENGTH ADVISORY_FINDINGS ADVISORY_COUNT)
list(LENGTH OTHER_FINDINGS OTHER_COUNT)

# Count findings per rule for the summary.
function(misra_rule_summary FINDINGS OUTPUT_VARIABLE)
    set(RULES)
    foreach(FINDING IN LISTS FINDINGS)
        string(REGEX MATCH "misra-c2012-[0-9.]+" RULE "${FINDING}")
        list(APPEND RULES "${RULE}")
    endforeach()
    set(UNIQUE_RULES ${RULES})
    if(UNIQUE_RULES)
        list(REMOVE_DUPLICATES UNIQUE_RULES)
        list(SORT UNIQUE_RULES COMPARE NATURAL)
    endif()
    set(SUMMARY "")
    foreach(RULE IN LISTS UNIQUE_RULES)
        set(COUNT 0)
        foreach(ITEM IN LISTS RULES)
            if(ITEM STREQUAL RULE)
                math(EXPR COUNT "${COUNT} + 1")
            endif()
        endforeach()
        string(APPEND SUMMARY "  ${RULE}: ${COUNT}\n")
    endforeach()
    set(${OUTPUT_VARIABLE} "${SUMMARY}" PARENT_SCOPE)
endfunction()

misra_rule_summary("${MANDATORY_FINDINGS}" MANDATORY_SUMMARY)
misra_rule_summary("${REQUIRED_FINDINGS}" REQUIRED_SUMMARY)
misra_rule_summary("${ADVISORY_FINDINGS}" ADVISORY_SUMMARY)
string(REPLACE ";" "\n" CRITICAL_LIST "${CRITICAL_FINDINGS}")
string(REPLACE ";" "\n" MANDATORY_LIST "${MANDATORY_FINDINGS}")
string(REPLACE ";" "\n" REQUIRED_LIST "${REQUIRED_FINDINGS}")
string(REPLACE ";" "\n" ADVISORY_LIST "${ADVISORY_FINDINGS}")
string(REPLACE ";" "\n" OTHER_LIST "${OTHER_FINDINGS}")

set(REPORT
"MISRA C screening report (cppcheck MISRA addon) - device: ${DEVICE}

Critical cppcheck errors (analysis incomplete): ${CRITICAL_COUNT}
Mandatory findings: ${MANDATORY_COUNT}
${MANDATORY_SUMMARY}
Required findings: ${REQUIRED_COUNT}
${REQUIRED_SUMMARY}
Advisory findings: ${ADVISORY_COUNT}
${ADVISORY_SUMMARY}
Other cppcheck findings: ${OTHER_COUNT}
misra-config notes (not violations): ${CONFIG_NOTES}
Rule 17.3: enforced by the compiler (GCC >= 14), not by this screen.

--- Critical (file not analysed completely) ---
${CRITICAL_LIST}

--- Mandatory ---
${MANDATORY_LIST}

--- Required ---
${REQUIRED_LIST}

--- Advisory ---
${ADVISORY_LIST}

--- Other ---
${OTHER_LIST}
")
set(REPORT_FILE "${REPORT_DIR}/misra_report_${DEVICE}.txt")
file(WRITE "${REPORT_FILE}" "${REPORT}")

message(STATUS
    "MISRA screening (${DEVICE}): ${MANDATORY_COUNT} mandatory, ${REQUIRED_COUNT} required, "
    "${ADVISORY_COUNT} advisory, ${OTHER_COUNT} other findings.\n"
    "Required by rule:\n${REQUIRED_SUMMARY}"
    "Advisory by rule:\n${ADVISORY_SUMMARY}"
    "Full report: ${REPORT_FILE}")

# Backstop: the checkers report also lists critical errors that were not
# printed as a finding line.
set(CHECKERS_CRITICAL FALSE)
if(EXISTS "${CHECKERS_REPORT}")
    file(READ "${CHECKERS_REPORT}" CHECKERS_TEXT)
    if(CHECKERS_TEXT MATCHES "There were critical errors")
        set(CHECKERS_CRITICAL TRUE)
    endif()
endif()
if((CRITICAL_COUNT GREATER 0) OR CHECKERS_CRITICAL)
    message(FATAL_ERROR
        "MISRA screening failed: cppcheck could not analyse every file completely "
        "(a critical error ends the analysis of the file, which would otherwise be "
        "skipped silently):\n${CRITICAL_LIST}\n"
        "See ${CHECKERS_REPORT}. Typical cause: a system header that cppcheck cannot "
        "find (pass it with FORCE_INCLUDE_FILES).")
endif()

if(MANDATORY_COUNT GREATER 0)
    message(FATAL_ERROR
        "MISRA screening failed: ${MANDATORY_COUNT} finding(s) of mandatory rules:\n"
        "${MANDATORY_LIST}")
endif()
