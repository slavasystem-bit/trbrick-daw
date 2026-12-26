#pragma once
// The whole app screen as one call (see Shell.cpp). The panels keep their own state between frames, so they live here, owned by
// whoever runs the frames: main.cpp (the program) or tools/uitest_main.cpp (the UI test).
#include "app/AppState.h"
#include "ui_desktop/DesktopTheme.h"
#include "ui_desktop/HeaderPanel.h"
#include "ui_desktop/MenuBar.h"
#include "ui_desktop/ChainPanel.h"
#include "ui_desktop/ChordLabPanel.h"
#include "ui_desktop/BricksPanel.h"
#include "ui_desktop/SequencerPanel.h"
#include "ui_desktop/DeckPanel.h"
#include "ui_desktop/MixerPanel.h"
#include "ui_desktop/MixLabPanel.h"
#include "ui_desktop/LanePanel.h"
#include "ui_desktop/GroovePanel.h"
#include "ui_desktop/PianoRollPanel.h"
#include "ui_desktop/ContextPanel.h"
#include "ui_desktop/SoundPanel.h"
#include "ui_desktop/BottomPanel.h"

namespace t8::desktop {

struct ShellPanels {
    HeaderPanel headerPanel;
    MenuBar menuBar;
    ChainPanel chainPanel;
    BricksPanel bricksPanel;
    SequencerPanel seqPanel;
    DeckPanel deckPanel;   // LIVE, VIEW: DECKS
    MixerPanel mixPanel;
    MixLabPanel mixLabPanel;
    ChordLabPanel chordLabPanel;
    LanePanel lanePanel;
    GroovePanel groovePanel;
    PianoRollPanel pianoRollPanel;
    ContextPanel contextPanel;
    SoundPanel soundPanel;
    BottomPanel bottomPanel;
    int lastSelTrack = -1;   // the piano roll / lanes reopen when another track is selected
    // Pi touch layout (TouchShell.cpp): which of the six bottom tabs is open and what each shows
    struct Touch {
        int tab = 0;          // 0 LIVE, 1 SOUND, 2 CHORDS, 3 MIX, 4 TRACK, 5 MENU
        int liveView = 0;     // LIVE: 0 STEPS, 1 NOTES, 2 LANES, 3 PERFORM, 4 DECKS
        int stepsPage = 0;    // STEPS: 0 ALL 12 (the main grid), 1 DRUMS, 2 MELODY
        int performPage = 0;  // PERFORM: 0 LIVE (the pads), 1 RANDOM / KIT
        int mixView = 0;      // MIX: 0 MIXER, 1 MIX LAB, 2 MASTER FX
        bool songSheet = false;   // the SONG sheet (key, scale, length, swing, grid, launch, groove) is open
        int lastTool = 0;     // the tool open last frame (a key opening CHORD LAB / MIX LAB / MASTER FX moves to its tab)
    } touch;
};

// Draws one frame of the screen in the layout chosen (app.touchLayout). Call between ImGui::NewFrame() and ImGui::Render().
void DrawAppFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts);
// The Mac layout (Shell.cpp) and the touch layout of the 7" Pi screen (TouchShell.cpp): the same panels, placed differently.
void DrawShellFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts);
void DrawTouchShellFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts);
// Shared by both layouts: the per-frame work before drawing, the info line at the bottom of the current window, the hand cursor.
void ShellFrameBegin(AppState& app);
void DrawShellInfoLine(float height, float fontSize);
void ShellFrameCursor();

} // namespace t8::desktop
