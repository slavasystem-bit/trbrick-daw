// The one app screen, drawn once per frame: shortcuts, the menu bar, the LIVE / TRACK tabs with their blocks, the tools (MIX LAB,
// CHORD LAB, MASTER FX), the dialogs, the info line and the help screen. main.cpp calls it between ImGui::NewFrame() and
// ImGui::Render(); the UI test (tools/uitest_main.cpp, TEST-5) calls the very same function with no window, so every frame the
// test draws is a frame of the real program.
#include "ui_desktop/Shell.h"
#include "ui_desktop/Shortcuts.h"
#include "ui_desktop/MixerSync.h"
#include "ui_desktop/InfoLine.h"
#include "ui_desktop/HelpScreen.h"
#include "ui_desktop/DocumentDialogs.h"
#include "ui_desktop/LiveLayout.h"
#include "ui_desktop/MidiLearn.h"
#include "ui_desktop/LiveWidgets.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace t8::desktop {
constexpr float kDeckMinRowH = 14.0f;   // DECKS: the smallest row the deck strip may squeeze the rows to (names and glyphs still fit)

// A popup opened under one id but drawn under another (OpenPopup inside a PushID, BeginPopup outside it) never gets a window: it
// stays open unseen, a click does not close it, and every key shortcut waits for it (urgent bug 2026-11-27: a right-click on a
// chord of the CHORD LAB loop left Space, M, C... dead). Such a popup is closed one frame after it was opened.
static void CloseOrphanPopups(AppState& app) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    for (int i = 0; i < g.OpenPopupStack.Size; ++i) {
        const ImGuiPopupData& pd = g.OpenPopupStack[i];
        if (pd.Window == nullptr && pd.OpenFrameCount < g.FrameCount - 1) {
            std::fprintf(stderr, "UI: closed a popup that was never drawn (id %08X)\n", pd.PopupId);
            ++app.orphanPopupsClosed;
            ImGui::ClosePopupToLevel(i, false);
            return;
        }
    }
}

// What every frame does before the screen is drawn, whichever layout draws it (the Mac shell or the touch shell).
void ShellFrameBegin(AppState& app) {
    CloseOrphanPopups(app);
    interaction::ClaimArrowsForHoveredValue();   // C3: the value under the mouse takes Up / Down this frame (before anything reads them)
    HandleShortcuts(app);
    app.RunPasteRequest();   // C4b (e): a paste from the track menu, outside the scene lock
    app.TickKeyFollow();
    app.SetChordLaneFromTrack(app.seqCursorTrack);   // CHORD 2: the chord tools (CHORD LAB, the bank, ...) follow the chord track you picked
    app.DeckSync();   // LIVE decks: deck A follows the player, deck B moves on after GO
    app.TickTransport();
    app.RefreshChordLive();
    {   // MIDI LEARN (MidiLearn.h): where the knobs drawn this frame live, and a turned knob that is not on the screen is brought up
        midimap::State& mg = midimap::G();
        mg.Tick(ImGui::GetTime());
        if (mg.wantTab != 0) { if (mg.wantTab != app.activeTab) app.uiTabRequest = mg.wantTab; mg.wantTab = 0; }
        if (mg.wantTool >= 0) { if (static_cast<int>(app.tool) != mg.wantTool) app.OpenTool(static_cast<AppState::Tool>(mg.wantTool)); mg.wantTool = -1; }
        midilearn::Ctx& lc = midilearn::C();
        lc.tab = app.activeTab;
        lc.tool = static_cast<int>(app.tool);
        lc.area = app.tool == AppState::Tool::MixLab ? "MIX LAB" : app.tool == AppState::Tool::ChordLab ? "CHORD LAB"
                : app.tool == AppState::Tool::MasterFx ? "MASTER FX" : app.activeTab == 1 ? "TRACK" : "LIVE";
        lc.panelTab.clear(); lc.nextKey.clear(); lc.nextLabel.clear();
    }
}

// The info line (U2) along the bottom edge of the current window: what is under the mouse or finger, and how to use it.
void DrawShellInfoLine(float height, float fontSize) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    const ImVec2 a(wp.x + 6.0f, wp.y + ws.y - 4.0f - height), b(wp.x + ws.x - 6.0f, wp.y + ws.y - 4.0f);
    ImGui::PushFont(nullptr, fontSize);
    if (midilearn::On()) { Hint("%s", midilearn::ModeText().c_str()); HintGestures(""); }   // MIDI MAP: the mode speaks, whatever is under the mouse
    DrawInfoLine(dl, a, b, ImGui::GetTime());
    ImGui::PopFont();
}

// U2: one cursor rule for the whole program -- the hand on everything that can be pressed, unless the control chose its
// own cursor (resize arrows on a number, the text cursor in a field). Menus and lists keep the arrow, like macOS menus.
void ShellFrameCursor() {
    ImGuiContext* g = ImGui::GetCurrentContext();
    if (ImGui::GetMouseCursor() == ImGuiMouseCursor_Arrow && g->HoveredId != 0 && !g->HoveredIdIsDisabled && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

void DrawAppFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts) {
    if (app.touchLayout) DrawTouchShellFrame(app, p, fonts);
    else DrawShellFrame(app, p, fonts);
}

void DrawShellFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts) {
    ImGuiIO& io = ImGui::GetIO();
    ShellFrameBegin(app);

    ImGui::PushFont(fonts.uiRegular);

    // ---- the one app screen: a borderless shell filling the client
    // area. LIVE is the whole performance surface. ----------------------
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 4));
    ImGuiWindowFlags shellFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_MenuBar;
    ImGui::Begin("##Shell", nullptr, shellFlags);
    ImGui::PopStyleVar();
    p.menuBar.Draw(app);   // U8c: File / Edit / View / Library / Settings

    // v44.10: the scene editor (grid | mixer or piano roll, the instrument block, RANDOM / KIT + LIVE) is drawn the same on the TRACK
    // screen (under the bricks) and on the LIVE screen (under the scene pads); `aboveH` is what the screen already used above it.
    // v44.12: STATIC layout. Nothing in here changes size when the author clicks something (no fold-away blocks, no toggles); the
    // only thing that follows the window is the row height of the grid, inside fixed limits. ctxMin = 0 / bottomH = 0 leave
    // the instrument block / the RANDOM-KIT + LIVE block out (TRACK).
    // the instrument block (everything about the selected instrument): under the editor on LIVE, as the SOUND view on TRACK
    auto drawContextBlock = [&](float ctxH) {
        DpadKeys keys;
        {
            bool blocked = io.WantTextInput || io.KeyCtrl || io.KeySuper || app.rollKeysFrame >= ImGui::GetFrameCount() - 1 ||
                ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
            if (!blocked) {
                keys.up = ImGui::IsKeyPressed(ImGuiKey_UpArrow, true);
                keys.down = ImGui::IsKeyPressed(ImGuiKey_DownArrow, true);
                keys.left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
                keys.right = ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
                keys.coarse = io.KeyShift;
            }
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
        ImGui::BeginChild("ContextChild", ImVec2(0, ctxH), ImGuiChildFlags_Borders, ImGuiWindowFlags_None);   // scrolls when the window is short
        p.contextPanel.Draw(app, keys);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    };

    auto drawSceneEditor = [&](float availY, float aboveH, float sp, float minRow, float maxRow, float ctxMin, float bottomH) {
        app.detailOpen = true;   // the instrument block is always there (the fold-away "start here" card is gone)
        const float gaps = (2.0f + (ctxMin > 0.0f ? 1.0f : 0.0f) + (bottomH > 0.0f ? 1.0f : 0.0f)) * sp;
        LiveLayout layout;
        float midMax = availY - aboveH - bottomH - ctxMin - gaps;
        const bool decks = app.DecksActive();   // LIVE, VIEW: DECKS - the deck strip sits above the grid
        float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
        layout.rowH = std::clamp((midMax - overhead) / kNumTracks, minRow, maxRow);
        float midH = overhead + layout.rowH * kNumTracks;
        if (decks) {   // the deck strip comes out of the rows, so DECKS takes the same height as ONE (nothing below moves or is pushed off)
            layout.rowH = std::max(kDeckMinRowH, (midH - overhead - DeckPanel::kHeaderH) / kNumTracks);
            midH = overhead + DeckPanel::kHeaderH + layout.rowH * kNumTracks;
        }
        float ctxH = ctxMin > 0.0f ? std::max(ctxMin, availY - aboveH - bottomH - midH - gaps) : 0.0f;
        const ImVec2 avail(ImGui::GetContentRegionAvail().x, availY);
        const ImGuiWindowFlags fixedFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        // 3. sequencer | mixer-or-piano-roll (same height, row-aligned)
        bool showRoll = false;
        {
            SceneLock lock(app.sequencer.PatternMutex(), "LAYOUT");
            int sel = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            if (sel != p.lastSelTrack) {   // C3 part 3: picked from the EQ shape of a MIXER row: the mixer stays
                p.lastSelTrack = sel; app.deskRollClosed = app.deskKeepMixer; app.deskLanesClosed = app.deskKeepMixer;
            }
            app.deskKeepMixer = false;
            showRoll = app.CurrentPattern().tracks[sel].type != TrackType::Drum && !app.deskRollClosed;
        }
        float seqW = std::min(660.0f, avail.x * 0.45f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
        if (decks) {
            p.deckPanel.Draw(app, layout, midH, p.seqPanel);
        } else {
        ImGui::BeginChild("SeqChild", ImVec2(seqW, midH), ImGuiChildFlags_Borders, fixedFlags);
        p.seqPanel.Draw(app, layout);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("MixerOrRollChild", ImVec2(0, midH), ImGuiChildFlags_Borders, fixedFlags);
        bool showLanes = false;
        {
            SceneLock lock(app.sequencer.PatternMutex(), "LAYOUT");
            showLanes = app.CurrentPattern().tracks[std::clamp(app.seqCursorTrack, 0, kNumTracks - 1)].type == TrackType::Drum && !app.deskLanesClosed;
        }
        if (app.grooveViewOpen) p.groovePanel.Draw(app, layout);   // v44.3: the groove window replaces the mixer on any track
        else if (showRoll) p.pianoRollPanel.Draw(app, layout);
        else if (showLanes) p.lanePanel.Draw(app, layout);
        else p.mixPanel.Draw(app, layout);
        ImGui::EndChild();
        }
        ImGui::PopStyleVar();

        // 4. context block for the selected instrument (LIVE only)
        if (ctxH > 0.0f) drawContextBlock(ctxH);

        // 5. RANDOM / KIT + LIVE, pinned to the bottom (LIVE only)
        if (bottomH > 0.0f) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
            ImGui::BeginChild("BottomChild", ImVec2(0, bottomH), ImGuiChildFlags_Borders, fixedFlags);
            p.bottomPanel.Draw(app);
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
    };

    {   // v44.57: the PITCH strip at the right end of the tab row (drawn first, the tab bar then starts where it did)
        const ImVec2 here = ImGui::GetCursorScreenPos();
        // MIDI LEARN (approved mockup midi_learn): the MIDI MAP button at the right end; lit blue while the mode is on
        const float rightEnd = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - 8.0f;
        const float mapW = 88.0f;
        ImGui::SetCursorScreenPos(ImVec2(rightEnd - mapW, here.y - 1.0f));
        {
            ToggleColors blue;
            blue.on = vis::V4(vis::kLearnOn); blue.textOn = vis::kTextV;
            if (ToggleButton(midilearn::On() ? "* MIDI MAP" : "MIDI MAP", midilearn::On(), ImVec2(mapW, 0), blue, false)) midimap::G().Toggle();
            if (ImGui::IsItemHovered())
                Hint("MIDI MAP (Cmd+M): click a knob of the program, then turn a knob on the Launchkey - that knob now turns it. Settings > MIDI Map... shows the whole map and resets it.");
        }
        ImGui::SetCursorScreenPos(here);
        const float pitchLeft = p.headerPanel.DrawPitch(app, rightEnd - mapW - 14.0f);
        ImGui::SetCursorScreenPos(here);
        p.headerPanel.DrawDropouts(app, pitchLeft - 24.0f);   // N1: always visible (the header row has no room at 1440 px)
        ImGui::SetCursorScreenPos(here);
        // C5: the transport display (approved mockup). Anchored to the widest DSP / XRUN text, not the current one, so it
        // never slides sideways while the numbers change.
        const float dropRoom = ImGui::CalcTextSize("DSP 100%   XRUN 999 (999 ms)").x;
        p.headerPanel.DrawLcd(app, pitchLeft - 24.0f - dropRoom - 18.0f);
        ImGui::SetCursorScreenPos(here);
    }
    if (ImGui::BeginTabBar("##MainTabs", ImGuiTabBarFlags_None)) {
        const int tabReq = app.uiTabRequest;   // a request made during this frame (THROW ONTO THE TRACK) waits for the next one
        const ImGuiTabItemFlags trackFlags = tabReq == 1 ? ImGuiTabItemFlags_SetSelected : 0;
        const ImGuiTabItemFlags liveFlags = tabReq == 2 ? ImGuiTabItemFlags_SetSelected : 0;
        const float headerH = 42.0f, liveChainH = 104.0f, liveCtxH = 214.0f, liveBottomH = 132.0f, trackInspH = BricksPanel::InspectorHeight();
        const ImGuiWindowFlags fixedFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        // LIVE (the program opens here): jam. Scene pads + chord bank, the editor, the instrument block, RANDOM / KIT + LIVE.
        // "where am I": the selected tab is amber (C5: on both tabs; teal means "playing" only, the play dot and PLAYING label)
        auto tabHue = [](const ImVec4& bg, const ImVec4& line) {
            ImGui::PushStyleColor(ImGuiCol_TabSelected, bg); ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, bg); ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, line);
        };
        // v44.51: the CHORD LAB child, shared by LIVE and TRACK (`rest` = the height it gets)
        auto drawChordLabChild = [&](float rest) {
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
                ImGui::PushStyleColor(ImGuiCol_Border, vis::kChordV);   // C5: chords are violet
                ImGui::BeginChild("ChordLabChild", ImVec2(0, std::max(250.0f, rest)), ImGuiChildFlags_Borders, fixedFlags);
                ImGui::PopStyleColor();
                p.chordLabPanel.SetSoundBody([&](AppState& a) {   // the SOUND view: the instrument block of the chord track, drawn as everywhere else
                    DpadKeys keys;
                    const bool blocked = io.WantTextInput || io.KeyCtrl || io.KeySuper || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
                    if (!blocked) {
                        keys.up = ImGui::IsKeyPressed(ImGuiKey_UpArrow, true); keys.down = ImGui::IsKeyPressed(ImGuiKey_DownArrow, true);
                        keys.left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true); keys.right = ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
                        keys.coarse = io.KeyShift;
                    }
                    p.contextPanel.ShowChordSound();
                    p.contextPanel.Draw(a, keys);
                });
                p.chordLabPanel.SetSoundColumn([&](AppState& a, ImVec2 at, float w) { return p.contextPanel.DrawChordSoundColumn(a, at, w); });
                p.chordLabPanel.Draw(app, ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
                ImGui::EndChild();
                ImGui::PopStyleVar();
        };
        // C1 (UI-1): MIX LAB, CHORD LAB and MASTER FX open the same way: in the room under the header of LIVE or TRACK, with one
        // strip on top (name, what it does, key, x). The tab under them stays selected; Esc, the same key or x closes.
        auto toolColor = [](AppState::Tool t) {
            return t == AppState::Tool::MixLab ? vis::kOnV : t == AppState::Tool::ChordLab ? vis::kChordV : vis::kOnV;   // C5: chords are violet everywhere
        };
        auto drawTool = [&](float rest) {
            const AppState::Tool t = app.tool;
            const char* name = t == AppState::Tool::MixLab ? "MIX LAB" : t == AppState::Tool::ChordLab ? "CHORD LAB" : "MASTER FX";
            const char* what = t == AppState::Tool::MixLab ? "where instruments fight for the same frequencies"
                             : t == AppState::Tool::ChordLab ? "the chords of the key: hear them, try them, build a loop"
                             : "project-wide delay, reverb, distortion, sidechain and the master chain";
            const char* key = t == AppState::Tool::MixLab ? "M" : t == AppState::Tool::ChordLab ? "C" : "F";
            const float stripH = 30.0f;
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
            ImGui::PushStyleColor(ImGuiCol_Border, toolColor(t));
            ImGui::BeginChild("ToolStripChild", ImVec2(0, stripH), ImGuiChildFlags_Borders, fixedFlags);
            ImGui::PopStyleColor();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(toolColor(t), "%s", name);
            const float xw = 26.0f, right = ImGui::GetWindowContentRegionMax().x;
            // C4: both LABs show the same draft strip here, right-aligned before "Esc closes"; what the tool does is shown only when it fits
            const bool lab = t == AppState::Tool::MixLab || t == AppState::Tool::ChordLab;
            const float stripX = right - xw - 120.0f - 14.0f - (lab ? DraftStripWidth() : 0.0f);
            ImGui::SameLine(0, 12);
            if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(what).x + 12.0f <= stripX) ImGui::TextDisabled("%s", what);
            else ImGui::Dummy(ImVec2(0, 0));
            if (lab) {
                ImGui::SameLine(stripX);
                const DraftAct act = t == AppState::Tool::MixLab ? DrawDraftStrip(p.mixLabPanel.DraftView(app)) : DrawDraftStrip(p.chordLabPanel.DraftView(app));
                if (act != DraftAct::None) {
                    if (t == AppState::Tool::MixLab) p.mixLabPanel.DraftDo(app, act); else p.chordLabPanel.DraftDo(app, act);
                }
            }
            ImGui::SameLine(right - xw - 120.0f);
            ImGui::TextDisabled("%s or Esc closes", key);
            ImGui::SameLine(right - xw);
            if (ImGui::Button("x##toolClose", ImVec2(xw, 0))) app.OpenTool(AppState::Tool::None);
            if (ImGui::IsItemHovered()) Hint(t == AppState::Tool::ChordLab ? "Close CHORD LAB (key C or Esc). A draft stays in its chord slot." : "Close (the same key or Esc).");
            ImGui::EndChild();
            ImGui::PopStyleVar();
            const float bodyH = std::max(200.0f, rest - stripH - ImGui::GetStyle().ItemSpacing.y);
            if (t == AppState::Tool::MixLab) {
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
                ImGui::BeginChild("MixLabChild", ImVec2(0, bodyH), ImGuiChildFlags_None, fixedFlags);
                p.mixLabPanel.Draw(app, ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
                ImGui::EndChild();
                ImGui::PopStyleVar();
            } else if (t == AppState::Tool::ChordLab) {
                drawChordLabChild(bodyH);
            } else {
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 8));
                ImGui::BeginChild("MasterFxChild", ImVec2(0, bodyH), ImGuiChildFlags_Borders, ImGuiWindowFlags_None);   // scrolls on a short window
                p.headerPanel.DrawMasterFx(app);
                ImGui::EndChild();
                ImGui::PopStyleVar();
            }
        };
        // v44.51: a pulsing dot on the tab whose music is playing (LIVE = the jam, TRACK = the bricks). The tab bar also says it in words.
        auto tabPlayDot = [&](int tab) {
            const AppState::PlaySource ps = app.PlayingSource();
            if (ps == AppState::PlaySource::None || (tab == 2) != (ps == AppState::PlaySource::Live)) return;
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            const float pulse = 0.65f + 0.35f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.0f);
            const ImU32 col = (vis::kPlaying & ~IM_COL32_A_MASK) | (static_cast<ImU32>(255 * pulse) << IM_COL32_A_SHIFT);   // C5: playing = teal on both tabs
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(b.x - 12.0f, (a.y + b.y) * 0.5f), 3.6f, col);
        };
        tabHue(ImVec4(0.23f, 0.17f, 0.08f, 1.0f), vis::kOnV);
        const bool liveOpen = ImGui::BeginTabItem("LIVE   ###tabLive", nullptr, liveFlags);
        tabPlayDot(2);
        ImGui::PopStyleColor(3);
        if (liveOpen) {
            ShowTab(app, 2);
            ImGui::PushFont(nullptr, 14.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
            const float sp = ImGui::GetStyle().ItemSpacing.y;
            const float availY = ImGui::GetContentRegionAvail().y - kInfoLineHeight - 4.0f;   // the info line (U2) sits under everything
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
            ImGui::BeginChild("HeaderChild", ImVec2(0, headerH), ImGuiChildFlags_Borders, fixedFlags);
            p.headerPanel.Draw(app);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            if (app.tool != AppState::Tool::None) {
                drawTool(availY - headerH - sp);   // C1: a tool takes the room under the header
            } else {
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
                ImGui::BeginChild("ChainChild", ImVec2(0, liveChainH), ImGuiChildFlags_Borders, fixedFlags);
                p.chainPanel.Draw(app);
                ImGui::EndChild();
                ImGui::PopStyleVar();
                drawSceneEditor(availY, headerH + liveChainH, sp, 18.0f, 34.0f, liveCtxH, liveBottomH);
            }
            ImGui::PopStyleVar(2);
            ImGui::PopFont();
            ImGui::EndTabItem();
        }
        // TRACK: build the finished track from the bricks: header, the strip, the inspector, the scene editor. No RANDOM / KIT, no LIVE block.
        tabHue(ImVec4(0.23f, 0.17f, 0.08f, 1.0f), vis::kOnV);   // C5: a selected tab is amber on every tab (teal = playing only)
        const bool trackOpen = ImGui::BeginTabItem("TRACK   ###tabTrack", nullptr, trackFlags);
        tabPlayDot(1);
        ImGui::PopStyleColor(3);
        if (trackOpen) {
            ShowTab(app, 1);
            ImGui::PushFont(nullptr, 14.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
            const float sp = ImGui::GetStyle().ItemSpacing.y;
            const float availY = ImGui::GetContentRegionAvail().y - kInfoLineHeight - 4.0f;   // the info line (U2) sits under everything
            // the strip has a fixed height (the editor under it wants about 60 + 10 rows of 26 px); it only gives way on a short window
            const float modeRowH = 34.0f;   // v44.24: NOTES | SOUND | MIX
            // v44.45: the room the editor needs is worked out from its own layout (10 rows of 20 + header + footer + padding); before, a
            // fixed 236 was too little and the bottom of the sequencer ran into the info line
            const bool emptyTrack = app.project.songChainLength == 0;
            const float editorNeed = LiveLayout{}.padY * 2 + LiveLayout{}.headerH + LiveLayout{}.footerH + 4.0f + kNumTracks * 18.0f + 2 * sp;   // v44.50: 11 rows of 18 (the sampler took 20 px from the strip above, which made its rows unreadable)
            const float stripH = emptyTrack ? std::clamp(availY - headerH - 190.0f - 2 * sp, 250.0f, 420.0f) : std::clamp(availY - headerH - trackInspH - modeRowH - 5 * sp - editorNeed, 170.0f, 420.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
            ImGui::BeginChild("HeaderChildT", ImVec2(0, headerH), ImGuiChildFlags_Borders, fixedFlags);
            p.headerPanel.Draw(app);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            if (app.tool != AppState::Tool::None) {   // C1: a tool takes the room under the header, over the brick that is open
                drawTool(availY - headerH - sp);
                p.chainPanel.DrawEditors(app);
                p.bottomPanel.DrawBrowsers(app);
                ImGui::PopStyleVar(2);
                ImGui::PopFont();
                ImGui::EndTabItem();
            } else {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
            ImGui::BeginChild("BricksChild", ImVec2(0, stripH), ImGuiChildFlags_Borders, fixedFlags);
            p.bricksPanel.Draw(app, p.chainPanel, true);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            if (emptyTrack) {   // v44.45: no bricks, nothing to edit here: the LIVE scene is edited on LIVE only
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
                ImGui::BeginChild("EmptyTrackChild", ImVec2(0, std::max(120.0f, availY - headerH - stripH - 2 * sp)), ImGuiChildFlags_Borders, fixedFlags);
                vis::Heading("THE TRACK IS EMPTY");
                ImGui::Dummy(ImVec2(1, 4));
                ImGui::TextDisabled("A track is made of bricks. Make a loop on LIVE and throw it onto the track, or add a scene with + on the strip.");
                ImGui::Dummy(ImVec2(1, 10));
                if (ImGui::Button("GO TO LIVE", ImVec2(130, 30))) app.uiTabRequest = 2;
                if (ImGui::IsItemHovered()) Hint("Back to the jam. Scenes are edited on LIVE.");
                ImGui::SameLine(0, 8);
                if (ImGui::Button("THROW THE LIVE SCENE ONTO THE TRACK", ImVec2(300, 30))) {
                    SceneLock lock(app.sequencer.PatternMutex(), "LAYOUT");
                    app.ThrowIntoChain();
                }
                if (ImGui::IsItemHovered()) Hint("Makes the scene you are playing the first brick of the track.");
                ImGui::EndChild();
                ImGui::PopStyleVar();
                p.chainPanel.DrawEditors(app);
                p.bottomPanel.DrawBrowsers(app);
                ImGui::PopStyleVar(2);
                ImGui::PopFont();
                ImGui::EndTabItem();
            } else {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 5));
            ImGui::BeginChild("InspectorChild", ImVec2(0, trackInspH), ImGuiChildFlags_Borders, fixedFlags);
            p.bricksPanel.DrawInspector(app, p.chainPanel);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            p.chainPanel.DrawEditors(app);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
            ImGui::BeginChild("ModeRowChild", ImVec2(0, modeRowH), ImGuiChildFlags_Borders, fixedFlags);
            p.soundPanel.DrawModeRow(app);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            const float aboveEditor = headerH + stripH + trackInspH + modeRowH + 2 * sp;
            const int mode = std::clamp(app.trackEditMode, 0, 2);
            if (mode == 0) {
                drawSceneEditor(availY, aboveEditor, sp, 20.0f, 30.0f, 0.0f, 0.0f);
            } else {
                const float rowH = 34.0f;
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
                ImGui::BeginChild("ScopeRowChild", ImVec2(0, rowH), ImGuiChildFlags_Borders, fixedFlags);
                if (mode == 1) p.soundPanel.DrawScopeRow(app); else p.soundPanel.DrawMixNote(app);
                ImGui::EndChild();
                ImGui::PopStyleVar();
                const float restH = std::max(120.0f, availY - aboveEditor - rowH - sp);
                if (mode == 1) {
                    drawContextBlock(restH);
                } else {
                    LiveLayout layout;
                    const float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
                    layout.rowH = std::clamp((restH - overhead) / kNumTracks, 18.0f, 34.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
                    ImGui::BeginChild("MixViewChild", ImVec2(0, restH), ImGuiChildFlags_Borders, fixedFlags);
                    p.mixPanel.Draw(app, layout);
                    ImGui::EndChild();
                    ImGui::PopStyleVar();
                }
            }
            p.bottomPanel.DrawBrowsers(app);   // v44.26: the kit browser opened from the KIT picker of a drum on TRACK (it used to exist on LIVE only)
            ImGui::PopStyleVar(2);
            ImGui::PopFont();
            ImGui::EndTabItem();
            }
            }
        }
        // C1 (UI-1): the three tools, one look, the key next to the name; lit while open (one at a time)
        if (app.tool != AppState::Tool::MixLab) p.mixLabPanel.Leave(app);
        if (app.tool != AppState::Tool::ChordLab) p.chordLabPanel.Leave(app);
        auto toolButton = [&](const char* label, const char* key, AppState::Tool t, bool dot, const char* hint) {
            const bool on = app.tool == t;
            const ImVec4 c = toolColor(t);
            ImGui::PushStyleColor(ImGuiCol_Tab, on ? ImVec4(c.x * 0.30f, c.y * 0.30f, c.z * 0.30f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_Tab));
            ImGui::PushStyleColor(ImGuiCol_Text, on ? c : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            char lb[48];
            std::snprintf(lb, sizeof lb, "%s         ###tool%s", label, key);   // the spaces leave room for the key box
            const bool hit = ImGui::TabItemButton(lb, ImGuiTabItemFlags_NoTooltip);
            ImGui::PopStyleColor(2);
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 ks = ImGui::CalcTextSize(key);
            const float kx = a.x + ImGui::GetStyle().FramePadding.x + ImGui::CalcTextSize(label).x + (dot ? 26.0f : 12.0f), ky = (a.y + b.y) * 0.5f;
            dl->AddRect(ImVec2(kx - 4.0f, ky - ks.y * 0.5f - 1.0f), ImVec2(kx + ks.x + 4.0f, ky + ks.y * 0.5f + 1.0f), vis::kLineHi, 3.0f);
            dl->AddText(ImVec2(kx, ky - ks.y * 0.5f), vis::kTextDim, key);
            if (dot) dl->AddCircleFilled(ImVec2(kx - 13.0f, ky), 3.5f, IM_COL32(94, 224, 201, 255));
            if (on) dl->AddLine(ImVec2(a.x + 2.0f, a.y + 1.0f), ImVec2(b.x - 2.0f, a.y + 1.0f), ImGui::GetColorU32(c), 2.0f);
            if (hit) app.ToggleTool(t);
            if (ImGui::IsItemHovered()) Hint("%s  Key %s; the same key or Esc closes.", hint, key);
        };
        toolButton("MIX LAB", "M", AppState::Tool::MixLab, false, "MIX LAB: where the instruments of the played scene fight for the same frequencies, and what to turn to make room.");
        toolButton("CHORD LAB", "C", AppState::Tool::ChordLab, false, "CHORD LAB: jam with the chords of the key over the running scene (LIVE) or the open brick (TRACK).");
        toolButton("MASTER FX", "F", AppState::Tool::MasterFx, app.project.fx.master.chainOn, "MASTER FX: project-wide delay / reverb / distortion / sidechain and the master chain (the dot: the chain is on).");
        {   // v44.51: what plays, in words, at the right end of the tab bar; when the tab on screen is not the one that plays, a click moves the music here
            const AppState::PlaySource ps = app.PlayingSource();
            if (ps != AppState::PlaySource::None) {
                char lb[96];
                const bool live = ps == AppState::PlaySource::Live;
                if (live) std::snprintf(lb, sizeof(lb), "PLAYING: LIVE %02d", app.sequencer.PlayPatternIndex() + 1);
                else std::snprintf(lb, sizeof(lb), "PLAYING: TRACK %d/%d", app.sequencer.SongChainPos() + 1, std::max(1, app.project.songChainLength));
                const bool elsewhere = app.PlayingElsewhere();
                if (elsewhere) std::snprintf(lb + std::strlen(lb), sizeof(lb) - std::strlen(lb), "  -  CLICK: PLAY %s", live ? "TRACK" : "LIVE");
                ImGui::PushStyleColor(ImGuiCol_Text, vis::kPlayingV);   // C5: "playing" is teal, whichever tab plays
                if (ImGui::TabItemButton((std::string(lb) + "###tabNow").c_str(), ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip) && elsewhere) {
                    // what the shown tab holds starts; the beat does not jump
                    app.PlayHere();
                }
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) Hint(elsewhere ? "The music you hear is %s. The tab on screen only shows and edits. Click: play what this tab holds instead."
                                                           : "The music you hear is %s.", live ? "the LIVE jam (a scene)" : "the TRACK (bricks)");
            }
        }
        ImGui::EndTabBar();
        if (app.uiTabRequest == tabReq) app.uiTabRequest = 0;
    }

    DrawDocumentDialogs(app);   // U8b: Save changes? / name / Open / recovery
    midilearn::DrawMenu();      // MIDI LEARN: the right-click menu of a knob
    DrawShellInfoLine(kInfoLineHeight, 14.0f);   // the info line: what is under the mouse, and how to use it (U2)
    ImGui::End(); // ##Shell
    DrawHelpScreen(app);

    ImGui::PopFont();
    ShellFrameCursor();
}

} // namespace t8::desktop
