## Sound views, part 2: a FILTER curve in the synths and a dot on ENVELOPE

- Synth FILTER tab (Bass, Synth 2, Synth 3, Chord): a 150 px well before the knobs with the filter response (12 / 24 dB, ACID as
  24, resonance peak), the same picture the sampler has. Grey = where the knobs stand; the track-coloured curve and the dot = where
  the filter is now, from the newest note of the track (ENV AMT up to five times CUTOFF, closing over F.DECAY, as in the engine).
- ENVELOPE (synths and sampler): a dot runs each note through ATTACK, DECAY, SUSTAIN while the step holds, and RELEASE.
  The sampler's filter curve gets the same live curve and dot (not on a LOOP).
- The note clock (`viz::LastNote`) reads the track's own steps and the scene position the UI already reads (`SceneProgress`);
  the dots move only while the edited scene plays on LIVE, and rest in song mode (also in MASTER FX now).
- MASTER FX OUTPUT (review of #88): the ring holds (L+R)/2, so the red "limiter presses" marks start lower and the hint says so.
