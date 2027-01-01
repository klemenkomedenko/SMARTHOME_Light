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
        'blinds_rtl/registers/reg.vhd', 'blinds_rtl/blinds/blinds.vhd',
        'blinds_rtl/beat/beat.vhd', 'blinds_rtl/buttons/blind_buttons.vhd',
        'blinds_rtl/reley_lights/reley_lights.vhd',
        'blinds_rtl/uart/uart.vhd', 'blinds_rtl/arbiter/arbiter.vhd', 'blinds_rtl/top.vhd',
        'blinds_sim/rtl_units_tb.vhd', 'blinds_sim/uart_regression_tb.vhd',
        'blinds_sim/top_regression_tb.vhd', 'blinds_sim/wall_buttons_tb.vhd'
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