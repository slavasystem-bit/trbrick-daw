## Launchkey: preset list on top pad 8, REC MIDI and LFO off the instruments pads

- Instruments pad page (sem, 2026-12-21): top pad 8 = PRESET LIST (next category / kit, loaded at once; was bottom
  pad 7), bottom pad 8 = NEXT SOUND as before. REC MIDI is only on the Rec button now and the LFO pad is gone;
  top pad 7 and bottom pad 7 are free (dark).
- The program's own INSTRUMENTS pad page (MIDI Map -> PAD PAGES) changed the same way. A saved own page that still
  has exactly REC MIDI / LFO on top 7 / 8 and PRESET LIST / NEXT SOUND on bottom 7 / 8 is moved on load
  (the preset list pad keeps its colour and name); any other page is left alone. REC MIDI and LFO ON/OFF stay as jobs.
- Selftest: the LFO toggle is now tested as an own pad page job; browse tests use top pad 8; the freed pads do nothing.
