#pragma once
// Mouse panel for the project-wide MASTER FX bus (delay / reverb / distortion /
// sidechain and the master chain). Writes the FxSettings fields directly.
// Per-track sends and insert FX live in the mixer / context block.
#include "app/AppState.h"
#include <string>

namespace t8::desktop {

class FxPanel {
public:
    void Draw(AppState& app);

private:
    int page_ = 0;          // touch: 0 = DELAY REVERB DRIVE, 1 = MASTER CHAIN
    int drawnAt_ = -10;     // the last frame (midimap::State::frame) this panel was drawn in
    std::string flippedFor_;   // MIDI LEARN: the knob the other tab was opened for
    void FollowKnobs();
};

} // namespace t8::desktop
