## Fix: the audio thread no longer frees drum samples after a kit change

- Found in the review of #79, also in main before it: a playing drum voice keeps its own reference to its sample. When an old kit
  bank was let go on the UI thread while a voice still played one of its samples, the voice held the last reference, and the audio
  thread freed the sample when it reused that voice (`DrumEngine::Trigger`). A free on the audio thread can cause a click.
- Now, when a bank is let go, its samples that something else still holds wait in `AppState::drumBufRetired_` (each once) and are
  freed on the UI thread when nothing holds them any more. The buffers of retired drum KEY copies, and their sources, take the same
  way after the 3 s in which KEY can still be turned back to them.
- Measured (`reviews/drum_free/frees.cpp` in the project files: audio thread rendering while scene kits, own kits and launches change
  for 8 s, 12 kits): 174 frees on the audio thread before, 0 after, also with drum KEY changing. Back on one kit, the list drains to
  what the last kept banks hold.
- Selftest: a sample a voice still plays waits after its bank is let go, and is freed on the UI thread once the voice lets go.
