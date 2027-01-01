# Standalone ESP32 receiver bridge

Open [blinds_receiver_UDP.ino](blinds_receiver_UDP.ino) in Arduino IDE and select
the appropriate ESP32 board (the existing project uses ESP32-C3).

This folder contains the receiver and all its local dependencies:

- [bridge_protocol.h](bridge_protocol.h): FPGA command/reply validation.
- [bridge_protocol_checks.cpp](bridge_protocol_checks.cpp): compile-time bridge tests.
- [light_protocol.h](light_protocol.h) and
  [light_protocol_checks.cpp](light_protocol_checks.cpp): sender compatibility helpers/tests.
- Local `secrets.h`: WiFi and OTA credentials. Copy
  [secrets.example.h](../../dora_soba/secrets.example.h) here as `secrets.h` and fill it in.
  Do not share or commit this file.

Install the Espressif ESP32 Arduino board package; WiFi, ESP-NOW, OTA and FreeRTOS
dependencies come with it. No sender sketch belongs in this folder.

## Compile and load to the ESP32

Run the commands in PowerShell, in this folder:

```
cd C:\project\mystuff\SMARTHOME_LightAI\reciver\blinds_receiver_UDP
```

The folder needs `arduino-cli.exe` and your `secrets.h`. Neither is in git.

### 1. Install the ESP32 package (once per computer)

Skip this if `.\arduino-cli.exe core list` already shows `esp32:esp32`.

```
.\arduino-cli.exe core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
.\arduino-cli.exe core install esp32:esp32 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
```

### 2. Compile

```
.\arduino-cli.exe compile --fqbn esp32:esp32:esp32c3 .
```

The dot at the end means "this folder". The protocol tests run during the compile, so
a build without errors also passes them.

### 3. Load over USB (always the first time)

Connect the board, find its port, then compile and load in one step. Replace `COM5`
with your port:

```
.\arduino-cli.exe board list
.\arduino-cli.exe compile --upload -p COM5 --fqbn esp32:esp32:esp32c3 .
```

If it can't connect, put the ESP32 in download mode: hold BOOT (GPIO9 to GND), press
and release EN (reset), release BOOT, and load again. Press EN once more afterwards.

### 4. Check that it runs

```
.\arduino-cli.exe monitor -p COM5 -c baudrate=115200
```

Press EN. The receiver prints its MAC address, which you enter in the pin
configurator, and its OTA hostname. When it finds the router it also prints its IP
address. Press Ctrl+C to close the monitor; the port must be free before you load
again.

These messages come out on the TX pin, for a USB-to-serial adapter. If the board is
connected by the ESP32-C3's own USB pins and the monitor stays empty, load it with
`--fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc` instead.

### 5. Update over Wi-Fi (later updates)

This works once the receiver runs this sketch and is connected to the router. The
computer must be on the same network. Replace the IP address, and use the
`OTA_PASSWORD` the receiver was last loaded with:

```
.\arduino-cli.exe compile --fqbn esp32:esp32:esp32c3 .
.\arduino-cli.exe upload --fqbn esp32:esp32:esp32c3 --protocol network --port 192.168.1.50 --discovery-timeout 10s --upload-field "password=YOUR_OTA_PASSWORD" .
```

`.\arduino-cli.exe board list --discovery-timeout 10s` shows the receivers on the
network. If the upload says `port not found`, the computer can't see the receiver there.
If the update doesn't start, allow it in Windows Firewall or load over USB.

Load the same sketch to every receiver. Each one makes its own name from its MAC
address, so nothing needs to be changed per board.

## Connections and behaviour

UART: 115200 baud, 8N1; ESP32 TX GPIO8 -> FPGA RX, ESP32 RX GPIO10 <- FPGA TX.
The OTA hostname is `blinds-receiver-` plus the last three bytes of the MAC address,
for example `blinds-receiver-84A6D8`. The receiver prints it at startup.

UDP listens on port 5000. Complete FPGA read replies return to the requesting
UDP IP/port or ESP-NOW MAC. FPGA writes have no acknowledgment.

`dora_soba/build_firmware.ps1 -Target receiver` builds this folder. Only
`light_protocol.h` and `light_protocol_checks.cpp` are copies: the originals are
in `dora_soba`, and edits there do not update this folder by themselves.