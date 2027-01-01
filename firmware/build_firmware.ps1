param(
    [ValidateSet('sender', 'receiver')]
    [string]$Target = 'sender',
    [string]$Room = 'dora_soba', # Sender only: folder and sketch name in buttons\
    [string]$Fqbn = 'esp32:esp32:esp32c3'
)

$ErrorActionPreference = 'Stop'
# Arduino concatenates every .ino in a sketch folder, so stage ONLY the selected one.
# Each sketch folder holds its own protocol files and secrets.h.
if ($Target -eq 'receiver') {
    $sourceRoot = Join-Path $PSScriptRoot 'receiver'
} else {
    $sourceRoot = Join-Path $PSScriptRoot "buttons\$Room"
}
$stageRoot = Join-Path ([IO.Path]::GetTempPath()) ('smarthome-' + [guid]::NewGuid())
$sketch = Join-Path $stageRoot $Target
$exitCode = 1
try {
    New-Item -ItemType Directory -Path $sketch -Force | Out-Null
    $source = if ($Target -eq 'receiver') { 'receiver.ino' } else { "$Room.ino" }
    Copy-Item (Join-Path $sourceRoot $source) (Join-Path $sketch "$Target.ino")
    $support = @('secrets.h', 'light_protocol.h', 'light_protocol_checks.cpp')
    if ($Target -eq 'receiver') {
        $support += @('bridge_protocol.h', 'bridge_protocol_checks.cpp')
    }
    foreach ($name in $support) {
        Copy-Item (Join-Path $sourceRoot $name) (Join-Path $sketch $name)
    }
    & (Join-Path $PSScriptRoot 'arduino-cli.exe') compile --fqbn $Fqbn $sketch
    $exitCode = $LASTEXITCODE
} finally {
    # Remove only this invocation's generated sketch, including staged secrets.
    if (Test-Path $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
}
exit $exitCode