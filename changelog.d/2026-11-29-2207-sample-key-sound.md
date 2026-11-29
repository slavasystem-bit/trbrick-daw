## Sampler KEY, part 1: pitch shift that keeps the tempo (sound, format 18)

- `SamplerPatch::keySemi` (-12..+12, field 13 of `sampler=` as `ky:`; format 18): the SAMPLER track plays a copy of its sample
  shifted by KEY semitones that keeps its length, so a loop stays on the beat. Notes, ROOT and FINE still pitch it like a record.
  No cell on screen yet (part 2, per the approved mockup `mockups/sample_key`).
- `core/PitchShift.h`: WSOLA time-stretch (40 ms frames, 50 % Hann overlap, +-10 ms search, coarse then fine) and a band-limited
  resample back to the old length. Hits (a jump in level or in sample-to-sample change, found to the sample) are laid once, by their
  own frame at their exact time, and the frames around them are cut where the hit begins: hits stay within about 1 ms of their place
  instead of smearing over up to 25 ms. About 0.05 s for an 8 s stereo loop on the cloud runner.
- `AppState::SampleForKey`: the copies are made on `shifter`, an `AsyncLoader` thread of their own (file reads on `loader` never wait
  behind a long sample). While one is being made the sequencer keeps what it plays; KEY turned through several values makes only the
  last one (the others are cancelled); a copy no scene wants is retired and freed 3 s later, never while the engine still holds it.
  At quit `CancelShifts()` stops a copy in progress.
- `SamplerVoice::SwapSource`: a KEY version of the same sample (`SameSampleSource`: name, length, format) takes the place of the playing
  one at the same position with a 10 ms crossfade; the sequencer does not restart a LOOP for it. Idle voices let go of their sample.
- HEAR plays the KEY copy once it is ready.
- Tests: pitch within 10 cents and hits within 1.5 ms at -12 / -5 / +3 / +7 / +12, 0 = unchanged, cancel, mono; text form; the swap
  (no restart, no jump); KEY on the async path (off the lock, old version plays meanwhile, only the last value kept, back to 0). Fuzz
  turns KEY too.
