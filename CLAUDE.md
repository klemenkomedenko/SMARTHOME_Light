# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Smart-home lighting: a Lattice MachXO5 FPGA drives 64 PWM channels, controlled over UART by ESP32-C3 firmware.

## Commands

Run from the repository root.

**RTL regression** (Questa, about 25 s; exit code 0 = pass; needs a licensed install):

```
vsim -c -do sim/run.do
```

**One clock/baud configuration** (after the regression has compiled the library; run from `sim/.regression`):

```
vsim -c -t 1fs -gg_CLK_FREQ=22500000 -gg_BAUD_RATE=115200 work.rtl_regression_tb -do "run -all; quit -f"
```

- The testbench has no per-test selection; a configuration is the smallest unit. Look for `ALL RTL REGRESSION TESTS PASSED`.
- The Questa license allows one session at a time, so never run simulations in parallel.
- `vopt` errors about `_deps` or `@_opt` mean the generated library is stale: delete `sim/.regression` and rerun.
- `rtl/uart/questa_uart_tb.do` is for the Questa GUI; it fails in batch mode. `sim/top_tb.v` is for waveforms, not pass/fail.

**RTL regression without Questa** (GHDL; repeat the `rtl_regression_tb` line for each clock/baud pair in `sim/regression.do`):

```
mkdir -p /tmp/ghdl
ghdl -a --std=08 --workdir=/tmp/ghdl rtl/uart/uart.vhd rtl/pwm/pwm.vhd rtl/pwm/beat.vhd rtl/registers/reg.vhd rtl/arbiter/arbiter.vhd sim/clk_stubs.vhd rtl/top.vhd sim/rtl_regression_tb.vhd sim/top_pwm_rate_tb.vhd sim/pwm_ramp_tb.vhd
ghdl -r --std=08 --workdir=/tmp/ghdl rtl_regression_tb -gg_CLK_FREQ=22500000 -gg_BAUD_RATE=115200
ghdl -r --std=08 --workdir=/tmp/ghdl top_pwm_rate_tb
ghdl -r --std=08 --workdir=/tmp/ghdl pwm_ramp_tb
ghdl -r --std=08 --workdir=/tmp/ghdl pwm_ramp_tb -gg_FULL_RANGE=true
```

`pwm_ramp_tb` checks the smooth dimming and the full range. `top_pwm_rate_tb` checks the PWM rate and one dim command on the pins of `top`, with ideal clock stand-ins from `sim/clk_stubs.vhd`; update it when `g_BEAT_FREQ`, `g_DIM_STEP` or `g_RAMP_PERIODS` changes.

**Firmware** (compile only, Windows PowerShell):

```
.\dora_soba\build_firmware.ps1 -Target sender
.\dora_soba\build_firmware.ps1 -Target receiver
```

This needs `arduino-cli.exe` in `dora_soba/`, `secrets.h` in `dora_soba/` (sender) or `reciver/blinds_receiver_UDP/` (receiver), none of them in git, and the `esp32:esp32` core. The protocol tests are `static_assert`s in `*_protocol_checks.cpp`, so a successful build is the test. To check only the protocol headers, without the ESP32 toolchain:

```
g++ -std=gnu++17 -fsyntax-only dora_soba/light_protocol_checks.cpp
g++ -std=gnu++17 -fsyntax-only reciver/blinds_receiver_UDP/bridge_protocol_checks.cpp
```

Don't compile `dora_soba/` as one sketch: it holds several independent programs.

**FPGA bitstream**: open `radiant/radiant.rdf` in Lattice Radiant and run the `impl_1` flow (Synplify, top `top`). On a fresh clone, first regenerate the `clk_osc` and `clk_pll` IP from their tracked `.ipx`/`.cfg` files; the generated Verilog is not committed. `radiant/.gitignore` ignores everything by default, so a new hand-maintained input needs its own `!` line there.

**Verification status** (2027-01-01): the GHDL regression passed in all three configurations, `top_pwm_rate_tb` and `pwm_ramp_tb` passed and the `g++` checks passed. The Questa commands, the PowerShell firmware build and the Radiant flow were not run when this file was checked; only their scripts and paths were compared with the repository.

## Architecture

```
buttons -> ESP32 sender --ESP-NOW--> ESP32 receiver --UART--> FPGA -> 64 PWM outputs
           (dora_soba.ino)           (blinds_receiver_UDP.ino)
           Python/UDP port 5000 -----^
```

In the FPGA (`rtl/top.vhd`): `uart` -> `arbiter` (command FSM) -> `reg` (register bank) -> 64 x `pwm`, all stepped by one shared `beat`.

- **The same raw frames travel end to end.** Write: `4B addr len-1 data... 0D`, no reply. Read: `B4 addr len-1`, reply `87 data... 6D`. Parse by length, since data may contain marker bytes.
- **Register map** (`rtl/registers/reg.vhd`). Each 64-bit field is 8 bytes, lowest byte = channels 0..7. A mask selects which channels the following write may change.

  | Address | Field |
  | --- | --- |
  | `00`-`01` | Initial duty, 12 bits used, low byte first |
  | `02`-`09` / `0A`-`11` | Enable mask / enable state |
  | `12`-`19` / `1A`-`21` | Increment mask / one-clock increment pulses |
  | `22`-`29` / `2A`-`31` | Decrement mask / one-clock decrement pulses |

- **A protocol or register change spans** `arbiter.vhd`/`reg.vhd`, the model in `sim/rtl_regression_tb.vhd`, `light_protocol.h`, `bridge_protocol.h` and their checks, the Python scripts, `dora_soba/README.md` and the register map above.
- **On/off state comes from FPGA readback**, never optimistically from a button press. Duty cannot be read back, and dim commands must not be retried because each one applies another step.
- **Full-range dimming takes 10 s**: 100 dim commands, one per `DIM_STEP_MS` (100 ms) in the sender, each `g_DIM_STEP` (41) counts in `rtl/top.vhd`. The PWM spreads each step over `g_RAMP_PERIODS` (3) x 41 PWM periods, 90 ms, so the light moves smoothly; keep that just under `DIM_STEP_MS`. Change them together. Dimming down stops at one step, not at 0.
- **Firmware never blocks on WiFi.** Both sketches hold the same `serviceWiFi()` code; only `radioBusy()` and the OTA names differ, so change both.
- **Initial duty is global** and loads only while a channel is disabled, so set it before enabling channels.
- **PWM channels and on/off relays are numbered anticlockwise around their board**, seen from the top (`radiant/input.pdc`, `blinds_radiant_1/pins.pdc`). When a pin moves, update the tables and drawings in `pcb/` too.
- **The blinds FPGA is a separate design** (`blinds_rtl/`, `blinds_sim/`, `blinds_radiant_1/`, also named `top`). Its active-low wall buttons go straight to the relays, ORed with the UART control; wiring and limits are in `blinds_rtl/buttons/README.md`.
- **The clock is fixed at 22.5 MHz by the PLL IP.** To change it, regenerate the IP and update `g_CLK_FREQ` and its assertion in `top.vhd` together.

`dora_soba/README.md` covers queueing, timeouts and reply routing in the firmware.

## Conventions

- RTL must stay VHDL-93 compatible; only testbenches use VHDL-2008.
- Use `numeric_std`, asynchronous active-high `i_rst`, and direct `entity work.x` instantiation (components only for the vendor IP).
- Prefixes: `i_`/`o_` ports, `s_` combinational, `r_` registered, `g_` generics, `c_` constants, `t_` types, `p_` processes. Existing entity names are lowercase. Comment ports and signals with `--!`.
- FSMs separate the state register, next-state logic and outputs, as in `arbiter.vhd`.
- A new RTL file must be added to both `sim/regression.do` and `radiant/radiant.rdf`.
- Keep the `syn_preserve` attributes on the UART input synchronizer.
- The receiver lives in `reciver/blinds_receiver_UDP/` (spelled that way), which also opens in Arduino IDE. Its `light_protocol.h` and `light_protocol_checks.cpp` are manual copies of those in `dora_soba/`; edit the originals, then update the copies.
- Credentials live in `dora_soba/secrets.h`, which must stay untracked. To create it, copy `dora_soba/secrets.example.h` and fill it in; `reciver/blinds_receiver_UDP/` needs its own copy. `run_ard.bat` reads `OTA_PASSWORD` from it. Never print or commit its values.
