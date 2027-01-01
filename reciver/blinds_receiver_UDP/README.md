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

UART: 115200 baud, 8N1; ESP32 TX GPIO8 -> FPGA RX, ESP32 RX GPIO10 <- FPGA TX.
The OTA hostname is `blinds-receiver-` plus the last three bytes of the MAC address,
for example `blinds-receiver-84A6D8`. The receiver prints it at startup.

UDP listens on port 5000. Complete FPGA read replies return to the requesting
UDP IP/port or ESP-NOW MAC. FPGA writes have no acknowledgment.

`dora_soba/build_firmware.ps1 -Target receiver` builds this folder. Only
`light_protocol.h` and `light_protocol_checks.cpp` are copies: the originals are
in `dora_soba`, and edits there do not update this folder by themselves.