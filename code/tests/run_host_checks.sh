#!/usr/bin/env bash
# Host checks of the Raspberry Pi CMake project (gateway and host-testable
# ESP32 logic), for local runs and the "Host tests and checks" CI workflow:
#
#   1. strict build: the warning flags of the normal build (-Wall -Wextra
#      -Wpedantic, set per target in CMakeLists.txt) plus -Werror;
#   2. interoperability check ESP32 (mbedTLS) <-> Raspberry Pi (OpenSSL):
#      secure_channel_interop_tests, which must be built (mbedTLS 3.6);
#   3. loopback integration test gateway <-> ESP32 logic (loopback_tests),
#      if it is part of the build;
#   4. all host tests with ctest, including misra_c_screening and
#      misra_deviation_list.
#
# Usage: code/tests/run_host_checks.sh [BUILD_DIR]
#   BUILD_DIR defaults to code/raspberry-pi/build-host-checks. A separate
#   directory is used so that the -Werror build does not change the normal
#   build directory.
# Needs: cmake, a C compiler, pkg-config, OpenSSL 3, libcurl (OpenSSL
# backend), D-Bus, json-c, mbedTLS 3.6 (libmbedtls-dev) and cppcheck with
# its MISRA addon (see README.md, "Raspberry Pi gateway").
# Exit status: 0 if every step passed, otherwise the status of the first
# failed step.

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source_dir="$(cd "${script_dir}/../raspberry-pi" && pwd)"
build_dir="${1:-${source_dir}/build-host-checks}"
jobs="$(nproc 2>/dev/null || echo 2)"

step() {
    printf '\n=== %s ===\n' "$1"
}

step "Strict build (-Wall -Wextra -Wpedantic -Werror) in ${build_dir}"
cmake -S "${source_dir}" -B "${build_dir}" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_C_FLAGS="-Werror" \
    -DBUILD_TESTING=ON
cmake --build "${build_dir}" --parallel "${jobs}"

step "Interoperability check ESP32 (mbedTLS) <-> Raspberry Pi (OpenSSL)"
if [ ! -x "${build_dir}/secure_channel_interop_test" ]; then
    echo "secure_channel_interop_test was not built: install mbedTLS 3.6 (libmbedtls-dev)." >&2
    exit 1
fi
ctest --test-dir "${build_dir}" -R '^secure_channel_interop_tests$' --output-on-failure

if [ -x "${build_dir}/loopback_test" ]; then
    step "Loopback integration test gateway <-> ESP32 logic"
    ctest --test-dir "${build_dir}" -R '^loopback_tests$' --output-on-failure
fi

step "All host tests, MISRA screening and deviation list"
# Serial: several tests measure bounded waits.
ctest --test-dir "${build_dir}" --output-on-failure

step "All host checks passed"
