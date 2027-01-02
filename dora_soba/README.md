# ESP32 sender and 12-bit light RTL

The sender in [dora_soba.ino](dora_soba.ino) targets ESP32-C3, matching the
existing build configuration. Light button commands travel over ESP-NOW to a
separate receiver, which forwards the raw bytes to the FPGA at **115200 baud,
8N1**. [blinds_receiver_UDP.ino](../reciver/blinds_receiver_UDP/blinds_receiver_UDP.ino) is that bridge. It uses
ESP32 TX GPIO8 -> FPGA RX and ESP32 RX GPIO10 <- FPGA TX, preserving the supplied
wiring. Verify board pin suitability, common ground and logic levels before use.

## Local credentials

WiFi and OTA credentials live in `secrets.h`, which git ignores. Before the first
build, copy [secrets.example.h](secrets.example.h) to `secrets.h` in this folder
and fill in your own values. The sender and `run_ard.bat` read that file. The
receiver reads its own copy, so put your `secrets.h` in
`reciver/blinds_receiver_UDP` too. Never commit real values.

When you change `OTA_PASSWORD`, a running device still expects the old one until
it has been flashed with the new firmware. Flash that first update over USB, or
send it over the network using the old password.

## Light command format

[light_protocol.h](light_protocol.h) encodes frames explicitly in little-endian
order. It does not transmit a C++ structure or its padding.

| Command | Raw ESP-NOW payload / FPGA UART bytes |
| --- | --- |
| Initial duty | `4B 00 01 LOW HIGH 0D` (6 bytes) |
| Enable/disable | `4B 02 0F MASK[8] VALUE[8] 0D` (20 bytes) |
| Increment | `4B 12 0F MASK[8] PULSE_BITS[8] 0D` (20 bytes) |
| Decrement | `4B 22 0F MASK[8] PULSE_BITS[8] 0D` (20 bytes) |
| Read enable state | `B4 0A 07` (3 bytes; no terminator) |
| Enable read reply | `87 ENABLE[8] 6D` (10 bytes; receiver to sender) |

Length is data-byte count minus one. Each bitmap's lowest byte contains channels
0..7. The mask controls which channels a value or pulse may change. The two
configured groups and their receiver addresses are preserved. Blind packet
construction and receiver destination are unchanged.

**Receiver migration:** a receiver that previously accepted only 20-byte light
packets must now accept 6/20-byte writes and 3-byte reads. For writes only,
validate `received_length == frame[2] + 5`,
check the header and final byte, and forward the entire frame without adding
mask bytes or debug text. A duty write must be exactly 6 bytes; forwarding a
padded 20-byte packet is incorrect. Preserve ordering and never interleave UART
bytes from different ESP-NOW packets. Keep gaps inside a command below 100 ms.

For `B4 0A 07`, forward all three bytes to UART, collect **exactly 10 UART reply
bytes**, validate `87` and `6D`, then send those 10 bytes as one ESP-NOW message
to the requesting sender's MAC. The receiver must add the sender as an ESP-NOW
peer if required by its SDK. Do not echo the request, split the reply into
individual ESP-NOW messages, or include text/IP headers. Reply after receiving
the final UART stop bit, and serialize all clients sharing the FPGA UART.

## Confirmed on/off state

- The sender polls enable registers `0A–11` approximately every 500 ms per unique
  receiver and requests a read after each enable/disable write. Groups sharing
  one receiver reuse the same full 64-bit snapshot.
- `lightOn` is updated from validated readback, **not optimistically on a button
  event**. A group is ON if **any bit selected by its mask** is enabled. A partly
  enabled group is therefore ON, and a short tap can turn the whole group off.
  For multiple destinations, all snapshots must be fresh; ON is the OR across
  those destinations.
- The state is initially UNKNOWN. Missing replies (250 ms timeout) or snapshots
  older than 2 seconds make it UNKNOWN, not OFF. The last boolean value is
  retained but must not be used while `stateKnown` is false.
- A press that starts while state is unknown is ignored through its release;
  press again after the log reports `FPGA confirmed ON/OFF`. This avoids toggling
  the wrong way when the actual FPGA state is unavailable. Dimming pauses while
  state is unknown. Enable writes invalidate the snapshot until the follow-up read.
- The WiFi receive callback only copies messages to a bounded queue. Parsing,
  source-MAC checking, freshness checks, and button-state updates happen in
  `loop()`. Malformed, wrong-source, unsolicited, and expired replies are ignored.
- At most one light read is outstanding. Light writes wait in an 8-entry queue
  until that read completes/times out; no light write is sent during a read.
  A 10 ms guard separates light transactions, and a timeout adds a 150 ms recovery
  gap. Writes queued for more than 500 ms are discarded instead of replaying an
  old dimming backlog. Queue-full and timeout conditions are logged.
- Readback reports **enable state**, not emitted light. An enabled channel with
  duty zero still counts as ON; actual duty and lamp/driver faults are not exposed
  by this RTL's enable registers.

The raw UART protocol has no transaction ID. The bridge must return one response
per read in order, within the sender's timeout, and discard stale UART responses
after a failed transaction. A very late response from the same MAC during a
later read cannot be distinguished by this sender; stronger correlation requires
an ESP-NOW envelope implemented on both ends. The bridge now implements this reply
path; readback will still time out until the updated receiver firmware is running
with working bidirectional UART wiring and a matching radio channel.

## Receiver command processing and return routing

[blinds_receiver_UDP.ino](../reciver/blinds_receiver_UDP/blinds_receiver_UDP.ino) accepts commands from UDP port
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

This framing targets the **current workspace RTL**. Despite the receiver's legacy
filename, a different blind-controller FPGA that replies to writes or uses other
read delimiters needs its own protocol adaptation. Incoming networks should be
trusted: ESP-NOW peers are unencrypted and no command authentication is added.
This is best-effort control, not guaranteed delivery or a safety-rated motor-stop
path: queue overflow, expired commands, radio outages and OTA can lose commands.
ESP-NOW reply peers are retained up to the SDK peer limit (normally 20); adding
further distinct clients can fail until restart. Raw-frame logging is disabled by
default to avoid delaying UART service. Timing budgets are not hard real-time
guarantees; WiFi/OTA and OS scheduling can still exceed client deadlines. A quiet
recovery interval reduces stale-reply risk but cannot prove correlation if the
FPGA produces an arbitrarily late valid response; the raw protocol has no IDs.

## Brightness and dimming

- Initial duty is a 12-bit number (0..4095), not a 64-bit channel bitmap.
- The new default is **2048 (50%)**, sent as `4B 00 01 00 08 0D` during startup.
  Set `DEFAULT_BRIGHTNESS` to 128 to retain the former numeric value (3.125%).
- The initial duty register is global to one FPGA. Groups sharing a receiver
  must use the same configured initial duty. Both configured groups currently do.
- Initialize before enabling channels. Writing initial duty does not update
  already-enabled channels; disabled channels continuously load it. Turning a
  channel off and on therefore returns it to initial duty, not its last dim level.
- Each increment/decrement packet requests exactly **one step** per selected
  channel. The step is 41 counts, set by `g_DIM_STEP` in `rtl/top.vhd`, and the RTL
  stops at 41 (1%) and 4095. It spreads each step over 90 ms in single counts, so
  the light changes smoothly between packets. Bitmaps do not encode a step magnitude.
- The sender sends one packet every 100 ms during a hold (`DIM_STEP_MS`), so the
  full range takes 100 packets, or **10 seconds**. To change that time, change
  `g_DIM_STEP` and rebuild the bitstream. An FPGA with an older bitstream still
  steps by one count, which takes 409.5 seconds.
- No software duty cache is maintained: current per-channel duty is not readable
  from the RTL. On/off enable state is independently confirmed by readback.

## Blind buttons

- Stop commands have no reply, so each stop is sent once and then repeated
  `BLIND_STOP_REPEATS` (3) times, `BLIND_STOP_REPEAT_MS` (100 ms) apart. A new
  movement cancels the remaining repeats and first stops the opposite direction.
- A movement command is repeated the same way: `BLIND_MOVE_REPEATS` (3) times,
  `BLIND_MOVE_REPEAT_MS` (100 ms) apart. Repeats don't change a blind that is
  already moving, and a stop cancels them.
- Each blind in `myBlinds` has its own `travelSeconds` (default 60, 1 to 131): the
  longest time one movement may take. When it has passed, the sender sends stop and
  treats the blind as stopped, so the next press moves it at once. Set it above the
  blind's full travel time; a shorter value stops it early. At startup the sender
  also writes this time to the blind FPGA as that blind's travel limit.
- The FPGA ignores a blind's buttons until it has received this setup, so the
  sender repeats it every `BLIND_SETUP_RESEND_MS` (5 s). A blind that is already
  set up does not react. One that lost its setup, for example because its FPGA
  restarted, opens and closes fully and then accepts buttons again.

## Working without WiFi

The buttons and the radio link do not need WiFi; only OTA and UDP do. Both sketches
search for the router in the background and never wait for it:

- Each scan covers one channel for about 120 ms. The first pass over all 13
  channels starts at once; later scans are 5 seconds apart, and every second one
  checks the channel where the router was last seen. That channel is saved, so it
  survives a power cut.
- Scans wait while a button is pressed or a command or reply needs the radio. In
  the sender, a button press also ends a running scan.
- Without the router, all boards use `ESPNOW_CHANNEL`. Once connected, a board
  follows the router's channel. If that is a different channel, the boards cannot
  reach each other until all of them have connected or lost the router. Setting
  the router to `ESPNOW_CHANNEL` avoids this.
- The sender sends its startup packets when the first search has finished, or at
  the first button press.

## Delivery and limitations

The sender logs the exact frame and whether it was queued. Neither queuing nor
the ESP-NOW delivery callback proves the FPGA applied the command. FPGA writes
have no reply; enable-register reads reconcile on/off state. This sketch does not
retry light writes or confirm initial-duty delivery. Do not automatically retry dim commands: duplicated
commands would apply extra steps. The initial duty is sent at
startup and again before every turn-on, so an FPGA that started late or restarted
(its initial duty resets to 0) still turns on at the configured brightness. All peers must remain on the same radio channel.

The 12-bit RTL defaults to a 5.625 MHz counter-step rate (22.5 MHz / 4), giving
approximately 1.37 kHz PWM. The sender cannot change this compile-time FPGA setting.

## Validation

[light_protocol_checks.cpp](light_protocol_checks.cpp) is compiled automatically
with the sketch. Compile-time assertions cover all 4096 duty values, clamping,
all 64 channels for enable/disable/increment/decrement, both configured groups,
frame sizes, length fields, delimiters, and byte ordering. They produce no runtime
traffic. Readback checks also cover the request bytes, all 64 returned channels,
ON/OFF and partial-group interpretation, marker bytes inside the payload, and
invalid response lengths/markers. These are protocol checks, not a simulation
of the radio scheduler or receiver. [bridge_protocol_checks.cpp](../reciver/blinds_receiver_UDP/bridge_protocol_checks.cpp)
additionally validates all 256 encoded lengths, UDP/ESP-NOW size limits, sender
packet compatibility and rejection of malformed commands/replies.

Use the VS Code tasks **Build ESP32-C3 sender** and **Build ESP32-C3 receiver
bridge**. [build_firmware.ps1](build_firmware.ps1) stages only the selected sketch
and supporting files in a temporary directory, builds with `esp32:esp32:esp32c3`,
then removes the staging directory. Its `Fqbn` parameter can select another board
if required. Neither task uploads firmware. An actual build is required even if
VS Code IntelliSense cannot locate the ESP32 headers.

Do not compile this directory as a single Arduino sketch: it contains independent
programs with their own `setup()`/`loop()`. The older [sender.ino](sender.ino) is
not the UART bridge and is excluded from both tasks; its legacy code is untouched.

The separate Python utilities are unchanged. Their UDP packets can use this bridge;
their optional TCP mode is not supported here. Their on/off packets still need
initial duty configured beforehand; writes still produce no FPGA acknowledgment.