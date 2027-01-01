@echo off
setlocal DisableDelayedExpansion

rem arduino-cli.exe is in the firmware folder, two levels up.
cd /d "%~dp0"
set "PATH=%~dp0..\..;%PATH%"

rem The OTA password comes from the untracked secrets.h next to this script.
set "OTA_PASSWORD="
for /f tokens^=2^ delims^=^" %%P in ('findstr /r /c:"^#define  *OTA_PASSWORD  *" "%~dp0secrets.h"') do set "OTA_PASSWORD=%%P"
if not defined OTA_PASSWORD (
    echo OTA_PASSWORD not found. Copy firmware\secrets.example.h here as secrets.h and fill it in.
    pause
    exit /b 1
)

arduino-cli compile --fqbn esp32:esp32:esp32c3 dora_soba.ino
arduino-cli upload --fqbn esp32:esp32:esp32c3 --protocol network --port 192.168.0.141 --upload-field "password=%OTA_PASSWORD%" .
set IP=192.168.0.141

:loop
ping -n 1 -w 1000 %IP% | find "TTL=" >nul

if errorlevel 1 (
    echo No response. Trying again...
    timeout /t 1 /nobreak >nul
    goto loop
)

echo Device %IP% is responding!
pause