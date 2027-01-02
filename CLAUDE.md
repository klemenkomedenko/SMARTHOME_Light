# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Smart home: one Lattice MachXO5 FPGA drives 64 PWM light channels, a second one drives 9 blinds and 10 relays. ESP32-C3 firmware controls both over UART.

## Layout

| Folder | Contents |
| --- | --- |
| `fpga/lights`, `fpga/blinds` | Two separate designs, each with `rtl/`, `sim/`, `radiant/` and a README |
| `firmware/buttons/<room>` | Button board sketches; `dora_soba` is the one in git |
| `firmware/receiver` | ESP-NOW/UDP to UART bridge |
| `hardware/` | KiCad boards and FPGA pin maps |
| `tools/` | Pin configurator page, Python UDP scripts |
| `docs/` | Architecture, build, protocol, hardware |

Update the matching page in `docs/` or the folder's README when behaviour, pins, paths or registers change.

## Commands

Run from the repository root.

**Lights regression** (Questa, about 25 s; exit code 0 = pass; needs a licensed install):

```
vsim -c -do fpga/lights/sim/run.do
```

**One clock/baud configuration** (after the regression has compiled the library; run from `fpga/lights/sim/.regression`):

```
vsim -c -t 1fs -gg_CLK_FREQ=22500000 -gg_BAUD_RATE=115200 work.rtl_regression_tb -do "run -all; quit -f"
```

- The testbench has no per-test selection; a configuration is the smallest unit. Look for `ALL RTL REGRESSION TESTS PASSED`.
- The Questa license allows one session at a time, so never run simulations in parallel.
- `vopt` errors about `_deps` or `@_opt` mean the generated library is stale: delete `fpga/lights/sim/.regression` and rerun.
- `sim/uart_tb.do` (both designs) is for the Questa GUI; it fails in batch mode. `sim/top_tb.v` is for waveforms, not pass/fail.

**Blinds regression** (Questa, PowerShell): `.\fpga\blinds\sim\run_regression.ps1`

**Both regressions without Questa**: the GHDL commands are in `docs/building.md`. Use one work folder per design, since their entity names are the same.

`pwm_ramp_tb` checks the smooth dimming and the full range. `top_pwm_rate_tb` checks the PWM rate and one dim command on the pins of `top`, with ideal clock stand-ins from `clk_stubs.vhd`; update it when `g_BEAT_FREQ`, `g_DIM_STEP` or `g_RAMP_PERIODS` changes.

**Firmware** (compile only, Windows PowerShell):

```
.\firmware\build_firmware.ps1 -Target sender
.\firmware\build_firmware.ps1 -Target receiver
```

This needs `arduino-cli.exe` in `firmware/` and a `secrets.h` in `firmware/buttons/dora_soba/` (sender) or `firmware/receiver/` (receiver), none of them in git, and the `esp32:esp32` core. The protocol tests are `static_assert`s in `*_protocol_checks.cpp`, so a successful build is the test. To check only the protocol headers, without the ESP32 toolchain:

```
g++ -std=gnu++17 -fsyntax-only firmware/buttons/dora_soba/light_protocol_checks.cpp
g++ -std=gnu++17 -fsyntax-only firmware/receiver/bridge_protocol_checks.cpp
```

Add `-Room <room>` to build another room's sketch. Keep one `.ino` per sketch folder, named like the folder.

**FPGA bitstream**: open `fpga/lights/radiant/lights.rdf` or `fpga/blinds/radiant/blinds.rdf` in Lattice Radiant and run the `impl_1` flow (top `top`; Synplify for lights, LSE for blinds). On a fresh clone, first regenerate the `clk_osc` and `clk_pll` IP from their tracked `.ipx`/`.cfg` files; the generated Verilog is not committed. Each `radiant/.gitignore` ignores everything by default, so a new hand-maintained input needs its own `!` line there.

**Verification status** (2027-01-01, after the move to this layout): both GHDL regressions, the `g++` checks and the pin configurator comparison passed. `build_firmware.ps1` was run with a stand-in for `arduino-cli`. The Questa commands, real firmware builds and the Radiant flow were not run.

## Architecture

```
buttons -> ESP32 sender --ESP-NOW--> ESP32 receiver --UART--> FPGA -> 64 PWM outputs
           (dora_soba.ino)           (receiver.ino)
           Python/UDP port 5000 -----^
```

In the lights FPGA (`fpga/lights/rtl/top.vhd`): `uart` -> `arbiter` (command FSM) -> `reg` (register bank) -> 64 x `pwm`, all stepped by one shared `beat`.

- **The same raw frames travel end to end.** Write: `4B addr len-1 data... 0D`, no reply. Read: `B4 addr len-1`, reply `87 data... 6D`. Parse by length, since data may contain marker bytes.
- **Register map** (`fpga/lights/rtl/registers/reg.vhd`; the blinds registers are in `docs/uart-protocol.md`). Each 64-bit field is 8 bytes, lowest byte = channels 0..7. A mask selects which channels the following write may change.

  | Address | Field |
  | --- | --- |
  | `00`-`01` | Initial duty, 12 bits used, low byte first |
  | `02`-`09` / `0A`-`11` | Enable mask / enable state |
  | `12`-`19` / `1A`-`21` | Increment mask / one-clock increment pulses |
  | `22`-`29` / `2A`-`31` | Decrement mask / one-clock decrement pulses |

- **A protocol or register change spans** `arbiter.vhd`/`reg.vhd`, the model in `fpga/lights/sim/rtl_regression_tb.vhd`, `light_protocol.h`, `bridge_protocol.h` and their checks, the Python scripts, `docs/uart-protocol.md`, `firmware/buttons/README.md` and the register map above.
- **On/off state comes from FPGA readback**, never optimistically from a button press. Duty cannot be read back, and dim commands must not be retried because each one applies another step.
- **Full-range dimming takes 10 s**: 100 dim commands, one per `DIM_STEP_MS` (100 ms) in the sender, each `g_DIM_STEP` (41) counts in `fpga/lights/rtl/top.vhd`. The PWM spreads each step over `g_RAMP_PERIODS` (3) x 41 PWM periods, 90 ms, so the light moves smoothly; keep that just under `DIM_STEP_MS`. Change them together. Dimming down stops at one step, not at 0.
- **Firmware never blocks on WiFi.** Both sketches hold the same `serviceWiFi()` code; only `radioBusy()` and the OTA names differ, so change both.
- **Debug output goes through `debugPrint()`**, switched by `DEBUG_PRINTS` in both sketches. It skips a line rather than wait for the serial buffer; use plain `Serial` only for startup messages, connection changes, warnings and errors.
- **Initial duty is global** and loads only while a channel is disabled, so set it before enabling channels.
- **PWM channels and on/off relays are numbered anticlockwise around their board**, seen from the top (`radiant/pins.pdc` of each design). When a pin moves, update the tables and drawings in `hardware/pin_maps/` too.
- **The blinds FPGA is a separate design** (`fpga/blinds/`, also named `top`). `uart`, `arbiter`, `beat` and `reg.vhd` are different versions there, so never copy them across. Its active-low wall buttons go straight to the relays, ORed with the UART control; wiring and limits are in `docs/wall-buttons.md`.
- **The clock is fixed at 22.5 MHz by the PLL IP.** To change it, regenerate the IP and update `g_CLK_FREQ` and its assertion in `top.vhd` together.

`firmware/buttons/README.md` and `firmware/receiver/README.md` cover queueing, timeouts and reply routing.

## Conventions

- RTL must stay VHDL-93 compatible; only testbenches use VHDL-2008.
- Use `numeric_std`, asynchronous active-high `i_rst`, and direct `entity work.x` instantiation (components only for the vendor IP).
- Prefixes: `i_`/`o_` ports, `s_` combinational, `r_` registered, `g_` generics, `c_` constants, `t_` types, `p_` processes. Existing entity names are lowercase. Comment ports and signals with `--!`.
- FSMs separate the state register, next-state logic and outputs, as in `arbiter.vhd`.
- A new RTL file must be added to the simulation script and the `.rdf` of its design, and to the GHDL commands in `docs/building.md`.
- Keep the `syn_preserve` attributes on the UART input synchronizer.
- `light_protocol.h` and `light_protocol_checks.cpp` in `firmware/receiver/` are manual copies of those in `firmware/buttons/dora_soba/`; edit the originals, then update the copies.
- `tools/pin_configurator/pin_configurator.html` embeds `dora_soba.ino` as `TEMPLATE`; its default settings must generate exactly that file. Never rename its `localStorage` keys (`dora_soba_rooms_v1`), or saved rooms are lost.
- The names `dora_soba` and `blinds-receiver-…` are also OTA hostnames of running devices. Don't change them as a clean-up.
- Credentials live in an untracked `secrets.h` in each sketch folder. To create it, copy `firmware/secrets.example.h` and fill it in. `upload_ota.bat` reads `OTA_PASSWORD` from it. Never print or commit its values.
