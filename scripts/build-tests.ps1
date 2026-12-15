$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..')
New-Item -ItemType Directory -Force -Path build\host | Out-Null

# Prefer the known-good MinGW (path without spaces); fall back to anything on PATH without spaces.
$gcc = 'C:\mingw64\bin\gcc.exe'
if (-not (Test-Path $gcc)) {
    $c = Get-Command gcc -ErrorAction SilentlyContinue
    if (-not $c -or $c.Source -match ' ') { throw 'No usable gcc (need a path without spaces, e.g. C:\mingw64\bin).' }
    $gcc = $c.Source
}
$env:PATH = (Split-Path $gcc) + ';' + $env:PATH

$obd = @('firmware\main\obd\elm327.c', 'firmware\main\obd\pid_table.c')
$fake = @('firmware\main\obd\transport_fake.c')
$flags = @('-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fno-omit-frame-pointer')

$tests = @(
    @{ n = 'pid_test';              src = @('firmware\test_host\pid_test.c') + $obd },
    @{ n = 'elm327_test';           src = @('firmware\test_host\elm327_test.c') + $obd },
    @{ n = 'fake_integration_test'; src = @('firmware\test_host\fake_integration_test.c') + $obd + $fake },
    @{ n = 'replay';                src = @('firmware\test_host\replay.c') + $obd }
)
foreach ($t in $tests) {
    & $gcc @flags @($t.src) -o "build\host\$($t.n).exe"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
foreach ($n in 'pid_test', 'elm327_test', 'fake_integration_test') {
    & ".\build\host\$n.exe"
    if ($LASTEXITCODE -ne 0) { Write-Error "$n failed"; exit 1 }
}
# the integration test writes a capture; the replay tool must reproduce RUNNING from it
& .\build\host\replay.exe build\host\capture.log --expect-running
if ($LASTEXITCODE -ne 0) { Write-Error 'replay failed'; exit 1 }
Write-Host 'ALL TESTS PASSED'
