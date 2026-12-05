## Own grid per track, part 2: choose it, see it, edit it

- **GRID** in the title strip of every instrument (not the chord track) and **Grid of this track** in the right-click menu of
  its name: SCENE (follow the scene), 1/16, 1/32, 1/16T, 1/8T. One undo step; refused with a word when the loop would need
  more than 64 steps.
- The sequencer row of an own-grid track shows its own steps in the page's time (`RowGeom`): every beat of the page is divided
  into 3, 4, 6 or 8 cells, so the beats line up with the other rows; painting, moving, note lengths and the playhead work on
  those cells. A small tag (e.g. 1/8T) sits before M. The DECKS view does the same.
- The piano roll, the VEL / NUDGE / SWING lanes, the step popup and the sound pictures use the track's grid (`RowPageSpec`).
  The track's SWING shows "-" on a triplet grid; STEPS counts in its own steps and says the length in bars.
- EUCLID: on an own grid the window starts with one bar of its steps (12 on 1/8T), triplet presets, ROTATE BEAT = its beat.
- RANDOM: SIMPLE / COMPLEX / RHYTHM write in the track's own steps and keep its grid (chords read at the same moment). The drum
  rhythms (BEAT, Random rhythm, drum RANDOM, STYLE, saved beats) and sample SLICES are written on the scene grid, so they put
  that track back on SCENE and say so. CHORD LAB reads and shows own-grid notes at their time.
- PERFORMER_GUIDE: "Нове: своя сітка для кожного інструмента (GRID)".
- Self-test: 6 new checks (randomizers keep the grid and the loop, drum rhythms reset it, undo).
