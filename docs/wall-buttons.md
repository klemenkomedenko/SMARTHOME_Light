# Wall buttons for the blinds

[fpga/blinds/rtl/top.vhd](../fpga/blinds/rtl/top.vhd) connects each button straight to its relay, ORed with the blind's UART control.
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
supply is 3.3 V, not 5 V. `fpga/blinds/radiant/pins.pdc` also turns on the FPGA's own pull-ups.

## Behavior

- A relay is on while its button is held or while UART control moves the blind.
- Nothing stops up and down of one blind from being on together: this happens when both
  buttons are held, or a button is held against a running UART movement.
- There is no debouncing and no pause between directions: change direction only after the
  blind has stopped.
- The UART control does not see the buttons. Its position count is wrong after a blind was
  moved on the wall, so an ESP32 command may then stop early or not move the blind at all.
  A new setup (opening and closing fully) corrects it.
