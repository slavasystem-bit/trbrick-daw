## One sound block for all 12 instruments

- **The same tabs in the same order** on drums, the sampler, the synths and the chords, on the Mac and in the touch layout: VOICE, FX,
  OSC / LFO (SAMPLE on drums, SAMPLE / LFO where a sample is the source), ENV, EQ, AUTO, and CHORDS on the chord tracks. The chosen
  tab stays when another instrument is selected. Design: `src/ui_desktop/SoundBlock.h`.
- **Knobs stand in fours**, marked circle, square, triangle, diamond; the first four of a tab are the ones turned most, in the order of
  the performer's Launchkey layout. The four the Launchkey turns now has a frame in the colour of the tab.
- **One picture per tab**: filter, effects, wave + LFO, envelope, EQ, sample, and how the four FM operators are wired.
- **Moved:** FILTER -> VOICE; LFO -> OSC / LFO; DETUNE, SUB, GLIDE -> ENV; CHANNEL -> FX and EQ; drum START / LENGTH and the kick synth ->
  SAMPLE; drum DECAY / ATTACK -> ENV; FM operators -> VOICE. Nothing was removed. Captions: PATCH V (the patch's own volume), OSC DRV (its
  own drive), FLT DEC.
- **CHORDS has the PLAY values** of CHORD LAB as knobs: MODE, RATE, GATE, OCTAVES, ORDER, SMOOTH, STEPS, ROTATE.
- **Touch layout:** OUTPUT is one row of large knobs, so the tabs get more height.
- **Fixed on the 7-inch screen:** in CHORDS > PLAY / SOUND the STEPS cells lay over the preset row, so ALL KNOBS... and the preset of the
  chords could not be pressed. The rows now stand closer.
- The Launchkey and MIDI LEARN open the new tabs; knobs learned before still find theirs. FIND HITS and LAY OUT are
  buttons now, so a pad can be learned for them too. No change in the sound or the project format.
- The UI test opens every tab of every instrument with every engine in both layouts and in CHORD LAB, and checks that each cell is on
  the tab where MIDI LEARN looks for it.
