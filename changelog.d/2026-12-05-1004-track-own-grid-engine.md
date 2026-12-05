## Own grid per track, part 1: the sound and the project file

- A track can now have its own grid (1/16, 1/32, 1/16T, 1/8T) while the scene and the other tracks keep theirs: a bass in
  1/8 triplets under drums in 1/16 with swing. `Track::grid` 0 = SCENE (follow the scene, as before). The chord track always
  follows the scene. The buttons to choose it come in part 2; this part is the engine, the conversion and the file.
- The sequencer still ticks on the scene grid; at every tick `Sequencer::FireOwnGrid` fires the hits of the own-grid track that
  fall inside that tick at their exact place (the same sub-step scheduling as swing and nudge), ratchets included (also when they
  cross into the next tick). Probability and step conditions are decided once per step. The synth release is counted in scene
  ticks, so its length is accurate to half a scene step. Swing works on own 1/16 and 1/32 grids; triplet grids take none.
- A SCENE-length track on its own grid covers the time of the scene and starts again with it; an own length counts in the
  track's own steps (polymeter as before). Step conditions count the track's own loops.
- `AppState::SetTrackGrid` converts one track in time (the same rule as the scene GRID, now shared as `ConvertTrackGrid`; one
  undo step). The scene GRID converts only the tracks that follow the scene. The kept Euclid melody moves with the steps.
- A grid that cannot hold the whole loop (kMaxSteps = 64: a 4-bar 1/16 scene would need 96 steps of 1/16T, 128 of 1/32) is
  refused with a word in the status line instead of dropping notes; a SCENE-length track whose scene later grows past what it
  holds rests after its last step. Copying the sound of a track (sound parts, brick sound sync, sound undo) keeps the
  destination's grid. A tie belongs to the first step of a tick only. A pulled-ahead drum hit on an own grid waits for the line
  when the next tick is not certain (queued scene, break, fill, chain wrap), like on the scene grid. A straight own grid on a
  triplet scene takes only its own swing.
- Project format 23: `grid=` in a track, written only when the track has its own grid. Older projects open unchanged.
- Self-test: 25 new checks (timing of 1/8T, 1/16T with ratchets, 1/32, own swing on a triplet scene, own length and step
  conditions, SCENE-length restart, conversion, undo, save / load). Fuzz: a new TrackGrid operation.
