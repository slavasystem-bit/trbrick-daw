## Launchkey Mini MK4, part 1: its keys play the selected instrument

- First MIDI input in the app (CoreMIDI on the Mac, `src/platform/MidiInput.cpp`; other systems build an empty shell). Only a
  Novation Launchkey is listened to: its "MIDI" port carries the keys, its "DAW" port (pads, knobs, buttons) is found but not used
  yet (part 2). Plugging in / unplugging is noticed while the app runs; the info line says LAUNCHKEY CONNECTED / DISCONNECTED.
- The keys play the instrument selected on screen (`app/MidiKeys.h`): a drum track = every key strikes that drum with the key's
  velocity; BASS / SYNTH 2 / SYNTH 3 = one note at a time (newest key, back to the key still held, the last release stops it);
  CHORD = the white keys play the diatonic triads of the project key (C = I ... B = VII, built like CHORD LAB's, the key's octave
  sets the chord's octave; middle C plays them in CHORD LAB's octave), black keys nothing; SAMPLER = the sample at that note
  (one-shot). A key held while another instrument is selected is released on the instrument it started on. All Notes Off from
  the device, unplugging it and quitting release every held note.
- Threads: notes are played on CoreMIDI's thread (heard at once even when the window is slow or hidden), under the scene lock,
  so a note never meets a half-written patch; the screen thread only publishes what the keys play. Nothing runs on the audio thread.
- Not yet: knobs, pads, track buttons and the Launchkey's screen (part 2); recording played notes into a pattern is not part of
  this. Not tried with a real Launchkey yet: the port names are matched by the words "launchkey" and "daw".
- Keys sound with the transport stopped too (checked: the stopped audio path renders them).
- Tests: 31 new `midi-keys` checks in `t8_selftest` (MIDI byte parsing, port names, chord table, mono synth, chords, drums,
  panic, notes that could hang (same number on two instruments, more than 16 keys), keys from another thread while the audio renders, 6 rounds).
