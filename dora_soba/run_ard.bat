arduino-cli compile --fqbn esp32:esp32:esp32c3 dora_soba.ino
arduino-cli upload --fqbn esp32:esp32:esp32c3 --protocol network --port 192.168.0.141 --upload-field password=NoNe .
@echo off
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