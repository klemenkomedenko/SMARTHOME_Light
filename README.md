# SMARTHOME_Light

Lights, blinds and on/off relays for a house, controlled by wall buttons. ESP32-C3 boards
read the buttons and send commands by radio. Two FPGA designs drive the outputs: one dims
64 light channels, the other moves 9 blinds and switches 10 relays.

```
Button board (ESP32-C3) --ESP-NOW--> Receiver (ESP32-C3) --UART--> Lights FPGA -> 64 PWM outputs
one per room                         one per FPGA        --UART--> Blinds FPGA -> 9 blinds, 10 relays
Python scripts on a PC --Wi-Fi, UDP--^                                 ^
                                                                       +-- wall buttons, wired directly
```

## Folders

| Folder | Contents |
| --- | --- |
| [fpga/lights](fpga/lights) | Lights FPGA: VHDL (`rtl`), tests (`sim`), Lattice Radiant project (`radiant/lights.rdf`) |
| [fpga/blinds](fpga/blinds) | Blinds and relay FPGA, same layout (`radiant/blinds.rdf`) |
| [fpga/open-logic](fpga) | Open Logic VHDL library, a git submodule. Neither design uses it yet |
| [firmware/buttons](firmware/buttons) | Button board sketches, one folder per room |
| [firmware/receiver](firmware/receiver) | Receiver sketch, which passes commands to an FPGA |
| [hardware/boards](hardware/boards) | KiCad files of the FPGA board, the carry board and the relay board |
| [hardware/pin_maps](hardware/pin_maps) | Which FPGA pin drives which output, as tables and drawings |
| [tools/pin_configurator](tools/pin_configurator) | Web page that generates the sketch for a room |
| [tools/udp_lights](tools/udp_lights) | Python scripts that switch lights from a PC |
| [docs](docs) | Documentation of the whole system |

## Documentation

- [How the system works](docs/architecture.md)
- [Build, test and load everything](docs/building.md)
- [UART protocol and register maps](docs/uart-protocol.md)
- [Boards, pins and wiring](docs/hardware.md)
- [Wall buttons for the blinds](docs/wall-buttons.md)

Details of the individual parts are in the README of each folder.

## Where to start

- **Change what a button does:** open
  [pin_configurator.html](tools/pin_configurator/pin_configurator.html) in a browser.
- **Load an ESP32:** see [the firmware guide](firmware/README.md).
- **Build an FPGA:** open its `.rdf` file in Radiant, see [building](docs/building.md#fpga).

WiFi and OTA passwords belong in `secrets.h` files, which git ignores. Never commit them.
