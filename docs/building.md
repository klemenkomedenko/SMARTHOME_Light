# Build, test and load everything

Run the commands from the repository root unless a step names another folder.

## After cloning

1. Create the `secrets.h` files, see [firmware](../firmware/README.md#passwords).
2. Put `arduino-cli.exe` in `firmware/`.
3. Generate the clock IP in Radiant, see below.

None of these files are in git.

## FPGA

| | Lights | Blinds |
| --- | --- | --- |
| Project | `fpga/lights/radiant/lights.rdf` | `fpga/blinds/radiant/blinds.rdf` |
| Pins | `fpga/lights/radiant/pins.pdc` | `fpga/blinds/radiant/pins.pdc` |
| Clock that the PLL must produce | 22.5 MHz | 18 MHz |
| Bitstream | `impl_1/lights_impl_1.bit` | `impl_1/blinds_impl_1.bit` |

1. Open the `.rdf` file in Lattice Radiant.
2. On a fresh clone, generate `clk_osc` and `clk_pll` from their `.ipx` files first. The
   generated Verilog is not in git.
3. Run the `impl_1` flow.
4. Load the bitstream with the Radiant Programmer. `source/impl_1.xcf` holds the settings.

`lights.rva` in the lights project is the Reveal Analyzer setup. It is not in git, so Radiant
may report it as missing on a fresh clone. The build does not need it.

`radiant/.gitignore` ignores everything by default. A new file that you maintain by hand needs
its own `!` line there.

## FPGA tests with Questa

Lights, about 25 s. Exit code 0 means passed:

```
vsim -c -do fpga/lights/sim/run.do
```

Blinds, in PowerShell:

```
.\fpga\blinds\sim\run_regression.ps1
```

Its `SimulatorBin` parameter selects the Questa folder. The Questa license allows one session
at a time.

## FPGA tests with GHDL

GHDL is free and runs the same tests. In a Linux shell, lights:

```
mkdir -p /tmp/ghdl_lights
cd fpga/lights
ghdl -a --std=08 --workdir=/tmp/ghdl_lights rtl/uart/uart.vhd rtl/pwm/pwm.vhd rtl/beat/beat.vhd rtl/registers/reg.vhd rtl/arbiter/arbiter.vhd sim/clk_stubs.vhd rtl/top.vhd sim/rtl_regression_tb.vhd sim/top_pwm_rate_tb.vhd sim/pwm_ramp_tb.vhd
ghdl -r --std=08 --workdir=/tmp/ghdl_lights rtl_regression_tb -gg_CLK_FREQ=22500000 -gg_BAUD_RATE=115200
ghdl -r --std=08 --workdir=/tmp/ghdl_lights rtl_regression_tb -gg_CLK_FREQ=100000000 -gg_BAUD_RATE=1000000
ghdl -r --std=08 --workdir=/tmp/ghdl_lights rtl_regression_tb -gg_CLK_FREQ=30000000 -gg_BAUD_RATE=1000000
ghdl -r --std=08 --workdir=/tmp/ghdl_lights top_pwm_rate_tb
ghdl -r --std=08 --workdir=/tmp/ghdl_lights pwm_ramp_tb
ghdl -r --std=08 --workdir=/tmp/ghdl_lights pwm_ramp_tb -gg_FULL_RANGE=true
```

Blinds, again from the repository root:

```
mkdir -p /tmp/ghdl_blinds
cd fpga/blinds
ghdl -a --std=08 --workdir=/tmp/ghdl_blinds rtl/registers/reg.vhd rtl/blinds/blinds.vhd rtl/beat/beat.vhd rtl/relay_lights/relay_lights.vhd rtl/uart/uart.vhd rtl/arbiter/arbiter.vhd rtl/top.vhd sim/rtl_units_tb.vhd sim/uart_regression_tb.vhd sim/top_regression_tb.vhd sim/wall_buttons_tb.vhd
for t in beat_regression_tb arbiter_regression_tb blinds_regression_tb uart_regression_tb top_regression_tb wall_buttons_tb; do ghdl -r --std=08 --workdir=/tmp/ghdl_blinds $t || break; done
```

Use a separate work folder for each design, because their block names are the same.

## Firmware

Building and loading the ESP32 boards is described in [firmware](../firmware/README.md).

To check only the protocol files, without the ESP32 tools:

```
g++ -std=gnu++17 -fsyntax-only firmware/buttons/dora_soba/light_protocol_checks.cpp
g++ -std=gnu++17 -fsyntax-only firmware/receiver/bridge_protocol_checks.cpp
```

## What the tests do not cover

They do not test the real oscillator and PLL, timing after place and route, the radio, or any
motor or lamp. Check the Radiant timing report after each build, and try blinds with someone
next to them.
