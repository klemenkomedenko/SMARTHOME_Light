# beat

Divides the clock into one-clock pulses, the time base of the blinds.

Source: [beat.vhd](beat.vhd)

## Generics

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `g_CLK_FREQ` | integer | 30000000 | Clock frequency in Hz |
| `g_BEAT_FREQ` | integer | 1000 | Pulse rate in Hz |

## Ports

| Name | Direction | Type | Description |
| --- | --- | --- | --- |
| `i_clk` | in | std_logic | Clock |
| `i_rst` | in | std_logic | Asynchronous reset, active high |
| `o_beat` | out | std_logic | One-clock pulse at the beat rate |

`top` uses 500 Hz, so one beat is 2 ms.
