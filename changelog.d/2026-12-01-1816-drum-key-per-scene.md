## Fix: a drum KEY copy being made no longer holds up the kits of other scenes

- Review of #79: while any drum KEY copy was being made, `SyncSceneKits` handed no banks to the sequencer, so a kit change on
  another scene waited too, and drum copies queued behind a long SAMPLER / SAMPLE-engine KEY copy on the same thread (seconds on
  the Brick for a long loop).
- Now each scene waits on its own: a scene whose copies are not ready keeps the bank it was last given (the old sound plays), the
  other scenes get their new banks at once. A forced sync (a project just opened) never keeps an old bank.
- The drum copies are made on a thread of their own (`AppState::drumShifter`), so a long sample copy never holds a drum KEY up.
- Copies of values turned past are cancelled at the next hand-over (there is no waiting sync any more).
- A retired drum copy's sources that a voice may still hold are let go only when nothing else holds them (each one waits once:
  review of #81 found a source put in the list twice never reached use_count 1).
- Selftest: another scene gets its new kit while a copy is still being made; the sources of retired copies wait once each.
