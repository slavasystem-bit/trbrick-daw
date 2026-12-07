## MIDI LEARN part 2: Launchkey pads press the program's buttons

- Approved mockup `mockups/midi_learn/`, second part: in **MIDI MAP** mode (Cmd+M) the program's buttons are tinted blue too:
  PLAY, REC, scene pads, chord slots, GO, M / S, DROP, MUTE ALL, the LIVE group buttons, FILL, RISER, STUTTER and every other
  toggle button. Click one (it turns amber), press a Launchkey pad, and that pad now presses it, on the pad page it was learned
  on (instruments, LIVE, scenes: tags P3, P3/L, P3/S). A pad you did not learn keeps its own job.
- One hook: `ToggleButton` (`LiveWidgets.h`) and the scene / chord pads call `midilearn::Button`; a pad press is queued in
  `app/MidiMap.h` and the button acts as if clicked when it is drawn (greyed-out buttons ignore it; one not on the screen brings
  up its tab first). Tabs (the ToggleTab look) are never learned, so they still switch in MIDI MAP mode. Buttons whose words
  change (PLAY / STOP, FILL / QUEUED, GO) keep one ImGui id (`###PLAY`, `###FILL`, ...), so the learned pad stays on them.
- A knob armed + a pad pressed (or a button armed + a knob turned) learns nothing and says what to use instead.
- The Launchkey screen names what a learned pad pressed (P8/L + its screen name).
- **Settings > MIDI Map...**: new pages PADS: INSTRUMENTS / LIVE / SCENES (16 rows each, the Launchkey's own job of every pad,
  learned ones in blue, screen name, X, RESET ALL covers pads too). `Library/midi_map.txt` gains `pad` lines (older files open).
- Delete in MIDI MAP mode forgets the waiting button's pad.
- Tests: t8_selftest (pad tags, learning, wrong kind, one pad per button, file round trip, hooks), t8_fuzz --seeds 30.
  Not checked with a real Launchkey.
