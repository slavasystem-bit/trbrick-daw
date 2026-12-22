#pragma once
// MIX LAB > SIDECHAIN: the editor of the sidechain pumps (PumpSettings in core/Types.h). Up to 4 pumps side by side: each has
// a SOURCE (an instrument's hits or a steady beat), ATTACK / HOLD / RELEASE, a curve, and below it one cell per instrument with
// how deep that instrument is turned down. On the right: what the pumps do to the selected instrument over two beats, quick
// start presets and how to use it. Approved mockup: mockups/sidechain/sidechain_mockup.png (2026-11-27).
#include "app/AppState.h"
#include <algorithm>

namespace t8::desktop {

class SidechainPanel {
public:
    void Draw(AppState& app, float width, float height);
    static constexpr float kNarrowW = 1150.0f;   // below this (the Pi touch layout) one pump at a time, all 12 instruments in two columns

private:
    // Narrow (touch, approved mockup mockups/pi_sidechain_touch/ 2026-12-22): pump tabs on top, the open pump on the left,
    // who it turns down on the right as 12 big drag bars; QUICK START is a pop-up; REMOVE / ALL OFF sit away from the rest.
    void DrawNarrow(AppState& app, std::array<PumpSettings, kNumPumps>& np, int shown, float width, float height);
    void DrawNarrowPump(AppState& app, std::array<PumpSettings, kNumPumps>& np, int p, int shown, float w, float h);
    void DrawNarrowCells(AppState& app, std::array<PumpSettings, kNumPumps>& np, int p, float w, float h);
    void DrawAllOff(std::array<PumpSettings, kNumPumps>& np, float w);
    void DrawPump(AppState& app, std::array<PumpSettings, kNumPumps>& np, int p, int shown, float w, float h);
    // X / right-click "Remove pump": the pump goes back to empty (off, reaches nobody); the last column closes. Cmd+Z undoes it.
    void RemovePump(AppState& app, std::array<PumpSettings, kNumPumps>& np, int p, int shown);
    void DrawCells(AppState& app, std::array<PumpSettings, kNumPumps>& np, int shown, float nameW, float colW);
    void DrawCurve(AppState& app, const std::array<PumpSettings, kNumPumps>& np, float w, float h);
    void DrawPresets(AppState& app, std::array<PumpSettings, kNumPumps>& np, float w);
    int shownExtra_ = 0;   // pumps revealed with + ADD PUMP that are still empty
    std::array<bool, kNumPumps> abOn_{};   // ALL OFF (A/B): which pumps were on before, so a second press puts them back
    bool abOff_ = false;
    int page_ = 0;         // narrow: the open pump
    int sel_ = -1;         // the instrument shown on the right (-1 = the first one any pump reaches)
};

// The pumps differ (anything the person can change): commit + undo only then.
bool PumpsDiffer(const std::array<PumpSettings, kNumPumps>& a, const std::array<PumpSettings, kNumPumps>& b);
// A pump is in use when it is on or reaches any instrument.
inline bool PumpInUse(const PumpSettings& p) {
    if (p.on) return true;
    for (float d : p.depth) if (d > 0.0f) return true;
    return false;
}
// How many pump columns stay visible after removing pump `p` (columns 0..shown-1 were visible, `np` already has it removed):
// the last column closes, one in the middle stays as an empty slot, and at least one column is always there.
inline int PumpsShownAfterRemove(const std::array<PumpSettings, kNumPumps>& np, int p, int shown) {
    int used = 0;
    for (int i = 0; i < kNumPumps; ++i) if (PumpInUse(np[static_cast<size_t>(i)])) used = i + 1;
    const int want = p == shown - 1 ? shown - 1 : shown;   // closing the last column; a middle one stays as an empty slot
    return std::clamp(std::max(want, used), 1, kNumPumps);
}
const char* PumpSourceName(int source);

} // namespace t8::desktop
