# Extended security document: SBOM, known vulnerabilities (CVE) and cppcheck
# results for the ESP32, tied to the current commit (Windows version).
#
# Usage: in a PowerShell with the ESP-IDF environment loaded
#   (powershell -ExecutionPolicy Bypass -NoExit -File C:\Espressif\tools\Microsoft.v5.5.6.PowerShell_profile.ps1)
# from the repository root:
#   powershell -ExecutionPolicy Bypass -File code\tests\security\security_scan_esp32.ps1
#
# Output: docs\security\results\<commit>\esp32\  (see README.md)
# Only generates raw data; the team writes the evaluation.

$ErrorActionPreference = "Stop"

if (-not $env:IDF_PATH) { throw "ESP-IDF environment not loaded (run the PowerShell profile first)" }

$Repo      = (git rev-parse --show-toplevel).Trim()
$ScriptDir = Join-Path $Repo "code\tests\security"
$Proj      = Join-Path $Repo "code\esp32"
$Commit    = (git -C $Repo rev-parse --short HEAD).Trim()
$Out       = Join-Path $Repo "docs\security\results\$Commit\esp32"
New-Item -ItemType Directory -Force -Path $Out | Out-Null

if (git -C $Repo status --porcelain -- code) {
    Write-Warning "uncommitted changes in code/ - results do not match commit $Commit"
}

# cppcheck: PATH first, then default install location
$Cppcheck = (Get-Command cppcheck -ErrorAction SilentlyContinue).Source
if (-not $Cppcheck) { $Cppcheck = "C:\Program Files\Cppcheck\cppcheck.exe" }
if (-not (Test-Path $Cppcheck)) { throw "cppcheck not found" }

@(
    "commit: $((git -C $Repo rev-parse HEAD).Trim())"
    "tag:    $((git -C $Repo describe --tags --always).Trim())"
    "date:   $(Get-Date -Format o)"
    "device: esp32"
    "idf:    $(idf.py --version)"
    "cppcheck: $(& $Cppcheck --version)"
) | Out-File -Encoding utf8 (Join-Path $Out "commit.txt")

Write-Host "== build (project_description.json + compile_commands.json)"
idf.py -C $Proj build | Out-Null
if ($LASTEXITCODE -ne 0) { throw "build failed - run 'idf.py -C code\esp32 build' to see the error" }

Write-Host "== SBOM (esp-idf-sbom)"
python -m pip install --quiet --upgrade esp-idf-sbom
"esp-idf-sbom: $(python -m esp_idf_sbom --version 2>&1 | Select-Object -Last 1)" |
    Out-File -Append -Encoding utf8 (Join-Path $Out "commit.txt")
python -m esp_idf_sbom create --rem-unused --rem-config (Join-Path $Proj "build\project_description.json") `
    --output-file (Join-Path $Out "sbom.spdx")
if ($LASTEXITCODE -ne 0) { throw "esp-idf-sbom create failed" }

Write-Host "== CVE check (NVD, needs internet)"
# check returns non-zero when vulnerabilities are found - expected
# esp-idf-sbom writes notes to stderr; Windows PowerShell would treat them
# as terminating errors, so native errors are not fatal from here on
# (exit codes are checked explicitly).
$ErrorActionPreference = "Continue"
python -m esp_idf_sbom check (Join-Path $Out "sbom.spdx") --format json `
    --output-file (Join-Path $Out "cves.json")
python -m esp_idf_sbom check (Join-Path $Out "sbom.spdx") 2>$null |
    Out-File -Encoding utf8 (Join-Path $Out "cves.txt")

Write-Host "== cppcheck (own code)"
$Gcc = (Get-Command xtensa-esp32-elf-gcc -ErrorAction SilentlyContinue).Source
$QueueH = $null
if ($Gcc) {
    $Candidate = Join-Path (Split-Path $Gcc) "..\xtensa-esp-elf\include\sys\queue.h"
    if (Test-Path $Candidate) { $QueueH = (Resolve-Path $Candidate).Path }
}
$IdfFwd = $env:IDF_PATH -replace '\\', '/'
$CppArgs = @(
    "--project=$(Join-Path $Proj 'build\compile_commands.json')"
    "--language=c", "--std=c11"
    "--enable=warning,style,performance,portability"
    "--inline-suppr"
    "--suppress=missingIncludeSystem", "--suppress=missingInclude"
    "--suppress=unmatchedSuppression", "--suppress=toomanyconfigs"
    "--file-filter=*/esp32/components/*"
    "--file-filter=*/esp32/main/*"
    "--file-filter=*/protocol/src/*"
    "--suppress=*:$IdfFwd/*"
    "--xml", "--output-file=$(Join-Path $Out 'cppcheck.xml')"
)
if ($QueueH) { $CppArgs += "--include=$QueueH" } else { Write-Warning "sys/queue.h not found - NimBLE headers may cause syntax errors" }
& $Cppcheck @CppArgs
if (-not (Test-Path (Join-Path $Out 'cppcheck.xml'))) { throw "cppcheck produced no report" }

python (Join-Path $ScriptDir "cppcheck_summary.py") (Join-Path $Out "cppcheck.xml") (Join-Path $Out "cppcheck_findings.csv")
Write-Host "done: $Out"
