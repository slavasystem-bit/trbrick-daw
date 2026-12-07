## Launchkey: knob-page arrows via the device's knob mode, unknown buttons in the status line

- Mac test: the arrows beside the knobs did nothing (CC 33h / 44h come from Ardour's code, not from a Mini).
- If the device's own arrows switch its knob mode, it reports the new mode on CC 1Eh: the app puts the knobs back
  into Plugin mode and switches its own knob page.
- Any DAW-port CC or note the app does not know is written in the status line for 8 s ("LAUNCHKEY: UNKNOWN CC 2A
  (CH 16, VALUE 127)"), so the real numbers can be read off the screen.
