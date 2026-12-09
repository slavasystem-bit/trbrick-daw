## Fix: on the Mac a MIDI key is heard about 30 ms sooner (sound goes straight to CoreAudio)

- A Launchkey key was heard noticeably late, most of all while playing along with the loop (REC MIDI). The cause was not
  REC MIDI or the Launchkey screen: SDL2 on the Mac plays through an AudioQueue and keeps at least 15 ms of buffers queued,
  doubled (at 128 frames that is 12 buffers, about 35 ms), so everything the engine rendered was heard that much later.
- On the Mac the sound now goes straight to CoreAudio's HAL output unit (`src/platform/AudioOut.cpp`): each buffer is asked
  for just before the device plays it, so a key is heard about one buffer (Settings > Audio: 128 frames = ~3 ms) plus the
  device's own latency after it is pressed. Same callback, same output choice and buffer size from Settings > Audio; the
  system output is followed when it changes (AirPods, headphones), like before.
- With no queue behind it, the audio callback waits for the scene lock at most half a buffer on this path (it used to be
  up to 4 ms, longer than a 128-frame buffer).
- If the native output cannot be opened, the program falls back to SDL as before. Other systems (the Linux test builds)
  always use SDL.
