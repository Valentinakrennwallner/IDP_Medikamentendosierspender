# Security scan (Extended Security Document)

Generates the raw data for the Extended Security Document (IT-S): SBOM,
known vulnerabilities (CVE) and static code analysis with cppcheck. Run it
once on the final commit/tag per device; results go to
`docs/security/results/<commit>/<device>/`, so the document can reference
the exact commit.

The scripts only collect and sort. The rating of the Top 5 (ignore or
address, false positive or not) is written by the team.

## Setup (once)

ESP32 (WSL, ESP-IDF v5.5.6 environment exported):

    sudo apt install cppcheck
    # esp-idf-sbom is installed by the script into the ESP-IDF Python env

Raspberry Pi:

    sudo apt install cppcheck cmake
    curl -sSfL https://raw.githubusercontent.com/anchore/grype/main/install.sh | sudo sh -s -- -b /usr/local/bin

## Run

    git tag submission && git push --tags          # optional, final state
    code/tests/security/security_scan.sh esp32         # in WSL
    code/tests/security/security_scan.sh raspberry-pi  # on the Pi

The script warns if `code/` has uncommitted changes.

## Output per device

| File | Content |
|------|---------|
| `commit.txt` | commit, tag, date, tool versions |
| `sbom.spdx` (ESP32) / `sbom.csv` + `sbom_purls.txt` (Pi) | all components incl. libraries added by ESP-IDF / pulled in by shared libraries |
| `cves.json`, `cves.txt` | known CVEs per component |
| `cppcheck.xml`, `cppcheck_findings.csv` | findings in own code, sorted by severity |

## Notes

- ESP32 SBOM: `esp-idf-sbom` (Espressif) reads `build/project_description.json`
  and lists all linked ESP-IDF components (FreeRTOS, NimBLE, mbedTLS, newlib,
  bootloader, ...). The CVE check queries the NVD and needs internet access.
- Pi SBOM: every library the gateway binary loads (`ldd`) is mapped to its
  Ubuntu package (`dpkg -S`); grype matches the packages against Ubuntu's
  security data. Libraries linked statically or bundled outside packages are
  not covered.
- cppcheck uses the build's `compile_commands.json`; only own code
  (`esp32/components`, `esp32/main`, `raspberry-pi/src`, `protocol/src`) is
  reported. The MISRA screening (`code/tests/misra`) stays separate.

## GitHub Actions (preferred)

`.github/workflows/security-scan.yml` runs both scans on GitHub runners
(ESP32 in `espressif/idf:v5.5.6`, Raspberry Pi on an arm64 runner in
`ubuntu:26.04`, both with Cppcheck 2.19.0). Start it under Actions ->
"Security scan" -> "Run workflow", or push a tag `submission*`. The results
are attached to the run as artifacts.

## Results into the document

Unpack both artifacts so that `esp32/` and `raspberry-pi/` are in one
folder, then:

    python3 code/tests/security/results_to_latex.py <folder>

This rewrites `docs/security/generated/` (tables and facts such as the
commit hash), which the Extended Security Document includes.

## Runtime packages of the Raspberry Pi

`pi_runtime_packages.txt` lists the packages the gateway uses without
linking them (bluetoothd, chrony, kernel) with the versions read on the
Raspberry Pi. The scan adds them to the grype check; update the file when the
Raspberry Pi is upgraded. Kernel CVEs are limited to the Bluetooth subsystem
in the document tables.
