## Launchkey Mini MK4, part 3: pictures on the screen while a knob turns

- While a knob turns, the Launchkey's screen shows a picture under the knob's name and value (approved mockup
  `mockups/launchkey_oled`, option C): FILTER / RESO = the filter curve with a dotted cutoff line and the resonance bump
  (the sampler's HIGH 12 drawn as a high-pass, OPEN / OFF as a flat line); ATTACK .. RELEASE = the envelope shape, the turned
  part thicker; REVERB / DELAY = a level bar. A drum's TUNE / DECAY and an FM synth's filter knobs stay text.
- New `app/LaunchkeyBitmap.h`: a 128 x 64 one-bit picture, a 5 x 7 font, the three drawings and the SysEx bitmap message
  (`F0 00 20 29 02 13 09 21 <1216 bytes> F7`, 7 pixels a byte, leftmost in bit 6) for the global temporary screen, then
  "bring up" (`04 21 7F`).
- A picture is 1.2 KB, so at most one goes out every 60 ms while a knob turns, from the screen thread's update, and the last
  value always goes out. The knob's text still shows at the start of a turn (so the value is there even if the picture is not),
  then only the picture, so the screen does not flicker. The last picture goes out once more 0.3 s after the turn (the device
  may drop one sent while it is busy: the reference asks to wait for its answer). While a picture is up, a change of the screen
  at rest is written without showing it (showing it would cancel the picture). A synth with a 24 dB or ACID filter gets the
  steeper curve, like the panel. `MidiInput::SendDaw` now takes messages up to 1280 bytes.
- Not tried with a real Launchkey. The reference prints the bitmap message's last byte as "7Fh"; the app sends F7 (the end of
  every SysEx message, also what the open-source launchkey-sdk sends).
