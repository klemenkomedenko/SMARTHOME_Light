# beat

Divides the clock into one-clock pulses. All 64 `pwm` channels step on the same beat.

Source: [beat.vhd](beat.vhd)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_CLK_FREQ` | positive | 30000000 | Clock frequency in Hz |
| `g_BEAT_FREQ` | positive | 1000 | Pulse rate in Hz |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `o_beat` | out | std_logic | One-clock pulse at the beat rate |

The divider is `g_CLK_FREQ / g_BEAT_FREQ`, rounded down. `top` uses 22.5 MHz / 5.625 MHz = 4.
