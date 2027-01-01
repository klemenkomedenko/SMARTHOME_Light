# Lights FPGA

Dims 64 light channels with 12-bit PWM, controlled over UART.

```
i_rx -> uart -> arbiter -> reg -> 64 x pwm -> o_pwm
o_tx <- uart <-                      ^
                            beat ----+
```

| Folder | Contents |
| --- | --- |
| `rtl` | VHDL: [top.vhd](rtl/top.vhd), [uart](rtl/uart), [arbiter](rtl/arbiter), [registers](rtl/registers), [pwm](rtl/pwm), [beat](rtl/beat) |
| `sim` | Tests |
| `radiant` | Radiant project `lights.rdf`, pins, clock IP settings |

Build and test commands are in [building](../../docs/building.md), the registers in
[the UART protocol](../../docs/uart-protocol.md#lights-fpga-registers).

## Settings in top.vhd

| Generic | Value | Meaning |
| --- | --- | --- |
| `g_CLK_FREQ` | 22.5 MHz | Must match the PLL. To change it, regenerate the PLL IP and update the assertion in `top.vhd` |
| `g_BAUD_RATE` | 115200 | UART speed |
| `g_BEAT_FREQ` | 5.625 MHz | PWM step rate. PWM frequency = this / 4096 = 1373 Hz |
| `g_DIM_STEP` | 41 | Brightness steps per dim command |
| `g_RAMP_PERIODS` | 3 | PWM periods per single step while the light follows a command |

`g_DIM_STEP` and `g_RAMP_PERIODS` belong to the 100 ms between dim commands (`DIM_STEP_MS` in
the button board sketch). Change them together.

## Tests

| File in `sim` | Checks |
| --- | --- |
| `rtl_regression_tb.vhd` | UART, registers, PWM and beat, for three clock and baud settings |
| `top_pwm_rate_tb.vhd` | PWM frequency and one dim command on the pins of `top` |
| `pwm_ramp_tb.vhd` | Smooth dimming, and the full range in 100 commands |
| `top_tb.v`, `uart_tb.vhd` | Waveforms to look at in Questa, no pass or fail |

`run.do` starts the first three in Questa. `clk_stubs.vhd` replaces the clock IP in tests; do
not add it to the Radiant project.
