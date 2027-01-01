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
