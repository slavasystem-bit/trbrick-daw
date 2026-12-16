#pragma once
// The LIVE screen's top transport header, one row: PLAY, REC, BPM, PATTERN,
// KEY, SCALE, LENGTH, SWING, GRID, GROOVE, CHAIN, UNDO (MASTER FX sits next to the
// LIVE tab; the document is in the menu bar since v44.19), plus status / clip readout at
// the right edge. Replaces the old ImGui main-menu-bar transport and the
// per-panel BPM/LEN/SWING drags that used to sit above the sequencer.
#include "app/AppState.h"
#include "FxPanel.h"

namespace t8::desktop {

// The parts of the header row, for DrawParts (the Pi touch layout puts some in its top bar and the rest in the SONG sheet).
enum HeaderPart : unsigned {
    kHdrPlay = 1u << 0, kHdrRec = 1u << 1, kHdrBpm = 1u << 2, kHdrScene = 1u << 3, kHdrLaunch = 1u << 4, kHdrKey = 1u << 5,
    kHdrLen = 1u << 6, kHdrSwing = 1u << 7, kHdrGroove = 1u << 8, kHdrGrid = 1u << 9, kHdrUndo = 1u << 10,
    kHdrAll = (1u << 11) - 1u,
};

class HeaderPanel {
public:
    void Draw(AppState& app);
    // Only the parts named (HeaderPart bits), left to right in one row; takes the scene lock itself.
    void DrawParts(AppState& app, unsigned parts);
    // Width factor for the fixed-width PLAY / REC / BPM boxes (1 on the Mac; the touch layout makes them wider).
    void SetPartScale(float s) { partScale_ = s; }
    // The MASTER FX button + its popover; call inside the main tab bar, after the LIVE tab.
    void DrawMasterFx(AppState& app);   // C1: the MASTER FX tool body (main draws it under the header)
    // The PITCH strip (v44.57), right-aligned at screen x `rightX`; call just before the main tab bar and put the cursor back.
    // Returns the screen x where the strip starts (N1: the dropout readout goes left of it).
    float DrawPitch(AppState& app, float rightX);
    // N1: DSP load and dropouts (XRUN), right-aligned to rightX in the tab row.
    float DrawDropouts(AppState& app, float rightX);   // returns its left edge
    // C5: the transport display in the tab row, right-aligned to `rightX`: BAR . BEAT . STEP, the tempo that plays, the scene
    // that plays (and the one queued after it). Read-only; returns its left edge.
    float DrawLcd(AppState& app, float rightX);

private:
    void DrawPartsLocked(AppState& app, Pattern& pat, unsigned parts);
    void DrawMeters(AppState& app);
    FxPanel fxPanel_;
    float partScale_ = 1.0f;
    bool lenEditing_ = false;   // LEN is applied when the drag / typing ends (was a function static)
    int lenEditVal_ = 16;
    // N1 (LIVE-5): share of the last second in which the screen (or a loader) held the scene lock, see DrawDropouts
    float heldShare_ = 0.0f;
    unsigned lastShareMs_ = 0;
    unsigned long long lastHeldTotalUs_ = 0;
};

} // namespace t8::desktop
