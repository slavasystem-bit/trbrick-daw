## Pi: no autostart, a working Desktop icon

- TR-Brick no longer starts by itself when the Pi starts (sem); `TRB_AUTOSTART=1` turns it back on.
- New `tools/pi/desktop.sh` (also run by `install.sh`): writes the Desktop icon into the real Desktop folder
  (`xdg-user-dir DESKTOP`, also when its name is translated) and a menu entry (Sound & Video), with TR-Brick's own
  picture (`tools/pi/trbrick.svg`); `Exec` runs the launcher through bash; the entry passes `desktop-file-validate`.
  Running it on an installed Pi removes the old autostart entry.
