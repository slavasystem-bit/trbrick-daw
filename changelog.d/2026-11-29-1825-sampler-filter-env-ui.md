## Sampler FILTER and ENV + LFO, part 3: the tabs

- The SAMPLER block has the tabs of a synth: VOICE / FILTER / ENV + LFO / CHANNEL / AUTO (per the approved mockup
  `mockups/sampler_filter`). The sampler keeps its own tab index (`samplerTab_`), so a drum's tab no longer follows it.
- FILTER: CUTOFF (20 Hz - OPEN, even per octave), RESO, TYPE (LOW 12 / LOW 24 / ACID / HIGH 12), KEYTRK; ON EVERY HIT: ENV AMT,
  F.DECAY; and a picture of the response. Switching TYPE keeps an OPEN low-pass open (an OFF high-pass) and back, so a type change
  alone never silences the sample.
- ENV + LFO: the synths' envelope and LFO pictures, ATTACK (moved from VOICE, now up to 2 s), DECAY, SUSTAIN, RELEASE (top = END),
  TARGET, RATE (0.05-20 Hz), DEPTH, SHAPE. On a LOOP DECAY / SUSTAIN / RELEASE are dimmed (ATTACK still fades a loop in; the LFO moves only its CUTOFF and VOLUME).
- Every cell works like the others: hover + Up / Down, Shift finer, Option+click = the default, one undo step, words in the info line.
- PERFORMER_GUIDE: "Нове: у Sampler є FILTER і ENV + LFO, як у Bass".
