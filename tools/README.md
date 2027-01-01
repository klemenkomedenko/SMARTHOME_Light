# Tools

## Pin configurator

Open [pin_configurator/pin_configurator.html](pin_configurator/pin_configurator.html) in a
browser. Choose what each of the 12 inputs of a button board does, then download the sketch.
Each room has its own tab.

The browser stores your settings. They stay until you press "Reset to original". Chrome and
Edge normally keep them when the file moves to another folder; Firefox may start empty. Use the
same browser as before, and keep the downloaded sketches as a backup.

### Keep the template in sync

The page contains a copy of `firmware/buttons/dora_soba/dora_soba.ino` in the variable
`TEMPLATE`, with `@@MARKERS@@` where the settings go. When that sketch changes, change the copy
too. To check: with the original settings, the page must generate exactly the repository's
`dora_soba.ino`.

## Python scripts

They send light commands over WiFi to a receiver, UDP port 5000. They need only Python 3.

```
python tools/udp_lights/lights_on_off.py on --ip <receiver address>
python tools/udp_lights/lights_walk.py walk --ip <receiver address>
```

- `lights_on_off.py` switches one fixed set of channels, and can send any frame with `--hex`.
- `lights_walk.py` also lights the 64 channels one after another, to find which lamp is on
  which channel.

Set the initial duty first, otherwise the channels are on with brightness 0. Writes get no
reply, so "No reply within 1 s" is normal. The `--tcp` option does not work with the receiver.
