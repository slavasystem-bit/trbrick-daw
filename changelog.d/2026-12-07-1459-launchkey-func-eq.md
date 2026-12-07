## Launchkey: FUNC = knob pages (1, 2, EQ), pad arrows = pad modes (instruments, LIVE, scenes)

- The arrows beside the knobs send nothing on a Mini (Mac test), so FUNC cycles the knob pages: 1 -> 2 -> the channel EQ
  (LOW CUT, LOW GAIN, LOW FREQ, MID GAIN, MID FREQ, Q, HIGH GAIN, HIGH FREQ via `SetChannelValue`) -> 1. FUNC lights off / green / white.
- In EQ mode the screen holds the EQ curve (`DrawEq` from `TrackEqResponseDb`), the turned band's frequency dotted; gains snap to
  0 dB, LOW CUT at the bottom is off.
- The pad arrows step the pad mode: instruments -> LIVE (pads = the LIVE panel's mute bars via `LiveSwitch`, top 7/8 = next fill /
  FILL, bottom 7/8 = next riser / RISER, screen shows mutes, fill and riser) -> scenes and chords.
- Drums and the sampler: knobs 5-8 = the sample's START, LENGTH, ATTACK, KEY (synths keep the envelope).
