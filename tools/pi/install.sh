#!/bin/bash
# TR-Brick on a Raspberry Pi 5 (Raspberry Pi OS 64-bit, desktop): one-time setup. Step-by-step guide: docs/PI_SETUP.md.
#
# Run it once, in a Terminal on the Pi:
#   git clone https://github.com/slavasystem-bit/trbrick-daw ~/TR-Brick/repo && ~/TR-Brick/repo/tools/pi/install.sh
#
# What it does (it asks for your password once, for the system steps):
#   1. installs what the build needs (cmake, compiler, SDL2, ALSA) and zenity (the file and "please wait" windows);
#   2. lets the sound thread run with real-time priority (audio group, /etc/security/limits.d/95-trbrick-audio.conf);
#   3. gives the Launchkey's screen pictures a bigger MIDI buffer (/etc/modprobe.d/trbrick-midi.conf);
#   4. in /boot/firmware/config.txt: usb_max_current_enable=1 (full USB current from a power bank / USB-C PD supply that
#      the Pi cannot recognise); a backup config.txt.trbrick-backup is kept first;
#   5. puts the launcher in ~/TR-Brick/launch.sh, a TR-Brick icon on the Desktop and starts TR-Brick when the Pi starts
#      (~/.config/autostart/trbrick.desktop; delete that file to stop it);
#   6. builds the program once (about 5-10 minutes the first time).
# Your projects and recordings live in ~/Documents/TR-Brick and are never touched.
# Running it again is safe: every step checks whether it was already done.
set -u
ROOT="${TRB_HOME:-$HOME/TR-Brick}"
CLONE="$ROOT/repo"
say() { echo ""; echo "== $1"; }
fail() { echo ""; echo "!! $1"; echo ""; exit 1; }

[ "$(uname -s)" = Linux ] || fail "This script is for the Raspberry Pi (Linux). On the Mac use docs/MAC_SETUP.md."
[ -d "$CLONE/.git" ] || fail "The program is not in $CLONE. Run:  git clone https://github.com/slavasystem-bit/trbrick-daw $CLONE"

say "1/6 Installing what the build needs (cmake, compiler, SDL2, ALSA, zenity)"
sudo apt-get update && sudo apt-get install -y cmake g++ make git libsdl2-dev libasound2-dev zenity alsa-utils \
    || fail "apt-get failed (no internet?). Fix it and run this script again."

say "2/6 Real-time priority for the sound"
LIMITS=/etc/security/limits.d/95-trbrick-audio.conf
if [ ! -f "$LIMITS" ]; then
    printf '# TR-Brick (tools/pi/install.sh): the sound thread may run with real-time priority\n@audio - rtprio 95\n@audio - memlock unlimited\n' \
        | sudo tee "$LIMITS" >/dev/null
fi
id -nG "$USER" | grep -qw audio || sudo usermod -aG audio "$USER"

say "3/6 Bigger MIDI buffer for the Launchkey's screen"
MODCONF=/etc/modprobe.d/trbrick-midi.conf
[ -f "$MODCONF" ] || echo "options snd-seq-midi output_buffer_size=65536" | sudo tee "$MODCONF" >/dev/null

say "4/6 Power: usb_max_current_enable=1"
CFG=/boot/firmware/config.txt
if [ -f "$CFG" ]; then
    if grep -q '^usb_max_current_enable=1' "$CFG"; then echo "   already set"
    else
        sudo cp -n "$CFG" "$CFG.trbrick-backup"
        printf '\n[all]\n# TR-Brick: full USB current also from a power bank (tools/pi/install.sh)\nusb_max_current_enable=1\n' | sudo tee -a "$CFG" >/dev/null
        echo "   added (backup: $CFG.trbrick-backup)"
    fi
else
    echo "   $CFG not found: skipped (add usb_max_current_enable=1 by hand, see docs/PI_SETUP.md)"
fi

say "5/6 Launcher, Desktop icon, start with the Pi"
mkdir -p "$ROOT" "$HOME/.config/autostart" "$HOME/Desktop"
cp "$CLONE/tools/pi/launch.sh" "$ROOT/launch.sh" && chmod +x "$ROOT/launch.sh"
ENTRY="[Desktop Entry]
Type=Application
Name=TR-Brick
Comment=TR-Brick DAW
Exec=$ROOT/launch.sh
Icon=audio-x-generic
Terminal=false
Categories=AudioVideo;Audio;"
echo "$ENTRY" > "$HOME/Desktop/TR-Brick.desktop" && chmod +x "$HOME/Desktop/TR-Brick.desktop"
if [ -z "${TRB_NO_AUTOSTART:-}" ]; then
    printf '%s\nX-GNOME-Autostart-enabled=true\n' "$ENTRY" > "$HOME/.config/autostart/trbrick.desktop"
    echo "   TR-Brick will start by itself when the Pi starts (to stop that: rm ~/.config/autostart/trbrick.desktop)"
fi

say "6/6 Building TR-Brick (the first time takes 5-10 minutes)"
TRB_NO_LAUNCH=1 TRB_OFFLINE=1 "$ROOT/launch.sh" || fail "The build failed. Send the end of ~/TR-Brick/launch.log to the chat."

echo ""
echo "== Done. Restart the Pi (sudo reboot): TR-Brick starts on its own."
echo "   Then choose the sound card once: Settings > Audio (DAC Pro or AudioBox)."
