## LIVE decks: TEMPO JUMP / KEEP for the next scene

Part 3 of the live decks (approved mockup `/mnt/project-files/mockups/live_decks/`). Project format 19.

- Every scene has `Pattern::launchTempo` (saved as `launchTempo=` only when it is KEEP): **JUMP** (default, as before) = a launched
  scene plays its own bpm from its first beat; **KEEP** = it plays on at the tempo that plays, its own `bpm` is not changed.
- `Sequencer::PlayBpm()` is the tempo that plays: the playing scene's bpm, or the tempo a KEEP launch carried over
  (`bpmOverride_`, set in `ApplyScene` on the audio thread or under the lock; cleared by Stop, Play and song mode). Step length,
  the 16th for stutter, the delay time, the sampler loops / slices, fills and risers all read it.
- Deck B shows `TEMPO 72 > 96` with **JUMP | KEEP 72** (`AppState::SetLaunchTempo`, one undo step; grey when both tempos are the
  same). While a scene plays at a kept tempo the header shows `PLAYS 72` next to BPM; changing BPM by hand ends the keep.
- Selftest: KEEP carries the tempo (steps at the kept length, the scene's bpm untouched), KEEP after KEEP, JUMP, a start from stop
  takes the own tempo, the file keeps it, undo.
