## A chord held on the keys follows a turned knob at once

- Mac test with the Launchkey (2026-12-07): turning a knob (FILTER, …) while a chord played on the keys held changed the
  sound only from the next chord. Chords from the keys play on the engine's audition voice, which copied the chord track's
  sound only at the start of the chord. The audio thread now gives the held audition chord the chord track's current sound
  at the start of each block (`AudioEngine::Render`; `SynthPatch` is plain data, the compare and the copy allocate nothing).
  Synths and the sampler already followed a knob at once.
