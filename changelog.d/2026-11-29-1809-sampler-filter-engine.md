## Sampler FILTER, part 1: the sound (format 15)

- The SAMPLER track gets the same filter as the synths, on every hit: CUTOFF, RESONANCE, a type (LOW 12, LOW 24, ACID, and HIGH 12,
  a high-pass that takes the lows out of a loop or a vocal), ENV AMT + F.DECAY (each hit opens the filter and it closes again; on a
  LOOP every pass opens it again) and KEYTRK (notes above ROOT open it further). Each of the four voices has its own filter and envelope.
- The default is OPEN: a sampler from before, or a new one, passes through untouched (checked sample for sample), and an OPEN filter
  costs nothing. HIGH 12 at 20 Hz is out of the sound too.
- CUTOFF and RESONANCE can now be drawn for the sampler in the AUTO tab and in the parameter rows of a brick, like on the synths.
- `SynthFilter` gets a HighPass2 mode (the high-pass output of the Pole2 state-variable filter).
- Saved as field 13 of `sampler=` (`fc:..,fr:..,ft:..,fe:..,fd:..,fk:..`, only the values that differ from the default), so a sampler
  without a filter writes exactly the line it wrote before. Project format 15 (14 is the LIVE mute groups): an older program keeps
  the file and saves a copy instead of dropping the filter.
- The FILTER tab on the screen comes in part 3; ENV + LFO for the sampler in part 2.
