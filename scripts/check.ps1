# Pre-commit gate: host tests, sim builds (both panels), device builds. Exits non-zero on failure.
# Usage: .\scripts\check.ps1 [-SkipDevice]
param([switch]$SkipDevice)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    & "$PSScriptRoot\build-tests.ps1"; if ($LASTEXITCODE) { throw "host tests failed" }
    foreach ($e in 'sim_round', 'sim_rect') {
        pio run -d sim -e $e; if ($LASTEXITCODE) { throw "sim build $e failed" }
    }
    if (-not $SkipDevice) {
        foreach ($e in 'round', 'rect', 'round_sim', 'rect_sim') {
            pio run -d firmware -e $e; if ($LASTEXITCODE) { throw "device build $e failed" }
        }
    }
    Write-Host "ALL CHECKS PASSED"
} finally { Pop-Location }
