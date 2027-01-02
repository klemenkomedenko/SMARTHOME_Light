# Receiver

Passes commands from ESP-NOW and UDP to an FPGA and returns its replies. Every receiver runs
this sketch, for the lights as well as for the blinds.

Open [receiver.ino](receiver.ino) in Arduino IDE and select
the appropriate ESP32 board (the existing project uses ESP32-C3).

This folder contains the receiver and all its local dependencies:

- [bridge_protocol.h](bridge_protocol.h): FPGA command/reply validation.
- [bridge_protocol_checks.cpp](bridge_protocol_checks.cpp): compile-time bridge tests.
- [light_protocol.h](light_protocol.h) and
  [light_protocol_checks.cpp](light_protocol_checks.cpp): sender compatibility helpers/tests.
- Local `secrets.h`: WiFi and OTA credentials. Copy
  [secrets.example.h](../secrets.example.h) here as `secrets.h` and fill it in.
  Do not share or commit this file.

Install the Espressif ESP32 Arduino board package; WiFi, ESP-NOW, OTA and FreeRTOS
dependencies come with it. No sender sketch belongs in this folder.

## Compile and load to the ESP32

Run the commands in PowerShell, in this folder. From the repository root:

```
cd firmware\receiver
```

`arduino-cli.exe` is expected one folder up, in `firmware`, and your `secrets.h` in this folder.
Neither is in git.

### 1. Install the ESP32 package (once per computer)

Skip this if `..\arduino-cli.exe core list` already shows `esp32:esp32`.

```
..\arduino-cli.exe core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
..\arduino-cli.exe core install esp32:esp32 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
```

### 2. Compile

```
..\arduino-cli.exe compile --fqbn esp32:esp32:esp32c3 .
```

The dot at the end means "this folder". The protocol tests run during the compile, so
a build without errors also passes them.

### 3. Load over USB (always the first time)

Connect the board, find its port, then compile and load in one step. Replace `COM5`
with your port:

```
..\arduino-cli.exe board list
..\arduino-cli.exe compile --upload -p COM5 --fqbn esp32:esp32:esp32c3 .
```

If it can't connect, put the ESP32 in download mode: hold BOOT (GPIO9 to GND), press
and release EN (reset), release BOOT, and load again. Press EN once more afterwards.

### 4. Check that it runs

```
..\arduino-cli.exe monitor -p COM5 -c baudrate=115200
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
..\arduino-cli.exe compile --fqbn esp32:esp32:esp32c3 .
..\arduino-cli.exe upload --fqbn esp32:esp32:esp32c3 --protocol network --port 192.168.1.50 --discovery-timeout 10s --upload-field "password=YOUR_OTA_PASSWORD" .
```

`..\arduino-cli.exe board list --discovery-timeout 10s` shows the receivers on the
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

`firmware/build_firmware.ps1 -Target receiver` builds this folder. Only
`light_protocol.h` and `light_protocol_checks.cpp` are copies: the originals are
in `firmware/buttons/dora_soba`, and edits there do not update this folder by themselves.

## Commands and replies

The receiver accepts commands from UDP port
5000 and ESP-NOW. Both enter one bounded, thread-safe FIFO. Every entry retains
its originating protocol and UDP IP/source port or ESP-NOW source MAC. Only one
command owns the UART until it has completed; new arrivals cannot replace the
destination of an in-progress response.

- Writes (`4B`) are validated before forwarding, including exact length and final
  `0D`. The bridge waits for UART transmission to finish, then moves on after a
  2 ms guard. **The current RTL sends no write response**: the bridge does not
  echo the command or fabricate an acknowledgment. Read registers to verify writes.
- Reads (`B4`) must be exactly three bytes. The expected reply size is the encoded
  length plus three (`87`, N data bytes, `6D`). The bridge collects that exact
  number, validates the markers, and sends the raw complete reply back through
  the same transport to the command's original source. It does not send replies
  to a fixed MAC or the most recent network client.
- `B4 0A 07` therefore returns exactly `87 ENABLE[8] 6D` as one ten-byte UDP
  datagram or ESP-NOW packet. Marker bytes inside the data never end a response.
- A 150 ms total read deadline also covers partially received replies. Invalid
  or incomplete replies are discarded, not forwarded as success. Following an
  error/unsolicited UART byte, the bridge drains input and waits 150 ms of quiet
  before processing more commands to avoid attributing late data to another client.
- The queue holds eight commands. Commands older than 75 ms are discarded before
  UART execution, keeping normal read turnaround within the sender's 250 ms
  timeout and preventing a long backlog of stale dim pulses. Invalid/oversized
  commands or queue overflow are dropped; UDP rejection and queue expiry are
  logged. There is no retry, deduplication, or network error-reply protocol.
- UDP supports the full RTL range: up to 256 write/read data bytes (260-byte
  command, 258-byte reply). ESP-NOW compatibility is limited to 250-byte packets:
  up to 246 write data bytes and 248 read data bytes. Larger requests are rejected
  before UART execution, not truncated or fragmented.

The same sketch serves the lights FPGA and the blinds FPGA. Incoming networks should be
trusted: ESP-NOW peers are unencrypted and no command authentication is added.
This is best-effort control, not guaranteed delivery or a safety-rated motor-stop
path: queue overflow, expired commands, radio outages and OTA can lose commands.
ESP-NOW reply peers are retained up to the SDK peer limit (normally 20); adding
further distinct clients can fail until restart. [Debug prints](../README.md#debug-prints)
are skipped when the serial buffer is full, to avoid delaying UART service. Timing budgets are not hard real-time
guarantees; WiFi/OTA and OS scheduling can still exceed client deadlines. A quiet
recovery interval reduces stale-reply risk but cannot prove correlation if the
FPGA produces an arbitrarily late valid response; the raw protocol has no IDs.
