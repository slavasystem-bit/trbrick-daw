## LIVE decks: TEMPO RAMP glides into the next scene

Part 4 of the live decks (approved mockup `/mnt/project-files/mockups/live_decks/`). Project format 20.

- `Pattern::kLaunchTempoRamp`: deck B's TEMPO row is now **JUMP | RAMP | KEEP**. With RAMP, while a launch waits for its
  boundary, `Sequencer::UpdateTempoRamp` (audio thread, once per tick) glides `bpmOverride_` from the tempo that plays to the next
  scene's bpm; the scene then lands on its own tempo. The glide lasts the launch wait (BAR = to the bar line, LOOP = to the end of
  A's loop), not a fixed 4 bars as drawn in the mockup.
- Known limit: sample loops fit the tempo by playback speed (`FitRate`), so during a glide their pitch bends with the tempo
  (120 -> 90 is about 5 semitones down). The mockup said "without a pitch change"; that needs real-time time-stretch (not here).
  The RAMP hint, the info line and the guide say so.
- Switching the LAUNCH grid, or A's loop length changing, while it glides restarts the glide from the tempo that plays (no jump).
  A back-timed riser counts the remaining steps at the tempo each will have, so it peaks on the bar line during a glide.
  Launching the playing scene again with LAUNCH: NOW while it glides puts the tempo from before the glide back.
- A cancelled launch (or Stop, Play, song mode) puts the tempo back to what it was before the glide.
- `launchTempo=2` is saved per scene; older builds clamp unknown values.
- Selftest: the glide (120 -> 90 over the wait), landing at the scene's own tempo, cancel restores, a grid switch mid-glide does not jump, a NOW relaunch mid-glide restores, KEEP and RAMP saved per scene.
  Fuzz now also draws the launch tempo mode.
