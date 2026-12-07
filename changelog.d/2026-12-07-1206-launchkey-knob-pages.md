## Launchkey: LEVEL / PAN knobs, a second knob page, the pitch strip = LIVE filter

- The person's map of 2026-12-07: knobs 3 and 4 are now LEVEL and PAN of the selected instrument (were REVERB / DELAY);
  PAN shows C / L50 / R50 like the CHANNEL row and snaps to the middle like the panel.
- The arrows beside the knobs (Ardour's EncUp 33h / EncDown 44h) switch to a second knob page: REVERB, DELAY, WIDTH,
  SPREAD, DRIVE, CHORUS, PAN RATE, PAN DEPTH (the channel's sends, stereo, insert drive / chorus and autopan, the same values
  as the mixer; also on the drums). The page shows for a moment on the screen and in the info line. All channel knobs draw a
  level bar picture.
- The pitch strip (pitch bend on the keys port) moves the LIVE filter (the XY pad's HPF / LPF): the middle = off, down =
  low-pass, up = high-pass, with a small dead zone. CoreMIDI's thread only stores the latest value in an atomic; the screen
  thread applies it.
- Two comments of #102 put back beside their own lines (review nit).
