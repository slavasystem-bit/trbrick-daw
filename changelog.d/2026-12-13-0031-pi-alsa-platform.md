## Raspberry Pi, part 1: ALSA sound and MIDI, arm64 build

First stage (E1) of running TR-Brick on a Raspberry Pi 5 (Raspberry Pi OS 64-bit). Nothing here is tested on a real Pi yet.

- **Platform module.** Sound output and MIDI are now one header each with one implementation per system, picked by
  CMakeLists.txt into a `t8platform` library: `*_mac.cpp` (CoreAudio / CoreMIDI, the code is unchanged), `*_alsa.cpp`
  (Linux), `*_none.cpp` (anything else). The shared code does not change between systems.
- **ALSA sound output** (`src/platform/AudioOut_alsa.cpp`): the chosen card is opened directly (`plughw`, float stereo
  converted to the card's format), at the card's own rate (48 kHz preferred), with a buffer of three periods of the
  Settings > Audio buffer size, fed by a thread of its own with real-time priority when allowed. Settings > Audio lists the
  ALSA cards by name (for example the DAC Pro HAT and a USB box); a card that is unplugged falls back to the system output
  and is reopened when it is plugged in again.
- **ALSA MIDI** (`src/platform/MidiInput_alsa.cpp`): the Launchkey's ports are found and subscribed through the ALSA
  sequencer (shared with other programs, no exclusive raw device), including the DAW port and the SysEx for DAW mode, pad
  lights and the screen. Port names: `DAW`, a numbered second port (`MIDI 2`) or a name cut to `DA` mean the DAW port
  (selftest checks added).
- **`--fullscreen`**: the window covers the whole screen (for the Pi's touch display).
- **CI**: a new job builds everything on arm64 in Debian 13 "trixie" (the base of the current Raspberry Pi OS), with ALSA required, and runs
  t8_selftest and t8_fuzz.
- **Pi setup** (`tools/pi/install.sh`, `tools/pi/launch.sh`, `docs/PI_SETUP.md` in Ukrainian): one command installs the
  build tools, real-time priority for the audio group, a bigger sequencer MIDI buffer for the Launchkey's screen pictures,
  `usb_max_current_enable=1` in config.txt (with a backup), a Desktop icon and autostart. The launcher fetches main (or a
  pull request named in `~/TR-Brick/choice.txt`) from GitHub without sign-in, builds what changed behind a "please wait"
  window, falls back to the last build, and starts the program full screen (restarted after a crash, up to 3 times).
