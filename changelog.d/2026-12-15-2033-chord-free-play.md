## Chord keys play ARP / STRUM / RHYTHM with the transport stopped (free play)

- With the transport stopped, a white key on CHORD or CHORD 2 now plays the edited scene's PLAY mode (ARP, STRUM, RHYTHM; STACK with a
  short GATE and STRUM simply hold while the key is held, GATE only shortens ARP notes and RHYTHM hits) instead of only a plain held chord. The first note sounds on the key press; the rest runs on its own clock at
  the scene's tempo and RATE for as long as the key is held, and the key up lets every voice go.
- A new key while one is held takes over at once; pressing Play ends the free chord and the loop takes over. While the loop plays,
  nothing changes (a key queues the chord into PLAY from the next beat, as before). STACK at GATE 100 stays a plain held chord.
- Engine: `Sequencer::FreeChordOn / FreeChordOff` reuse the chord lane's performer (`PerfBegin`, split out of `StartChord`); a stopped
  render with a free chord goes through `RenderFree` (own step clock, pending events fired sample-accurately, no allocation).
  Mac and Raspberry Pi share the code (MIDI keys path).
