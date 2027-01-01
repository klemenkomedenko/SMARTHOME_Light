# UART protocol and register maps

115200 baud, 8 data bits, no parity, 1 stop bit. All values are raw bytes, written here in
hexadecimal. The same frames are used over ESP-NOW and UDP.

| Operation | Send | Reply |
| --- | --- | --- |
| Write | `4B address length-1 data... 0D` | none |
| Read | `B4 address length-1` | `87 data... 6D` |

- One frame carries 1 to 256 data bytes (`00` to `FF` in the length byte). The address
  increases by one per byte.
- Data can contain the bytes `87`, `6D` or `0D`. Count bytes; never search for the end marker.
- Wait for the whole reply before sending the next command. The FPGA has no command queue.
- Writes take effect byte by byte. There is no checksum and no confirmation.

Example: `4B 00 01 00 08 0D` sets the initial duty of the lights to 2048 (50 %), low byte
first. `B4 00 01` then returns `87 00 08 6D`.

| Difference | Lights | Blinds |
| --- | --- | --- |
| An unfinished frame is dropped after | 100 ms without a byte | 20 ms without a byte |
| Closing byte of a write | Waits for `0D`, discards others | Takes any byte |

Over the radio a frame can have at most 250 bytes. See
[the receiver README](../firmware/receiver/README.md#commands-and-replies) for its limits and
timeouts.

## Lights FPGA registers

Each group of 8 bytes holds 64 channels. The lowest byte holds channels 0 to 7, and bit 0 is
the lowest channel.

| Address | Meaning |
| --- | --- |
| `00`-`01` | Initial duty, 0 to 4095, low byte first. Loaded while a channel is off |
| `02`-`09` | Enable mask: which channels the next enable write may change |
| `0A`-`11` | Enable state, 1 = on |
| `12`-`19` | Increment mask |
| `1A`-`21` | Increment: 1 = one step brighter |
| `22`-`29` | Decrement mask |
| `2A`-`31` | Decrement: 1 = one step darker |
| `32`-`FF` | Unused, reads as 0 |

- Set the initial duty before switching a channel on. It is one value for all channels.
- The current brightness of a channel cannot be read.
- Do not repeat a dim command when it may have arrived: each one is another step.

Mask and value are usually sent in one frame, for example `4B 02 0F mask[8] value[8] 0D`.

## Blinds FPGA registers

Blind 1 starts at `00`, blind 2 at `05`, and so on up to blind 9 at `28`.

| Address | Meaning |
| --- | --- |
| base + 0, + 1 | Travel limit in steps of 2 ms, low byte first. 60 s = 30000 = `30 75` |
| base + 2 | Setup: 1 = the blind may move. Changing it from 0 to 1 starts the full opening and closing |
| base + 3 | Up: 1 = open, 0 = stop |
| base + 4 | Down: 1 = close, 0 = stop |

The FPGA clears up or down when the blind reaches the end.

| Address | Meaning |
| --- | --- |
| `2D`-`36` | Relays 1 to 10. Writing 1 toggles the relay, 0 does nothing. Reads return the state |
| `37`-`FF` | Unused, reads as 0 |

## When the protocol or a register changes

Update all of these together:

- `arbiter.vhd` and `reg.vhd` of the FPGA, and its tests in `sim`
- `light_protocol.h` in `firmware/buttons/dora_soba` and its copy in `firmware/receiver`
- `bridge_protocol.h` in `firmware/receiver`
- the `*_protocol_checks.cpp` files next to them
- the scripts in `tools/udp_lights`
- this page
