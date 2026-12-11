#pragma once
// The SAMPLES browser from the Launchkey (approved mockup mockups/launchkey_samples/, sem 2026-12-10). The arrow ▶ above FUNC opens
// the app's own SAMPLES window for the selected instrument; while it is open the Launchkey's knobs and pads drive it and its screen
// shows the list. Both sides run on the screen thread: the Launchkey writes requests here, the browser takes them on its next frame
// and writes back what it shows. No ImGui here (t8_selftest drives it without a window).
#include <string>
#include <vector>

namespace t8::lkbrowse {

struct Bridge {
    // ---- asked by the Launchkey (taken by the browser) ----
    int move = 0;          // knob 1: files up / down
    int type = 0;          // knob 2: the TYPE (ALL, KICK, SNARE ...) round
    int source = 0;        // knob 3: the source (this project / kit, library, kits, favourites, recent) round
    bool hear = false, autoHear = false, take = false, fav = false, close = false;
    // ---- shown by the browser (written each frame while it is open) ----
    bool open = false;
    std::string who;       // the instrument the sample is for (KICK, SAMPLER, BASS ...)
    std::string where;     // the source / type now
    std::vector<std::string> rows;   // up to 4 rows round the selected one
    std::vector<bool> favRows;
    int selRow = -1;       // which of `rows` is selected
    std::vector<float> peaks;        // the selected file's wave (0..1, any count; empty = not in memory)
    bool autoOn = false;
    int version = 0;       // bumped when anything shown changes
    void ClearAsks() { move = type = source = 0; hear = autoHear = take = fav = close = false; }
};
inline Bridge& G() { static Bridge b; return b; }

} // namespace t8::lkbrowse
