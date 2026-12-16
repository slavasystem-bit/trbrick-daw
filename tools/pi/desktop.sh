#!/bin/bash
# TR-Brick on the Raspberry Pi: the Desktop icon and the menu entry (run by install.sh; safe to run again at any time).
#
#   bash ~/TR-Brick/repo/tools/pi/desktop.sh
#
# - puts a working TR-Brick icon on the Desktop (the real Desktop folder, also when it has a translated name) and in the
#   applications menu (Sound & Video), with TR-Brick's own picture;
# - TR-Brick does NOT start by itself when the Pi starts (sem, 2026-12-16): an old autostart entry is removed.
#   TRB_AUTOSTART=1 bash .../desktop.sh turns starting with the Pi back on.
set -u
ROOT="${TRB_HOME:-$HOME/TR-Brick}"
CLONE="$ROOT/repo"
ICON_DIR="$HOME/.local/share/icons"
APPS="$HOME/.local/share/applications"
DESK="$(xdg-user-dir DESKTOP 2>/dev/null || true)"
[ -n "$DESK" ] && [ "$DESK" != "$HOME" ] || DESK="$HOME/Desktop"
mkdir -p "$ICON_DIR" "$APPS" "$DESK"

ICON="audio-x-generic"
if [ -f "$CLONE/tools/pi/trbrick.svg" ]; then cp "$CLONE/tools/pi/trbrick.svg" "$ICON_DIR/trbrick.svg" && ICON="$ICON_DIR/trbrick.svg"; fi
[ -f "$ROOT/launch.sh" ] || { [ -f "$CLONE/tools/pi/launch.sh" ] && cp "$CLONE/tools/pi/launch.sh" "$ROOT/launch.sh"; }
chmod +x "$ROOT/launch.sh" 2>/dev/null

# Exec runs the launcher through bash, so the icon works even if launch.sh lost its "executable" mark.
ENTRY="[Desktop Entry]
Type=Application
Version=1.0
Name=TR-Brick
Comment=TR-Brick DAW
Exec=/bin/bash \"$ROOT/launch.sh\"
Path=$ROOT
Icon=$ICON
Terminal=false
StartupNotify=false
Categories=AudioVideo;Audio;"

printf '%s\n' "$ENTRY" > "$APPS/trbrick.desktop"
printf '%s\n' "$ENTRY" > "$DESK/TR-Brick.desktop"
chmod +x "$APPS/trbrick.desktop" "$DESK/TR-Brick.desktop"
# the file managers that ask "trust this launcher?" (GNOME-style) take this mark; the Pi's own one runs it directly
command -v gio >/dev/null && gio set "$DESK/TR-Brick.desktop" metadata::trusted true 2>/dev/null
[ "$HOME/Desktop" != "$DESK" ] && rm -f "$HOME/Desktop/TR-Brick.desktop" 2>/dev/null   # an old icon in a folder that is not the Desktop
command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" 2>/dev/null
echo "   Desktop icon: $DESK/TR-Brick.desktop (and in the menu: Sound & Video > TR-Brick)"

AUTO="$HOME/.config/autostart/trbrick.desktop"
if [ -n "${TRB_AUTOSTART:-}" ]; then
    mkdir -p "$HOME/.config/autostart"
    printf '%s\nX-GNOME-Autostart-enabled=true\n' "$ENTRY" > "$AUTO"
    echo "   TR-Brick will start by itself when the Pi starts (to stop that: bash $CLONE/tools/pi/desktop.sh)"
else
    rm -f "$AUTO"
    echo "   TR-Brick does not start by itself: start it with the Desktop icon"
fi
