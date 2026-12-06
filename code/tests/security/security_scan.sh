#!/usr/bin/env bash
# Extended security document: generate SBOM, known vulnerabilities (CVE) and
# static code analysis results for one device, tied to the current commit.
#
# Usage (from anywhere inside the repository):
#   code/tests/security/security_scan.sh esp32         # in WSL, ESP-IDF env exported
#   code/tests/security/security_scan.sh raspberry-pi  # on the Raspberry Pi
#
# Output: docs/security/results/<commit>/<device>/
#   commit.txt               commit hash, tag, tool versions, date
#   sbom.*                   software bill of materials
#   cves.*                   known vulnerabilities of the SBOM components
#   cppcheck.xml             raw cppcheck result (own code only)
#   cppcheck_findings.csv    findings sorted by severity (input for the Top 5)
#
# The script only generates raw data. The evaluation (Top 5, false positive
# or not, mitigation) is written by the team in the document.

set -euo pipefail

DEVICE="${1:-}"
if [[ "$DEVICE" != "esp32" && "$DEVICE" != "raspberry-pi" ]]; then
    echo "usage: $0 esp32|raspberry-pi" >&2
    exit 1
fi

REPO="$(git rev-parse --show-toplevel)"
SCRIPT_DIR="$REPO/code/tests/security"
COMMIT="$(git -C "$REPO" rev-parse --short HEAD)"
OUT="$REPO/docs/security/results/$COMMIT/$DEVICE"
mkdir -p "$OUT"

if [[ -n "$(git -C "$REPO" status --porcelain -- code)" ]]; then
    echo "WARNING: uncommitted changes in code/ - results do not match commit $COMMIT" >&2
fi

need() { command -v "$1" >/dev/null 2>&1 || { echo "missing tool: $1 ($2)" >&2; exit 1; }; }
need cppcheck "sudo apt install cppcheck"
need python3 "sudo apt install python3"

{
    echo "commit: $(git -C "$REPO" rev-parse HEAD)"
    echo "tag:    $(git -C "$REPO" describe --tags --always 2>/dev/null || echo none)"
    echo "date:   $(date -Iseconds)"
    echo "device: $DEVICE"
    echo "cppcheck: $(cppcheck --version)"
} > "$OUT/commit.txt"

CPPCHECK_COMMON=(
    --language=c --std=c11
    --enable=warning,style,performance,portability
    --inline-suppr
    --suppress=missingIncludeSystem --suppress=missingInclude
    --suppress=unmatchedSuppression --suppress=toomanyconfigs
    --xml
)

# ---------------------------------------------------------------- ESP32 ----
if [[ "$DEVICE" == "esp32" ]]; then
    : "${IDF_PATH:?ESP-IDF environment not exported (run export.sh first)}"
    need idf.py "ESP-IDF environment"
    PROJ="$REPO/code/esp32"

    echo "== build (project_description.json + compile_commands.json)"
    idf.py -C "$PROJ" build >/dev/null
    # effective configuration, needed to argue which NimBLE features are compiled in
    cp "$PROJ/sdkconfig" "$OUT/sdkconfig"

    echo "== SBOM (esp-idf-sbom)"
    python3 -m pip install --quiet --upgrade esp-idf-sbom
    echo "esp-idf-sbom: $(python3 -m esp_idf_sbom --version 2>&1 | tail -1)" >> "$OUT/commit.txt"
    echo "idf: $(idf.py --version)" >> "$OUT/commit.txt"
    python3 -m esp_idf_sbom create --rem-unused --rem-config "$PROJ/build/project_description.json" \
        --output-file "$OUT/sbom.spdx"

    echo "== CVE check (NVD, needs internet)"
    # check exits non-zero when vulnerabilities are found - that is expected
    python3 -m esp_idf_sbom check "$OUT/sbom.spdx" --format json \
        --output-file "$OUT/cves.json" || true
    python3 -m esp_idf_sbom check "$OUT/sbom.spdx" \
        > "$OUT/cves.txt" 2>&1 || true

    echo "== cppcheck (own code)"
    QUEUE_H="$(dirname "$(command -v xtensa-esp32-elf-gcc)")/../xtensa-esp-elf/include/sys/queue.h"
    cppcheck "${CPPCHECK_COMMON[@]}" \
        --project="$PROJ/build/compile_commands.json" \
        --file-filter="*/esp32/components/*" \
        --file-filter="*/esp32/main/*" \
        --file-filter="*/protocol/src/*" \
        --suppress="*:$IDF_PATH/*" \
        ${QUEUE_H:+--include="$QUEUE_H"} \
        2> "$OUT/cppcheck.xml"
fi

# --------------------------------------------------------- Raspberry Pi ----
if [[ "$DEVICE" == "raspberry-pi" ]]; then
    need cmake "sudo apt install cmake"
    need dpkg-query "Debian/Ubuntu system"
    PROJ="$REPO/code/raspberry-pi"
    BUILD="$PROJ/build"

    echo "== build"
    cmake -S "$PROJ" -B "$BUILD" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
    cmake --build "$BUILD" --target medication_dispenser_gateway >/dev/null
    BIN="$BUILD/medication_dispenser_gateway"

    echo "== SBOM (shared libraries of the binary -> Ubuntu packages)"
    python3 "$SCRIPT_DIR/pi_sbom.py" "$BIN" "$OUT"

    # runtime components that the gateway uses without linking them
    # (bluetoothd, chrony, kernel); versions as read on the Raspberry Pi with
    # dpkg-query, see pi_runtime_packages.txt
    RUNTIME="$SCRIPT_DIR/pi_runtime_packages.txt"
    if [[ -f "$RUNTIME" ]]; then
        DISTRO_ID="$(. /etc/os-release && echo "$ID-$VERSION_ID")"
        grep -v '^#' "$RUNTIME" | while read -r pkg ver src arch; do
            [[ -n "$pkg" ]] && echo "pkg:deb/ubuntu/$pkg@$ver?arch=$arch&upstream=$src&distro=$DISTRO_ID"
        done >> "$OUT/sbom_purls.txt"
        cp "$RUNTIME" "$OUT/runtime_packages.txt"
    fi

    echo "== CVE check (grype, Ubuntu security data)"
    if command -v grype >/dev/null 2>&1; then
        echo "grype: $(grype version 2>/dev/null | awk '/^Version:/{print $2}')" >> "$OUT/commit.txt"
        DISTRO="$(. /etc/os-release && echo "$ID:$VERSION_ID")"
        grype "purl:$OUT/sbom_purls.txt" --distro "$DISTRO" -o json > "$OUT/cves.json"
        grype "purl:$OUT/sbom_purls.txt" --distro "$DISTRO" -o table > "$OUT/cves.txt"
    else
        echo "grype not installed - CVE check skipped (see README)" | tee "$OUT/cves.txt"
    fi

    echo "== cppcheck (own code)"
    cppcheck "${CPPCHECK_COMMON[@]}" \
        --project="$BUILD/compile_commands.json" \
        --file-filter="*/raspberry-pi/src/*" \
        --file-filter="*/protocol/src/*" \
        2> "$OUT/cppcheck.xml"
fi

python3 "$SCRIPT_DIR/cppcheck_summary.py" "$OUT/cppcheck.xml" "$OUT/cppcheck_findings.csv"
echo "done: $OUT"
