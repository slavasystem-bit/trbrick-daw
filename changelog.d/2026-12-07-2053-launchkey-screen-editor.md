## Launchkey screen editor: Settings > MIDI Map... > SCREEN

- Approved mockup `mockups/launchkey_screen_editor/` (2026-12-07), first part. A new SCREEN page in Settings > MIDI Map...:
  on the left every screen the Launchkey shows (the screen at rest of each pad page, every knob slot of KNOBS 1, KNOBS 2, the
  EQ and Shift + knob 3 / 4), in the middle that screen as 128 x 64 dots (live: the selected instrument, scene and tempo), on the
  right what can be changed. While the page is open, the chosen screen is on the Launchkey too (`LaunchkeyDaw::Preview`); closing
  the window writes the usual screen at rest again.
- Screen at rest: three lines with words the program fills in ({INSTRUMENT}, {ENGINE}, {SCENE}, {SCENE NAME}, {KEY}, {BPM},
  {BAR}, {PLAY}, {FILL}, {RISER}, {MUTED}, {CHORD}); INSERT puts a word where the text cursor was. The editor starts from the
  program's own lines written the same way. Upper-case ASCII, 16 letters a line.
- Knob screens: the name on the screen, the picture (AUTO = the program's own, TEXT ONLY, BIG NUMBER, BAR), SHOW IT (ALWAYS =
  until something else, as before, or 1.5 / 3 / 5 s, then the screen at rest comes back), and which instruments (ALL, SYNTHS,
  DRUMS + SAMPLER).
- BACK TO STANDARD (one screen), RESET ALL SCREENS (two clicks). Saved on this Mac for every project:
  `Library/launchkey_screens/screens.txt` (written safely).
- Rules in `app/LaunchkeyScreens.h` (no ImGui); `LaunchkeyDaw.h` asks it in `KnobPicture`, `ShowKnob`, the rest text and the
  picture hold time. The UI is `ui_desktop/LaunchkeyScreenEditor.h`.
- Not in this part: MY DRAWING (the 128 x 64 dot editor and FROM IMAGE), screens of learned (MIDI MAP) knobs, the short notes
  (knob page, MIDI LEARN), a PRESET word.
- Tests: t8_selftest (words, 16 letters, Cyrillic, rest pages, pictures, groups, TEXT ONLY, file round trip). Not checked with a
  real Launchkey.
