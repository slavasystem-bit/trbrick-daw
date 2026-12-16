## Pi sync setup: refuses the Pi's own address

- `tools/pi/sync-setup.sh` stops with a plain hint when the address typed is the Pi itself (its IPs, hostname, localhost); before,
  ssh only said "Permission denied" (sem typed the Pi's IP, 2026-12-16).
