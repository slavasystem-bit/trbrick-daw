#pragma once
// LIVE, VIEW: DECKS (mockup approved 2026-11-30, /mnt/project-files/mockups/live_decks/): deck A (left) = the scene that plays,
// deck B (right) = the scene that comes next, silent until GO. The deck in the EDITING frame is drawn by the normal SequencerPanel
// (every gesture of the grid works there); the other deck is a picture of its scene, and a click on it moves the frame. The logic
// (which scene is on which deck, GO, the next number) is AppState's Deck* functions.
#include "app/AppState.h"
#include "LiveLayout.h"
#include "SequencerPanel.h"

namespace t8::desktop {

class DeckPanel {
public:
    static constexpr float kHeaderH = 34.0f;   // the deck strip above the grid (name, progress / < > and GO)
    // Draws both decks side by side in `height`; `seq` draws the deck that is being edited.
    void Draw(AppState& app, const LiveLayout& layout, float height, SequencerPanel& seq);

private:
    void DrawHeader(AppState& app, bool deckB, bool editing);
    bool DrawPicture(AppState& app, int scene, bool deckA, const LiveLayout& layout);   // true = clicked
};

} // namespace t8::desktop
