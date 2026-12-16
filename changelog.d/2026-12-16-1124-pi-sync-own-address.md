## Pi sync setup: refuses the Pi's own address

- `tools/pi/sync-setup.sh` stops with a plain hint when the address typed is the Pi itself (its IPs, hostname, localhost); before,
  ssh only said "Permission denied" (sem typed the Pi's IP, 2026-12-16).
- `tools/pi/launch.sh`: the copy now counts what came (`rsync --stats`, kept in `~/TR-Brick/sync-last.txt`), writes
  "files from the Mac: up to date (N new or changed)" to the log and, when N > 0, shows a short desktop notice
  "TR-Brick: N new file(s) from the Mac".
