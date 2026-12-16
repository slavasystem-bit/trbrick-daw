#!/bin/bash
# TR-Brick on the Raspberry Pi: the one-time setup of "your files from the Mac".
#
# After this, every start of TR-Brick (tools/pi/launch.sh) first copies what is new or changed in the Mac's
# ~/Documents/TR-Brick (projects, recordings, samples, the Library: presets, beats, favourites, the Launchkey knob / pad
# pages and MIDI LEARN in midi_map.txt) into the same folder on the Pi, over the home Wi-Fi. One way only: Mac -> Pi.
# A file that is newer on the Pi is kept; files made on the Pi stay; nothing is ever deleted.
#
# On the Mac (once): System Settings > General > Sharing > Remote Login ON, and in its (i): "Allow full disk access for
# remote users" ON (without it the Mac refuses to give out the Documents folder).
#
# Run on the Pi:   bash ~/TR-Brick/repo/tools/pi/sync-setup.sh
# It asks for the Mac's address (the line "ssh av@192.168.1.20" shown in Remote Login's (i)) and, once, the Mac password.
# To turn the copy off: rm ~/TR-Brick/sync.txt
set -u
ROOT="${TRB_HOME:-$HOME/TR-Brick}"
CONF="$ROOT/sync.txt"
KEY="$HOME/.ssh/trbrick_sync"
mkdir -p "$ROOT" "$HOME/.ssh" && chmod 700 "$HOME/.ssh"

echo "== TR-Brick: your files from the Mac"
echo "On the Mac: System Settings > General > Sharing > Remote Login = ON."
echo "Click (i) next to Remote Login: switch ON 'Allow full disk access for remote users'."
echo "The same window shows a line like:  ssh av@192.168.1.20"
target="${1:-}"
if [ -z "$target" ]; then read -r -p "Type that line here and press Return: " target; fi
target="${target#ssh }"; target="$(echo "$target" | tr -d ' \r\n')"
case "$target" in *@?*) ;; *) echo "!! It must look like av@192.168.1.20 (name @ address). Nothing changed."; exit 1 ;; esac
host="${target#*@}"
for own in $(hostname -I 2>/dev/null) "$(hostname 2>/dev/null)" "$(hostname 2>/dev/null).local" localhost 127.0.0.1; do
    if [ "$host" = "$own" ]; then   # 2026-12-16: the Pi's own address typed by mistake gave only "Permission denied"
        echo "!! $host is this Pi itself. Type the MAC's address: the line 'ssh name@address' from the Mac's Remote Login (i). Nothing changed."
        exit 1
    fi
done

if ! command -v rsync >/dev/null; then
    echo "-- installing rsync (the Pi password may be asked)"
    sudo apt-get install -y rsync || { echo "!! Could not install rsync. Nothing changed."; exit 1; }
fi
[ -f "$KEY" ] || ssh-keygen -q -t ed25519 -N "" -C "trbrick-pi-sync" -f "$KEY" || { echo "!! Could not make a key."; exit 1; }

SSH=(ssh -i "$KEY" -o ConnectTimeout=8 -o StrictHostKeyChecking=accept-new)
if ! "${SSH[@]}" -o BatchMode=yes "$target" true 2>/dev/null; then
    echo "-- now the MAC password (only this once):"
    ssh-copy-id -i "$KEY.pub" -o ConnectTimeout=8 -o StrictHostKeyChecking=accept-new "$target" ||
        { echo "!! The Mac did not let the Pi in. Is Remote Login ON, the address right, the Mac awake on the same Wi-Fi?"; exit 1; }
fi
if ! out="$("${SSH[@]}" -o BatchMode=yes "$target" 'ls "$HOME/Documents/TR-Brick" >/dev/null && echo TRB_OK' 2>&1)" || [[ "$out" != *TRB_OK* ]]; then
    echo "!! The Pi reaches the Mac, but the Mac does not show its Documents/TR-Brick folder:"
    echo "   $out"
    echo "   Turn ON 'Allow full disk access for remote users' (Remote Login's (i)) and run this again."
    exit 1
fi
echo "$target" > "$CONF"
echo "== Done. Every start of TR-Brick now first copies your new files from the Mac ($target)."
echo "   The first time can take a few minutes (samples, recordings)."
