## Raspberry Pi: the Launchkey hears TR-Brick (DAW mode, pads, screen)

- On Linux the program now subscribes its output port to the Launchkey's DAW port. A USB MIDI device's
  sequencer port opens its output only while someone is subscribed to it, so before this every message to
  the Launchkey (DAW mode, pad lights, the screen) was dropped without an error: only the keys worked.
