## Sampler ENV + LFO, part 2: the sound (format 17)

- The SAMPLER track gets an ENV like a synth: ATTACK (now up to 2 s), DECAY, SUSTAIN and RELEASE. The step's length is the held key:
  the hit stays at SUSTAIN while the step lasts (each ratchet hit until the end of the step's length), then RELEASE fades it out.
  RELEASE at the top is END: the step's length is not used and the sample plays to its end, which with SUSTAIN 100 % (the default)
  is exactly the sampler from before (checked sample for sample). A LOOP keeps playing and is not shaped by the ENV.
- And an LFO like the synths': TARGET (OFF / CUTOFF / PITCH / VOLUME), RATE 0.05-20 Hz, DEPTH, SHAPE (sine, triangle, saw, square).
  CUTOFF and VOLUME move LOOPs too (PITCH does not: a LOOP must stay on the beat). CUTOFF swings +-3 octaves at full depth (it can also close an OPEN filter), PITCH +-1 octave.
- Saved in field 13 of `sampler=` with the filter (`ed`, `es`, `er`, `lt`, `lr`, `ld`, `ls`, only values that differ from the
  default). Project format 17 (16 is #68): an older program keeps the file and saves a copy.
- The ENV + LFO tab on the screen comes in part 3.
