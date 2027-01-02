# How the system works

## The parts

| Part | Hardware | Job |
| --- | --- | --- |
| Button board | ESP32-C3, one per room | Reads up to 12 buttons, sends commands by ESP-NOW |
| Receiver | ESP32-C3, one per FPGA | Passes commands from ESP-NOW and UDP to the FPGA, returns its replies |
| Lights FPGA | LFMXO5-25 on the carry board | Dims 64 channels with 12-bit PWM |
| Blinds FPGA | LFMXO5-25 on the relay board | Moves 9 blinds, switches 10 relays, reads the wall buttons |

ESP-NOW is a direct radio link between ESP32 boards. It works without a router. WiFi is only
needed for updates over the air (OTA) and for the Python scripts.

## The path of a command

1. A button board turns a press into one raw command frame.
2. The receiver checks the frame and puts it in a queue, so only one command uses the UART at
   a time.
3. The FPGA stores the data in its registers, and the outputs follow.
4. For a read, the FPGA reply goes back to the board or PC that asked. Writes get no reply.

The same bytes travel the whole way. [The UART protocol](uart-protocol.md) describes them.

## Lights

- A short press (up to 500 ms) switches the light, a longer one dims it.
- The button board reads the on/off state from the FPGA about twice per second. It never
  assumes that a command arrived. While the state is unknown, a press is ignored.
- The brightness at switch-on is one value for the whole FPGA. It is sent before every
  turn-on.
- Dimming over the full range takes 10 s: 100 commands, one every 100 ms, 41 of 4096 steps
  each. The FPGA spreads each command over 90 ms so the light changes smoothly. Dimming down
  stops at 1 %.
- The PWM frequency is 1373 Hz (22.5 MHz / 4 / 4096).

## Blinds and relays

- After each restart a blind opens and closes fully and ignores the button boards until it is
  done. This gives it a known position.
- The position is counted by time. Each blind has its own travel time, 60 s by default and
  131 s at most. The opening after a restart takes this time too, but at least 60 s.
- Setup is sent again every 5 s, so an FPGA that restarted is set up again by itself.
- A relay toggles each time it receives a 1.
- The wall buttons go straight to the blind relays. The position count does not include them,
  and nothing prevents up and down from being on together. See [wall buttons](wall-buttons.md).

## Inside the FPGAs

Both designs use the same chain: `uart` receives bytes, `arbiter` turns them into register
reads and writes, and the registers drive the output blocks. `beat` provides the time base.

| | Lights | Blinds |
| --- | --- | --- |
| Top level | `fpga/lights/rtl/top.vhd` | `fpga/blinds/rtl/top.vhd` |
| Output blocks | 64 x `pwm` | 9 x `blinds`, 10 x `relay_lights` |
| Clock from the PLL | 22.5 MHz | 18 MHz |
| Beat | 5.625 MHz | 500 Hz |
| Device | LFMXO5-25-9BBG256C | LFMXO5-25-7BBG256C |
| Synthesis | Synplify | LSE |

`uart`, `arbiter`, `beat` and `reg` exist in both designs, but they are **different versions**.
Do not copy one over the other. Both top levels are named `top`, so never compile the two
designs into the same library.

## Firmware without WiFi

Both sketches search for the router in the background and never wait for it. All boards must
be on the same radio channel; setting the router to channel 1 avoids problems. Details are in
[the button board README](../firmware/buttons/README.md#working-without-wifi).
