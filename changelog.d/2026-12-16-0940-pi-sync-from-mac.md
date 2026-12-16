## Pi: your files from the Mac at every start (projects, samples, recordings, Launchkey pages)

- New `tools/pi/sync-setup.sh` (once): asks for the Mac's Remote Login address, makes an own SSH key (`~/.ssh/trbrick_sync`),
  puts it on the Mac with one Mac password, checks that the Mac shows `~/Documents/TR-Brick`, writes `~/TR-Brick/sync.txt`.
- `tools/pi/launch.sh` step 3: when set up and the Mac answers within 5 s, `rsync -rlt --update --partial` copies the Mac's
  `~/Documents/TR-Brick/` into the Pi's (projects, recordings, samples, Library with `midi_map.txt`: the Launchkey knob / pad
  pages and MIDI LEARN). Mac -> Pi only; nothing is deleted, a file newer on the Pi is kept; `.DS_Store` / `._*` are skipped.
  Mac away: the start goes on with the Pi's files. `TRB_NO_SYNC=1` turns it off for one start.
- Guide: `docs/PI_SYNC.md` (Ukrainian).
