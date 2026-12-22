## Touch UNDO / REDO take the scene lock

- The UNDO and REDO buttons of the touch layout now take the scene lock, as the Mac menu, header and keys do. Without it, with music playing, the audio thread could read a scene while undo replaced it.
- AppState::Undo / Redo now report a call without the lock (CheckSceneLock), so a new caller without it shows up in the tests.
