## LAUNCH: LOOP, and a scene launched on a bar line starts from its step 1

Part 1 of the live decks (approved mockup `/mnt/project-files/mockups/live_decks/`).

- LAUNCH in the LIVE header has a fourth choice, **LOOP**: a queued scene (and a queued chord scene) waits until the playing
  scene ends its loop. **BAR** now really means the next bar line (4 beats); before, it waited for the end of the playing
  scene's loop, which is what LOOP does now. `Sequencer::LaunchQuantumTicks()` is the one place that turns the setting into a
  grid; `TicksUntilLaunch`, `TicksUntilChordLaunch`, `LaunchQuantumBeats` and the two boundaries in `FireTick` use it.
- A scene launched with BAR or LOOP starts from its own step 1: the tick counter starts again at 0 on the boundary
  (`Sequencer::RebaseTicks`, which moves the stored absolute ticks of the chord bank and the live break with it; note-offs are
  counted as ticks left and need nothing), and the new scene's sampler LOOP restarts with it (after the scene's sound is applied,
  and only once). `SamplerVoice::LoopRestart` now fades a loop that still sounds out in 3 ms instead of cutting it, so the launch
  does not click (review of #75). Before, the scene took the place of the global
  counter, so a 4-bar scene launched after a 1-bar one could start in its bar 2, 3 or 4. NOW and BEAT keep the place in the bar.
- Selftest: BAR waits for the bar line, LOOP for the loop end, both start the new scene at step 1, BEAT keeps the place, the
  setting is clamped, and a sampler LOOP restarted on a BAR / LOOP launch makes no click (largest output step near the steady
  level; it was 12-32x before the fade). Fuzz draws all four settings.
