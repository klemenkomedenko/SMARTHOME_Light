# ESP32 firmware

| Folder | Sketch | Board |
| --- | --- | --- |
| [buttons/dora_soba](buttons) | `dora_soba.ino` | Button board of the room "dora_soba" |
| [receiver](receiver) | `receiver.ino` | Receiver next to an FPGA. The same sketch goes on every receiver |

All boards are ESP32-C3. Each sketch folder can be opened in Arduino IDE, which needs the
folder and the `.ino` file to have the same name.

## Passwords

Each sketch folder needs its own `secrets.h` with the WiFi and OTA passwords. Copy
[secrets.example.h](secrets.example.h) there, name it `secrets.h` and fill it in. Git ignores
these files. Never commit them.

When you change `OTA_PASSWORD`, a running board still expects the old one until it has been
loaded again. Load that update over USB, or over WiFi with the old password.

## Compile

Put `arduino-cli.exe` in this folder and install the `esp32:esp32` package once, as described
in [the receiver README](receiver/README.md#1-install-the-esp32-package-once-per-computer).
Then, in PowerShell from the repository root:

```
.\firmware\build_firmware.ps1 -Target sender
.\firmware\build_firmware.ps1 -Target receiver
```

This only compiles. The protocol tests run during the compile, so a build without errors also
passes them.

## Load

- Receiver: [step by step over USB or WiFi](receiver/README.md#compile-and-load-to-the-esp32).
- Button board: the [pin configurator](../tools/pin_configurator/pin_configurator.html) shows
  the commands for each room. Run them from `firmware/buttons`.
- `buttons/dora_soba/upload_ota.bat` compiles that sketch and loads it over WiFi. The IP
  address is in the file.

## Debug prints

Both sketches have one switch near the top:

```
const bool DEBUG_PRINTS = true;
```

Open the serial monitor at 115200 baud to see the prints. Set it to `false` and load the board
again to turn them off. Startup messages, connection changes, warnings and errors are always
printed.

| Sketch | Debug prints |
| --- | --- |
| Button board | Button presses, every light, blind and relay command with the receiver's MAC address and all bytes, repeats, blind setup with its travel time, light state changes |
| Receiver | Every write passed to the FPGA with its bytes and sender, every read reply, and the bytes behind a failed, expired or dropped command |

For example, the setup of blind 1 with 60 s travel time on both sides:

```
[BLINDS Blind 1 -> blind receiver 34:CD:B0:84:A6:D8] 4B 00 02 30 75 01 0D queued=OK
To FPGA: 4B 00 02 30 75 01 0D from ESP-NOW 34:CD:B0:00:00:01
```

`queued=OK` means the radio accepted the command, not that the FPGA applied it. The regular
light state polls are printed only by the receiver. A debug line that does not fit in the serial
buffer is skipped and counted (`3 debug lines skipped`), so the prints do not hold up the
commands.

The pin configurator always generates sketches with `DEBUG_PRINTS = true`.

## Add a room

1. Open the pin configurator, add a room, choose its buttons and download the sketch.
2. Create `buttons/<room>/` and save the sketch there as `<room>.ino`.
3. Copy `light_protocol.h` and `light_protocol_checks.cpp` from `buttons/dora_soba` into it, and
   add a `secrets.h`.
4. Compile with `.\firmware\build_firmware.ps1 -Target sender -Room <room>`, or use the
   commands from the configurator.

## Files that exist twice

- `light_protocol.h` and `light_protocol_checks.cpp`: the originals are in `buttons/dora_soba`,
  `receiver` has copies. Edit the originals, then copy them.
- `dora_soba.ino` is also embedded in the pin configurator. See
  [tools](../tools/README.md#keep-the-template-in-sync).
