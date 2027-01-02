# Blinds FPGA

Moves 9 blinds and switches 10 on/off relays. It is controlled over UART and by wall buttons.

```
i_rx -> uart -> arbiter -+-> 9 x blinds -------OR--> o_relay_up, o_relay_down
o_tx <- uart <-          |        ^             ^
                         |       beat      wall buttons
                         +-> 10 x relay_lights ----> o_on_off
```

| Folder | Contents |
| --- | --- |
| `rtl` | VHDL: [top.vhd](rtl/top.vhd), [uart](rtl/uart), [arbiter](rtl/arbiter), [blinds](rtl/blinds), [registers](rtl/registers), [relay_lights](rtl/relay_lights), [beat](rtl/beat) |
| `sim` | Tests, and [the results so far](sim/README.md) |
| `radiant` | Radiant project `blinds.rdf`, pins, timing, clock IP settings |

Build and test commands are in [building](../../docs/building.md), the registers in
[the UART protocol](../../docs/uart-protocol.md#blinds-fpga-registers), and the button wiring in
[wall buttons](../../docs/wall-buttons.md).

## Settings in top.vhd

| Generic | Value | Meaning |
| --- | --- | --- |
| `g_CLK_FREQ` | 18 MHz | Must match the PLL |
| `g_BAUD_RATE` | 115200 | UART speed |
| `g_BEAT_FREQ` | 500 Hz | Time base, 2 ms |
| `g_N_BLINDS` | 9 | Number of blinds, 5 registers each |
| `g_N_ON_OFF` | 10 | Number of on/off relays, 1 register each |
| `g_timer` | 30000 | Shortest opening after a restart, 60 s |
| `g_dly_timer` | 250 | Motor pause after every stop, 0.5 s. A command sent during it waits. Check the motor datasheet before lowering it |
| `g_RX_TIMEOUT_MS` | 20 | Drops an unfinished UART frame |

After a restart the opening takes the travel time that the button board sends, but at least
`g_timer`. The closing takes the travel time.
