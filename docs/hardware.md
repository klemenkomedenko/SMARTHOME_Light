# Boards, pins and wiring

## Boards

| File in `hardware/boards` | Board |
| --- | --- |
| `onboard.kicad_pcb` | FPGA board. It plugs into either of the other two |
| `carryboard.kicad_pcb` | Carry board for the lights: 65 transistor outputs |
| `reconstructed_relay.kicad_pcb` | Relay board for the blinds: 28 relays |

The files contain copper without net names, and the ground and power planes are missing. The
pin maps were traced from the copper and have **not been measured on a real board**.

## Pin maps

| Board | Table | Drawing | Used by |
| --- | --- | --- | --- |
| Carry board | [carry_board_pins.csv](../hardware/pin_maps/carry_board_pins.csv) | [PNG](../hardware/pin_maps/carry_board_pins.png) | [lights pins.pdc](../fpga/lights/radiant/pins.pdc) |
| Relay board | [relay_board_pins.csv](../hardware/pin_maps/relay_board_pins.csv) | [PNG](../hardware/pin_maps/relay_board_pins.png) | [blinds pins.pdc](../fpga/blinds/radiant/pins.pdc) |

[fpga_pin_drawings.pdf](../hardware/pin_maps/fpga_pin_drawings.pdf) has both drawings for
printing. The carry board drawing still calls the lights pin file `radiant/input.pdc`; it is
now `fpga/lights/radiant/pins.pdc`.

- PWM channels 0 to 63 run anticlockwise around the carry board, seen from the top: headers
  J1, J6, J2, J14, J12, J15, J16, each from its highest pin to pin 1. J16 pin 5 is free.
- On/off relays 1 to 10 run anticlockwise around the relay board: K10, K9, K14, K13, and K28
  down to K23.
- The pin configurator and the drawings count blinds and relays from 1. The VHDL counts from 0.

When a pin moves, change the `.pdc` file, the table and the drawing together.

## UART between ESP32 and FPGA

The receiver sends on GPIO8 and receives on GPIO10.

| Signal | ESP32 | Lights FPGA | Blinds FPGA |
| --- | --- | --- | --- |
| ESP32 to FPGA (`i_rx`) | GPIO8 | H16, carry board J4 pin 2 | G16 |
| FPGA to ESP32 (`o_tx`) | GPIO10 | E16, carry board J4 pin 3 | J16 |
| Ground | GND | GND | GND |

GPIO8 and GPIO10 have no track to the FPGA, so these need wires. On the relay board G16 and
J16 have no track either; connect them at the FPGA board. If an ESP32 is soldered on the
board, its GPIO20 and GPIO21 share H16 and E16.

## Wall buttons

Headers J4 and J5 of the relay board are inputs for blind buttons. The wiring table and the
limits are in [wall buttons](wall-buttons.md).

## Check before connecting power

- The supply of the pull-up resistors on J4 and J5 must be 3.3 V, not 5 V. The board file does
  not show which it is.
- On the carry board file, the track of FPGA pin J16 touches pad 5 of header J1. Measure
  whether the two are shorted.
