## Launchkey screen editor part 2: MY DRAWING

- Approved mockup `mockups/launchkey_screen_editor/`, second part: a knob's picture can be **MY DRAWING**, the person's own
  128 x 64 dots, drawn right on the screen in Settings > MIDI Map... > SCREEN: PENCIL, ERASER, LINE, BOX, FILL (Option+click =
  black), INVERT, CLEAR, START FROM AUTO (copies the program's own picture to change it), UNDO (40 steps).
- WITH MY DRAWING: NAME + VALUE ON TOP (a grey band shows where the program writes), VALUE BAR AT THE BOTTOM, JUST THE DRAWING.
  The drawing stays still; the value moves over it.
- Each drawing is a plain PBM picture beside screens.txt (`Library/launchkey_screens/knob_NN.pbm`, written safely, saved when a
  stroke ends); a cleared drawing leaves no file.
- The device preview sends a picture at most every 60 ms while you draw (`LaunchkeyDaw::Preview`).
- Fix from part 1: after picking another screen in the list, the name / line boxes showed the screen picked before.
- Not done: FROM IMAGE (the program has no image reader for PNG / JPG; a drawing can be made in any program that writes PBM).
- Tests: t8_selftest (drawing modes, PBM round trip, broken files, save / load / no file when cleared). Not checked with a real
  Launchkey.
