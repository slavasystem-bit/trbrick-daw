## Step conditions: review fixes (FILL steps under a LIVE sample fill, song-mode loop counting)

- The grid now dims FILL / NOT FILL steps by the same fill state the sequencer plays them by, so during a LIVE sample fill a
  FILL step is drawn lit (it sounds) and a NOT FILL step dimmed.
- Song mode counts the passes of the playing brick itself: a LOOP of a brick with one repeat now moves on from loop 1, and a
  track whose length does not divide the brick no longer gets the same loop number twice at a repeat boundary.
- Info line: FIRST / NOT FIRST say "after PLAY or a launch" (on the chord track with the bank the chord scene's launch), FILL
  says that BREAK / DROP / SAMPLE fills silence the drum steps anyway. Performer guide updated.
