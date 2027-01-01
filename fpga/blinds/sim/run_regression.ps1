param(
    [string]$SimulatorBin = 'C:\lscc\radiant\2026.1\questasim\win64'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path ([IO.Path]::GetTempPath()) ('blinds-rtl-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $build | Out-Null
$failed = @()
Push-Location $build
try {
    & "$SimulatorBin\vlib.exe" work
    if ($LASTEXITCODE -ne 0) { throw 'Cannot create simulation library' }
    $sources = @(
        'rtl/registers/reg.vhd', 'rtl/blinds/blinds.vhd',
        'rtl/beat/beat.vhd', 'rtl/relay_lights/relay_lights.vhd',
        'rtl/uart/uart.vhd', 'rtl/arbiter/arbiter.vhd', 'rtl/top.vhd',
        'sim/rtl_units_tb.vhd', 'sim/uart_regression_tb.vhd',
        'sim/top_regression_tb.vhd', 'sim/wall_buttons_tb.vhd'
    ) | ForEach-Object { Join-Path $root $_ }
    & "$SimulatorBin\vcom.exe" -2008 -work work @sources
    if ($LASTEXITCODE -ne 0) { throw 'RTL/testbench compilation failed' }
    foreach ($test in @('beat_regression_tb', 'arbiter_regression_tb', 'blinds_regression_tb', 'uart_regression_tb', 'top_regression_tb', 'wall_buttons_tb')) {
        & "$SimulatorBin\vsim.exe" -c -onfinish exit -l "$test.log" "work.$test" -do (Join-Path $PSScriptRoot 'regression.do')
        $exitCode = $LASTEXITCODE
        $log = Get-Content "$test.log" -Raw
        if ($exitCode -ne 0 -or $log -match '\*\* (Failure|Fatal|Error):' -or $log -notmatch 'PASS:') {
            $failed += $test
        }
    }
} finally {
    Pop-Location
    Write-Host "Simulation logs: $build"
}
if ($failed.Count) { throw "Failed regressions: $($failed -join ', ')" }
Write-Host 'PASS: all RTL regressions'