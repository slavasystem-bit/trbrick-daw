#!/bin/bash
# TR-Brick on the Raspberry Pi: the launcher (installed as ~/TR-Brick/launch.sh by tools/pi/install.sh).
#
# Every start (the Desktop icon, or the Pi starting up):
#   1. with internet: fetches the newest main version from GitHub (the repository is public: no sign-in needed);
#      ~/TR-Brick/choice.txt can name a pull request number to test instead of main ("main" or empty = main);
#   2. if that version differs from the one built, builds the program (only what changed; a window says "please wait");
#      if the build fails, the version that was built before is started and a window says so;
#   3. if set up (tools/pi/sync-setup.sh, once), copies your new files from the Mac's ~/Documents/TR-Brick (Mac -> Pi only);
#   4. starts TR-Brick on the whole screen. If it crashes, it is started again (up to 3 times in a row).
# No internet: starts the version already built. A log of every start: ~/TR-Brick/launch.log.
#
# Switches (for setup and tests): TRB_HOME (default ~/TR-Brick), TRB_OFFLINE=1 (no GitHub), TRB_NO_LAUNCH=1 (build only),
# TRB_CHOICE (main or a pull request number, overrides choice.txt), TRB_WINDOW=1 (a normal window, not the whole screen),
# TRB_NO_SYNC=1 (no copy from the Mac).
set -u
ROOT="${TRB_HOME:-$HOME/TR-Brick}"
CLONE="$ROOT/repo"
BUILD="$CLONE/build-pi"          # inside the repo: the program finds its kits/ folder next to itself
BUILT="$ROOT/built.txt"          # the version (commit) the program in $BUILD was built from
LOG="$ROOT/launch.log"
URL="https://github.com/slavasystem-bit/trbrick-daw"
mkdir -p "$ROOT"
exec > >(tee -a "$LOG") 2>&1
echo ""; echo "== TR-Brick start $(date '+%Y-%m-%d %H:%M:%S')"

note() {   # a message window when there is a screen and zenity, else the log only
    echo "-- $1"
    [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null && zenity --info --title=TR-Brick --width=420 --text="$1" 2>/dev/null &
}

[ -d "$CLONE/.git" ] || { note "TR-Brick is not installed in $CLONE. See docs/PI_SETUP.md."; exit 1; }
G() { git -C "$CLONE" -c advice.detachedHead=false "$@"; }

# ---- 1. the newest version -------------------------------------------------------------------------------------------
choice="${TRB_CHOICE:-$(cat "$ROOT/choice.txt" 2>/dev/null | tr -d ' #\r\n')}"
REF="main"; LABEL="main version"
if [ -n "$choice" ] && [ "$choice" != main ]; then REF="refs/pull/$choice/head"; LABEL="pull request #$choice"; fi
if [ -z "${TRB_OFFLINE:-}" ]; then
    echo "-- fetching the $LABEL from GitHub"
    if timeout 60 git -C "$CLONE" fetch --depth 1 "$URL" "$REF" 2>&1; then
        if G checkout -q --force FETCH_HEAD && G clean -q -fd; then
            # the launcher itself may have changed: the next start uses the new one (mv: this running copy is not touched)
            if [ -f "$CLONE/tools/pi/launch.sh" ]; then
                cp "$CLONE/tools/pi/launch.sh" "$ROOT/launch.sh.new" && chmod +x "$ROOT/launch.sh.new" && mv -f "$ROOT/launch.sh.new" "$ROOT/launch.sh"
            fi
        else
            echo "-- could not switch to the new version"
        fi
    else
        echo "-- GitHub not reachable: starting the version already built"
    fi
fi
WANT="$(G rev-parse HEAD 2>/dev/null)"

# ---- 2. build what changed -------------------------------------------------------------------------------------------
if [ ! -x "$BUILD/trbrick_daw" ] || [ "$(cat "$BUILT" 2>/dev/null)" != "$WANT" ]; then
    echo "-- building $LABEL (${WANT:0:7})"
    PROGRESS=""
    if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null; then
        ( while :; do echo "# TR-Brick is updating to the newest version. Please wait (a few minutes)..."; sleep 5; done ) \
            | zenity --progress --pulsate --no-cancel --auto-close --title=TR-Brick --width=460 2>/dev/null &
        PROGRESS=$!
    fi
    ok=1
    cmake -S "$CLONE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DT8_REQUIRE_ALSA=ON >/dev/null && \
        nice cmake --build "$BUILD" --target trbrick_daw -j"$(nproc)" || ok=0
    [ -n "$PROGRESS" ] && kill "$PROGRESS" 2>/dev/null   # the window (its message loop then ends by itself)
    if [ "$ok" = 1 ] && [ -x "$BUILD/trbrick_daw" ]; then
        echo "$WANT" > "$BUILT"; echo "-- built"
    elif [ -x "$BUILD/trbrick_daw" ]; then
        note "The newest TR-Brick did not build. Starting the version built before. (Details: ~/TR-Brick/launch.log)"
    else
        note "TR-Brick could not be built. Send the end of ~/TR-Brick/launch.log to the chat."; exit 1
    fi
fi
[ -n "${TRB_NO_LAUNCH:-}" ] && exit 0

# ---- 3. your files from the Mac (set up once with tools/pi/sync-setup.sh) -------------------------------------------
# One way, Mac -> Pi: what is new or changed in the Mac's ~/Documents/TR-Brick (projects, recordings, samples, Library with the
# Launchkey pages in midi_map.txt). A file newer on the Pi is kept (--update), nothing is deleted. Mac asleep / away: skipped.
SYNC="$ROOT/sync.txt"
if [ -z "${TRB_NO_SYNC:-}" ] && [ -s "$SYNC" ] && command -v rsync >/dev/null; then
    mac="$(head -n 1 "$SYNC" | tr -d ' \r\n')"
    DATA="${TRB_DATA_DIR:-$HOME/Documents/TR-Brick}"
    SSHC="ssh -i $HOME/.ssh/trbrick_sync -o BatchMode=yes -o ConnectTimeout=5 -o StrictHostKeyChecking=accept-new"
    if $SSHC "$mac" true 2>/dev/null; then
        echo "-- copying new files from the Mac ($mac)"
        mkdir -p "$DATA"
        PROGRESS=""
        if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null; then
            ( sleep 2; while :; do echo "# Copying your new files from the Mac. Please wait..."; sleep 5; done ) \
                | zenity --progress --pulsate --no-cancel --auto-close --title=TR-Brick --width=460 2>/dev/null &
            PROGRESS=$!
        fi
        STATS="$ROOT/sync-last.txt"
        timeout 3600 rsync -rlt --update --partial --stats --exclude '.DS_Store' --exclude '._*' -e "$SSHC" "$mac:Documents/TR-Brick/" "$DATA/" > "$STATS"
        code=$?
        [ -n "$PROGRESS" ] && kill "$PROGRESS" 2>/dev/null
        # how many files came (rsync 3: "Number of regular files transferred: 12"; older: "Number of files transferred: 12")
        got="$(grep -E 'Number of (regular )?files transferred' "$STATS" | head -n 1 | sed -E 's/.*: *//; s/[^0-9]//g')"
        if [ "$code" = 0 ]; then
            echo "-- files from the Mac: up to date (${got:-0} new or changed)"
            if [ "${got:-0}" -gt 0 ] && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null; then
                timeout 10 zenity --notification --text="TR-Brick: $got new file(s) from the Mac" 2>/dev/null &
            fi
        else note "Not all files came from the Mac (code $code). TR-Brick starts with what is on the Pi. (Details: ~/TR-Brick/launch.log)"; fi
    else
        echo "-- the Mac ($mac) is not reachable: starting with the files already on the Pi"
    fi
fi

# ---- 4. start on the whole screen ----------------------------------------------------------------------------------
# --touch: the touch layout (E3) for the 7" screen; TRB_DESKTOP=1 starts the Mac layout instead
ARGS=(--fullscreen --touch); [ -n "${TRB_WINDOW:-}" ] && ARGS=(--touch)
[ -n "${TRB_DESKTOP:-}" ] && ARGS=("${ARGS[@]/--touch/--desktop}")
for attempt in 1 2 3 4; do
    "$BUILD/trbrick_daw" "${ARGS[@]}"
    code=$?
    [ "$code" = 0 ] && exit 0   # quit on purpose (File > Quit)
    echo "-- TR-Brick stopped unexpectedly (code $code)"
    [ "$attempt" = 4 ] && { note "TR-Brick stopped 4 times in a row. Send ~/TR-Brick/launch.log to the chat."; exit 1; }
    sleep 2
done
