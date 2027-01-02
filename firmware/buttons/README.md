# Button boards

One folder per room, each with one ESP32-C3 sketch. [dora_soba](dora_soba) is the sketch kept in
git. The [pin configurator](../../tools/pin_configurator/pin_configurator.html) generates the
sketches of other rooms from it. Setup, compiling and loading are described in
[the firmware README](../README.md).

Light button commands travel over ESP-NOW to a [receiver](../receiver), which forwards the raw
bytes to the FPGA. This page describes how the sketch behaves.

## Light command format

[light_protocol.h](dora_soba/light_protocol.h) encodes frames explicitly in little-endian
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

For the read `B4 0A 07`, the receiver must forward all three bytes to UART, collect **exactly 10 UART reply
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
  press again after the state is confirmed (`FPGA confirmed ON/OFF` in the debug prints). This avoids toggling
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
  channel. The step is 41 counts, set by `g_DIM_STEP` in `fpga/lights/rtl/top.vhd`, and the RTL
  stops at 41 (1%) and 4095. It spreads each step over 90 ms in single counts, so
  the light changes smoothly between packets. Bitmaps do not encode a step magnitude.
- The sender sends one packet every 100 ms during a hold (`DIM_STEP_MS`), so the
  full range takes 100 packets, or **10 seconds**. To change that time, change
  `g_DIM_STEP` and rebuild the bitstream. An FPGA with an older bitstream still
  steps by one count, which takes 409.5 seconds.
- No software duty cache is maintained: current per-channel duty is not readable
  from the RTL. On/off enable state is independently confirmed by readback.

## Blind buttons

- A short press (up to 400 ms) moves the blind fully up or down. Any press while the blind
  moves only stops it; the next press moves it again. A longer press moves the blind only
  while the button is held.
- While a blind moves, the sender reads its up and down registers every `BLIND_READ_MS`
  (500 ms). The FPGA clears them when the blind reaches the end, so the next press moves the
  blind at once. Without this, a press could count as a stop for the rest of the travel time.
  After 3 missing answers the sender uses only the travel time and asks again after
  a minute.
- Stop commands have no reply, so each stop is sent once and then repeated
  `BLIND_STOP_REPEATS` (3) times, `BLIND_STOP_REPEAT_MS` (100 ms) apart. A new
  movement cancels the remaining repeats and first stops the opposite direction.
- A movement command is repeated the same way: `BLIND_MOVE_REPEATS` (3) times,
  `BLIND_MOVE_REPEAT_MS` (100 ms) apart. Repeats don't change a blind that is
  already moving, and a stop cancels them.
- Each blind in `myBlinds` has its own `travelSeconds` (default 60, 1 to 131): the
  longest time one movement may take. If the FPGA has not reported the end 3 s after it
  (`BLIND_TRAVEL_MARGIN_MS`), the sender sends stop and treats the blind as stopped. Set it above the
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

With `DEBUG_PRINTS` on, the sender logs the exact frame and whether it was queued
([debug prints](../README.md#debug-prints)). A failed send is always logged. Neither queuing nor
the ESP-NOW delivery callback proves the FPGA applied the command. FPGA writes
have no reply; enable-register reads reconcile on/off state. This sketch does not
retry light writes or confirm initial-duty delivery. Do not automatically retry dim commands: duplicated
commands would apply extra steps. The initial duty is sent at
startup and again before every turn-on, so an FPGA that started late or restarted
(its initial duty resets to 0) still turns on at the configured brightness. All peers must remain on the same radio channel.

The 12-bit RTL defaults to a 5.625 MHz counter-step rate (22.5 MHz / 4), giving
approximately 1.37 kHz PWM. The sender cannot change this compile-time FPGA setting.

## Validation

[light_protocol_checks.cpp](dora_soba/light_protocol_checks.cpp) is compiled automatically
with the sketch. Compile-time assertions cover all 4096 duty values, clamping,
all 64 channels for enable/disable/increment/decrement, both configured groups,
frame sizes, length fields, delimiters, and byte ordering. They produce no runtime
traffic. Readback checks also cover the request bytes, all 64 returned channels,
ON/OFF and partial-group interpretation, marker bytes inside the payload, and
invalid response lengths/markers. These are protocol checks, not a simulation
of the radio scheduler or receiver. [bridge_protocol_checks.cpp](../receiver/bridge_protocol_checks.cpp)
additionally validates all 256 encoded lengths, UDP/ESP-NOW size limits, sender
packet compatibility and rejection of malformed commands/replies.
