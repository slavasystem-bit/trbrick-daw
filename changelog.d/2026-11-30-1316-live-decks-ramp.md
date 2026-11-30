## LIVE decks: TEMPO RAMP glides into the next scene

Part 4 of the live decks (approved mockup `/mnt/project-files/mockups/live_decks/`). Project format 20.

- `Pattern::kLaunchTempoRamp`: deck B's TEMPO row is now **JUMP | RAMP | KEEP**. With RAMP, while a launch waits for its
  boundary, `Sequencer::UpdateTempoRamp` (audio thread, once per tick) glides `bpmOverride_` from the tempo that plays to the next
  scene's bpm; the scene then lands on its own tempo. The glide lasts the launch wait (BAR = to the bar line, LOOP = to the end of
  A's loop), not a fixed 4 bars as drawn in the mockup.
- A cancelled launch (or Stop, Play, song mode) puts the tempo back to what it was before the glide.
- `launchTempo=2` is saved per scene; older builds clamp unknown values.
- Selftest: the glide (120 -> 90 over the wait), landing at the scene's own tempo, cancel restores, KEEP and RAMP saved per scene.
  Fuzz now also draws the launch tempo mode.
