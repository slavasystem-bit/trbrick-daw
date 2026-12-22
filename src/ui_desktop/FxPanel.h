#pragma once
// Mouse panel for the project-wide MASTER FX bus (delay / reverb / distortion /
// sidechain and the master chain). Writes the FxSettings fields directly.
// Per-track sends and insert FX live in the mixer / context block.
#include "app/AppState.h"

namespace t8::desktop {

class FxPanel {
public:
    void Draw(AppState& app);

private:
    int page_ = 0;          // touch: 0 = DELAY REVERB DRIVE, 1 = MASTER CHAIN
    bool lkWas_ = false;    // the Launchkey's knobs were on DELAY / REVERB in the last frame
    float timeAcc_ = 0.0f;  // the drag of TIME
};

} // namespace t8::desktop
