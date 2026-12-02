## Step conditions: a step can play on chosen loops only (ALL BUT 4:4, ONLY 2:2, FIRST, FILL ...)

- Right-click a step: a new CONDITION block under PROBABILITY. ALWAYS (default), ONLY / ALL BUT loop A of every B
  (B = 2, 3, 4 or 8), FIRST / NOT FIRST, FILL / NOT FILL. The condition is checked before the probability roll.
- A loop is one pass of the track's own length, counted from PLAY or the scene's launch (LAUNCH NOW / BEAT keep the bar
  position and count from the launch); in song mode the repeats of the brick count; the chord bank counts from its own launch.
- FILL / NOT FILL follow the scene's fill and the LIVE sample fill. Such steps are not pulled ahead by a negative nudge
  (whether a fill sounds on the next tick is not known yet); other conditions keep working on pulled-ahead hits.
- A step that sits a loop out ties nothing (TIE / full-length notes release as usual).
- The grid prints a short mark (4:4, !4:4, 1ST, !1ST, FILL, !FIL; a corner triangle where it does not fit), dims a step that is
  silent on the loop playing now, and the info line says the condition in words with the current loop. Also in the piano roll.
- Saved in the project as three optional fields at the end of the step line (format 22; steps without a condition are written
  exactly as before), in saved beats (three optional fields in `detail=`), kept by undo, copy / paste and EUCLID KEEP.
- New selftest block (hit times over 8 bars, song mode, own track length, pulled-ahead hits, save / load) and a fuzz op.
