## Sound views in MASTER FX: every block shows what it does, like the LFO

- New `SoundViz.h`: small live wells drawn in the LFO preview's style (same well, same amber line, a light dot that runs in time
  while the transport plays). The shapes follow the knobs at once.
- DELAY: the note and its repeats (TIME spacing, FEEDBACK decay, LEVEL height, TONE darkens later repeats, PING-PONG left / right).
- REVERB: the tail after a hit on a square-root time axis (PRE gap, SIZE = the real RT60 curve, DAMP = the highs die sooner, LEVEL).
- DISTORTION: one wave in and out of the master saturator (the engine's own tanh drive and wet share).
- COMPRESSOR: the transfer curve (6 dB soft knee, RATIO); the dot and a red stroke come from the existing gain-reduction meter.
- TONE / POLISH: the exact response of the chain's HI-PASS, LOW, MID and HIGH filters (same biquads as MasterChain).
- OUTPUT: the last ~90 ms of the mix from the existing post-master ring, the CEILING dashed, red where the limiter presses.
- No new reads from the audio thread: the views use the knob values, the tempo, and the lock-free meters / ring the UI already reads.
  Each view is placed before its block's knobs; the knobs keep their order and only move right. Mockup: mockups/sound_viz.
