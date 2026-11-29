## LIVE: fills and risers from your own samples

- FILL has a BEAT / SMPL switch. BEAT plays a generated one-bar drum break as before; SMPL plays one of your own fill
  samples (MY FILLS, a list saved with the project) from the next bar line, at its own speed, for 1/2 BEAT, 1 BEAT,
  2 BEATS, 1 BAR or 2 BARS (cut there with a short fade); the drums are silent meanwhile. It goes through the same
  window as a SAMPLE fill of the scene and wins over it; one live fill at a time (a drum break queued after it takes
  its place, and the other way round). Second click while queued = cancel.
- < > beside the FILL and RISER names step to the previous / next sound in one click (FILL: through the breaks with
  RANDOM, or through MY FILLS; RISER: RANDOM, the built-in sounds, then the project's own transitions).
- The lists end with "+ ADD A SAMPLE...": the SAMPLES browser for this project, MY LIBRARY and FROM FINDER.... A fill file
  from outside is copied into samples/; a riser becomes one of the project's own transitions (samples/transitions),
  its peak landing on the DROP bar like the built-in ones. Right-click a fill in the list = take it out (the file stays).
- The RISER list now shows the project's own transitions under MINE (THIS PROJECT).
- MOVE UNUSED TO TRASH keeps the files of MY FILLS; THIS PROJECT marks them LIVE FILL.
- Saved with the project: `liveFillN=` in `[project]` (format 16; an older program keeps the file and saves a copy).
- Review of #66: a LIVE group name is written without spaces at its ends (the reader trims them anyway).
- A live fill keeps counting through a brick boundary in song mode; opening another project drops a queued one; a
  direct choice (list, < >, a file of this project) wins over a library copy still being made (review of #68).
