# Wall buttons for the blinds

`blind_buttons.vhd` handles the two wall buttons of one blind; `top.vhd` has one per blind.
The inputs are active low: a pull-up holds the pin high and the button connects it to GND.
The headers J4 and J5 have no GND pin, so take GND from elsewhere on the board.

## Wiring on the relay board

Both pins of a header row carry the same signal.

| Blind | Down | Up |
| --- | --- | --- |
| 1 | J5 pin 1+2 (A2) | J5 pin 3+4 (B1) |
| 2 | J5 pin 5+6 (C1) | J5 pin 7+8 (D1) |
| 3 | J5 pin 9+10 (D3) | J5 pin 11+12 (E1) |
| 4 | J5 pin 13+14 (G1) | J5 pin 15+16 (H1) |
| 5 | J5 pin 17+18 (J1) | J5 pin 19+20 (K1) |
| 6 | J4 pin 1+2 (B2) | J4 pin 3+4 (C2) |
| 7 | J4 pin 5+6 (D2) | J4 pin 7+8 (E2) |
| 8 | J4 pin 9+10 (C3) | J4 pin 11+12 (F1) |
| 9 | J4 pin 13+14 (G2) | J4 pin 15+16 (H2) |

J4 pins 17+18 (J2) and 19+20 (K2) are free. Blind 1 is index 0 in the VHDL.

The board file shows one resistor from each of the 20 signals to a shared copper area, fed
through one more resistor. It has no values or net names, so check on the board that this
supply is 3.3 V, not 5 V. `pins.pdc` also turns on the FPGA's own pull-ups.

## Behavior

Same as the buttons in `dora_soba.ino`:

- Press while stopped: the blind moves. A short press keeps it moving to the end.
- Hold longer than 400 ms: the blind stops on release.
- Press either button while it moves: the blind stops.

After a restart each blind opens and closes fully (`g_SELF_SETUP`), also without an ESP32,
and ignores all commands until done. A later UART setup can change the travel time.
For up and down commands the last one wins: the blind stops, pauses 1.6 s, then reverses.

The ESP32 button sender does not know about movements started or stopped on the wall. After a
wall stop, its first press may therefore only send a stop, and its own travel timeout can
stop a movement that was started on the wall in the meantime.
