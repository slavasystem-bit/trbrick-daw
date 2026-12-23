// Pi stage E3: the touch layout of the whole program, for the 7" Raspberry Pi Touch Display 2 (1280 x 720) and, from
// View > Touch Layout, on the Mac too. Approved mockup /mnt/project-files/mockups/pi_touch_v3 (six tabs at the bottom:
// LIVE · SOUND · CHORDS · MIX · TRACK · MENU, a top bar with the transport, one main thing on the screen at a time).
//
// It draws the SAME panels as the Mac layout (Shell.cpp); only where they stand differs. Everything a panel does (undo,
// the scene lock, the Launchkey, MIDI LEARN, the info line) therefore works the same in both layouts, and a change to a
// panel reaches both. The screen is laid out in logical units of kTouchW x kTouchH (main.cpp zooms it to the real screen,
// 125 % on 1280 x 720), so fonts and buttons are a quarter bigger than on the Mac without touching any panel.
#include "ui_desktop/Shell.h"
#include "ui_desktop/Shortcuts.h"
#include "ui_desktop/MixerSync.h"
#include "ui_desktop/InfoLine.h"
#include "ui_desktop/HelpScreen.h"
#include "ui_desktop/DocumentDialogs.h"
#include "ui_desktop/LiveLayout.h"
#include "ui_desktop/MidiLearn.h"
#include "ui_desktop/LiveWidgets.h"
#include "ui_desktop/TrackStyle.h"
#include "ui_desktop/ValueField.h"
#include "core/Scales.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cstdio>

namespace t8::desktop {
namespace {

// Finger rule (sem 2026-12-15): buttons that do different things never sit edge to edge. Parts of one switch (segments, tabs)
// may touch; different actions keep kTouchGap; an action that throws work away (UNDO ALL, DELETE ...) keeps kTouchDangerGap.
constexpr float kTouchGap = 14.0f, kTouchDangerGap = 32.0f;
constexpr float kTopH = 50.0f;      // the top bar: PLAY, REC, BPM, SCENE, SONG, DSP, UNDO, REDO
constexpr float kTabsH = 52.0f;     // the six tabs at the bottom
constexpr float kInfoH = 26.0f;     // the info line above the tabs
constexpr float kTouchFont = 15.0f; // text of the touch shell's own buttons (the panels keep their own sizes)

const char* const kTabNames[6] = {"LIVE", "SOUND", "CHORDS", "MIX", "TRACK", "MENU"};
enum TouchTab { kLive = 0, kSound, kChords, kMix, kTrack, kMenu };

constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

DpadKeys ArrowKeys(const AppState& app) {
    DpadKeys keys;
    const ImGuiIO& io = ImGui::GetIO();
    const bool blocked = io.WantTextInput || io.KeyCtrl || io.KeySuper || app.rollKeysFrame >= ImGui::GetFrameCount() - 1 ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (!blocked) {
        keys.up = ImGui::IsKeyPressed(ImGuiKey_UpArrow, true);
        keys.down = ImGui::IsKeyPressed(ImGuiKey_DownArrow, true);
        keys.left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
        keys.right = ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
        keys.coarse = io.KeyShift;
    }
    return keys;
}

// A bordered child that fills `h` (0 = the rest); the caller draws into it and calls EndBox.
void BeginBox(const char* id, float h, ImVec2 pad = ImVec2(8, 6), ImGuiWindowFlags flags = kFixed, bool border = true) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
    ImGui::BeginChild(id, ImVec2(0, h), border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None, flags);
}
void EndBox() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// The tool (CHORD LAB, MIX LAB, MASTER FX) that belongs to what the touch tabs show; none elsewhere.
AppState::Tool ToolFor(const ShellPanels::Touch& t) {
    if (t.tab == kChords) return AppState::Tool::ChordLab;
    if (t.tab == kMix && t.mixView == 1) return AppState::Tool::MixLab;
    if (t.tab == kMix && t.mixView == 2) return AppState::Tool::MasterFx;
    return AppState::Tool::None;
}

// "C DORIAN · 16 · 1/16": what the SONG button in the top bar shows
void SongLabel(AppState& app, char* out, size_t n) {
    SceneLock lock(app.sequencer.PatternMutex(), "TOUCH SONG");
    const Pattern& pat = app.CurrentPattern();
    const int key = std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1);
    const int scale = std::clamp(app.project.randomizerScale, 0, kNumScales - 1);
    std::snprintf(out, n, "%s %s  %d  %s  v###touchSong", kKeyNames[key], kScaleNames[scale], pat.masterLength, GridLabel(ClampGrid(pat.stepsPerBeat)));
}

void DrawTopBar(AppState& app, ShellPanels& p) {
    ShellPanels::Touch& t = p.touch;
    BeginBox("TouchTop", kTopH, ImVec2(8, 6));
    ImGui::SetCursorPosY(std::max(0.0f, (kTopH - ImGui::GetFrameHeight()) * 0.5f - 1.0f));
    p.headerPanel.SetPartScale(1.25f);
    p.headerPanel.DrawParts(app, kHdrPlay | kHdrRec | kHdrBpm | kHdrScene);
    p.headerPanel.SetPartScale(1.0f);
    ImGui::SameLine(0, 14);
    char song[160];
    SongLabel(app, song, sizeof song);
    if (ToggleButton(song, t.songSheet, ImVec2(0, 0), ToggleTab())) t.songSheet = !t.songSheet;
    if (ImGui::IsItemHovered()) Hint("SONG: key, scale, length, swing, groove, grid and launch of this scene. Touch to open or close.");
    // right end: DSP / XRUN, UNDO, REDO
    const float right = ImGui::GetWindowContentRegionMax().x;
    const float btnW = 74.0f, redoW = 50.0f;
    const ImVec2 here = ImGui::GetCursorScreenPos();
    ImGui::SameLine(right - btnW - redoW - kTouchGap);
    if (ImGui::Button("UNDO###touchUndo", ImVec2(btnW, 0))) {
        SceneLock lock(app.sequencer.PatternMutex(), "TOUCH UNDO");   // as the Mac header / menu / keys
        app.SetStatus(app.Undo() ? app.lastUndoLabel : "NOTHING TO UNDO");
    }
    if (ImGui::IsItemHovered()) Hint("Undo the last change (Cmd+Z on the Mac).");
    ImGui::SameLine(0, kTouchGap);
    if (ImGui::Button("REDO###touchRedo", ImVec2(redoW, 0))) {
        SceneLock lock(app.sequencer.PatternMutex(), "TOUCH REDO");
        app.SetStatus(app.Redo() ? app.lastUndoLabel : "NOTHING TO REDO");
    }
    if (ImGui::IsItemHovered()) Hint("Redo what was undone (Cmd+Shift+Z on the Mac).");
    const float undoLeft = ImGui::GetItemRectMin().x - btnW - 6.0f;
    ImGui::SetCursorScreenPos(ImVec2(here.x, ImGui::GetItemRectMin().y));
    const float dspLeft = p.headerPanel.DrawDropouts(app, undoLeft - 12.0f);
    (void)dspLeft;
    EndBox();
}

// The SONG sheet: the rest of the Mac header row, in two rows under the top bar while it is open.
void DrawSongSheet(AppState& app, ShellPanels& p) {
    BeginBox("TouchSong", 2 * ImGui::GetFrameHeight() + 26.0f, ImVec2(10, 8));
    p.headerPanel.DrawParts(app, kHdrKey | kHdrLen | kHdrSwing);
    p.headerPanel.DrawParts(app, kHdrGrid | kHdrLaunch | kHdrGroove);
    EndBox();
}

void DrawBottomTabs(AppState& app, ShellPanels& p) {
    ShellPanels::Touch& t = p.touch;
    BeginBox("TouchTabs", kTabsH, ImVec2(6, 6), kFixed, false);
    const float gap = 6.0f;
    const float w = (ImGui::GetContentRegionAvail().x - gap * 5) / 6.0f, h = kTabsH - 12.0f;
    ImGui::PushFont(nullptr, 17.0f);
    for (int i = 0; i < 6; ++i) {
        if (i) ImGui::SameLine(0, gap);
        char lb[32];
        std::snprintf(lb, sizeof lb, "%s###touchTab%d", kTabNames[i], i);
        if (ToggleButton(lb, t.tab == i, ImVec2(w, h), ToggleTab(), false) && t.tab != i) {
            t.tab = i;
            app.OpenTool(ToolFor(t));
        }
        if (ImGui::IsItemHovered()) {
            static const char* const kTabHints[6] = {
                "LIVE: scenes and the steps of every instrument; NOTES, LANES, PERFORM and DECKS above the grid.",
                "SOUND: the sound of the selected instrument (preset, oscillators, filter, envelopes, channel).",
                "CHORDS: CHORD LAB, the chords of the key: hear them, try them, build a loop.",
                "MIX: the mixer, MIX LAB and MASTER FX.",
                "TRACK: build the finished track from the bricks.",
                "MENU: File, Edit, View, Library and Settings."};
            Hint("%s", kTabHints[i]);
        }
    }
    ImGui::PopFont();
    EndBox();
}

// One row of exclusive big buttons (a touch Segmented); returns true when the choice changed.
bool TouchSegments(const char* id, int* index, const char* const* labels, int n, float segW) {
    return Segmented(id, index, labels, n, segW);
}

void DrawStepsGrid(AppState& app, ShellPanels& p, float h) {
    ShellPanels::Touch& t = p.touch;
    LiveLayout layout;
    layout.labelW = 190.0f;
    layout.msW = 32.0f;
    layout.msGap = 12.0f;   // M and S do different things: finger room
    layout.padX = 8.0f; layout.padY = 4.0f;
    {   // the hint line under the rows is in the info line here; only an empty scene keeps it (its STARTER GROOVE button)
        SceneLock lock(app.sequencer.PatternMutex(), "TOUCH STEPS");
        layout.footerH = app.CurrentPatternIsEmpty() ? 28.0f : 2.0f;
    }
    if (t.stepsPage == 0) { layout.firstRow = 0; layout.numRows = kNumTracks; }   // ALL 12, the main grid (sem 2026-12-15)
    else { layout.firstRow = t.stepsPage == 1 ? 0 : kNumDrumTracks; layout.numRows = t.stepsPage == 1 ? kNumDrumTracks : kNumTracks - kNumDrumTracks; }
    const float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
    layout.rowH = std::max(18.0f, (h - overhead) / static_cast<float>(layout.numRows));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
    ImGui::BeginChild("TouchSteps", ImVec2(0, h), ImGuiChildFlags_Borders, kFixed);
    p.seqPanel.Draw(app, layout);
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void DrawLive(AppState& app, ShellPanels& p, float h) {
    ShellPanels::Touch& t = p.touch;
    const float sp = ImGui::GetStyle().ItemSpacing.y;
    // the SCENES row, the CHORDS row and VIEW / CLICK under them (as on the Mac); the SONG sheet takes their place while it is open,
    // so the 12 rows of the grid always fit
    const float chainH = t.songSheet ? 0.0f : 104.0f;
    if (!t.songSheet) {
        BeginBox("TouchChain", chainH, ImVec2(8, 6));
        p.chainPanel.Draw(app);
        EndBox();
    }

    // VIEW: DECKS is the LIVE view DECKS here (the Mac switches it in the scene strip; both stay in step)
    if (app.liveDecks && t.liveView != 4) t.liveView = 4;
    if (!app.liveDecks && t.liveView == 4) t.liveView = 0;
    ImGui::PushFont(nullptr, kTouchFont);
    static const char* const kViews[5] = {"STEPS", "NOTES", "LANES", "PERFORM", "DECKS"};
    if (TouchSegments("##touchLiveView", &t.liveView, kViews, 5, 88.0f)) app.liveDecks = t.liveView == 4;
    if (ImGui::IsItemHovered()) Hint("What fills the screen: STEPS (the grid), NOTES (piano roll), LANES (velocity, nudge, swing), PERFORM (the LIVE pads, and RANDOM / KIT), DECKS (A NOW / B NEXT).");
    if (t.liveView == 0) {
        ImGui::SameLine(0, 18);
        static const char* const kPages[3] = {"ALL 12", "DRUMS", "MELODY"};
        TouchSegments("##touchStepsPage", &t.stepsPage, kPages, 3, 80.0f);
        if (ImGui::IsItemHovered()) Hint("ALL 12: every instrument at once. DRUMS: the six drums as big rows. MELODY: bass, synths, chords and sampler as big rows.");
    }
    if (t.liveView == 3) {
        ImGui::SameLine(0, 18);
        static const char* const kPages[2] = {"LIVE", "RANDOM \xC2\xB7 KIT"};
        TouchSegments("##touchPerformPage", &t.performPage, kPages, 2, 118.0f);
        if (ImGui::IsItemHovered()) Hint("LIVE: mute, solo, filter, stutter, fill and riser. RANDOM / KIT: styles, kits, beats and the randomizers.");
    }
    ImGui::PopFont();

    const float rest = std::max(120.0f, h - chainH - ImGui::GetFrameHeight() - (t.songSheet ? 1 : 2) * sp);
    if (app.grooveViewOpen) {   // GROOVE (SONG sheet) takes the place of the view, as it takes the mixer's place on the Mac
        LiveLayout layout;
        layout.rowH = std::max(18.0f, (rest - 70.0f) / kNumTracks);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
        ImGui::BeginChild("TouchGroove", ImVec2(0, rest), ImGuiChildFlags_Borders, kFixed);
        p.groovePanel.Draw(app, layout);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        p.bottomPanel.DrawBrowsers(app);
        return;
    }
    switch (t.liveView) {
    case 0:
        DrawStepsGrid(app, p, rest);
        p.bottomPanel.DrawBrowsers(app);
        break;
    case 1: case 2: {
        LiveLayout layout;
        const float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
        layout.rowH = std::max(18.0f, (rest - overhead) / kNumTracks);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
        ImGui::BeginChild("TouchNotes", ImVec2(0, rest), ImGuiChildFlags_Borders, kFixed);
        bool drum;
        {
            SceneLock lock(app.sequencer.PatternMutex(), "TOUCH VIEW");
            drum = app.CurrentPattern().tracks[std::clamp(app.seqCursorTrack, 0, kNumTracks - 1)].type == TrackType::Drum;
        }
        if (t.liveView == 2) p.lanePanel.Draw(app, layout);
        else if (!drum) p.pianoRollPanel.Draw(app, layout);
        else {
            ImGui::Dummy(ImVec2(1, 20));
            ImGui::TextDisabled("NOTES is the piano roll of a melodic instrument. Pick bass, a synth, a chord or the sampler in STEPS or SOUND.");
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        p.bottomPanel.DrawBrowsers(app);
        break;
    }
    case 3:
        BeginBox("TouchPerform", rest, ImVec2(10, 8));
        p.bottomPanel.DrawTouch(app, t.performPage);   // it also draws the kit and beat browsers
        EndBox();
        break;
    default: {
        LiveLayout layout;
        const float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
        layout.rowH = std::max(14.0f, (rest - overhead - DeckPanel::kHeaderH) / kNumTracks);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
        p.deckPanel.Draw(app, layout, rest, p.seqPanel);
        ImGui::PopStyleVar();
        p.bottomPanel.DrawBrowsers(app);
        break;
    }
    }
}

// SOUND: a chip per instrument in screen order, then the instrument block of the selected one.
void DrawSound(AppState& app, ShellPanels& p, float h) {
    ImGui::PushFont(nullptr, kTouchFont);
    const float gap = 4.0f;
    const float w = (ImGui::GetContentRegionAvail().x - gap * (kNumTracks - 1)) / kNumTracks;
    for (int pos = 0; pos < kNumTracks; ++pos) {
        const int ti = kTrackOrder[pos];
        if (pos) ImGui::SameLine(0, gap);
        std::string name;
        {
            SceneLock lock(app.sequencer.PatternMutex(), "TOUCH CHIPS");
            name = TrackDisplayName(app.CurrentPattern().tracks[static_cast<size_t>(ti)]);
        }
        char lb[48];
        std::snprintf(lb, sizeof lb, "%.8s###touchChip%d", name.c_str(), ti);
        const bool on = app.seqCursorTrack == ti;
        ToggleColors tc = ToggleTab();
        if (ToggleButton(lb, on, ImVec2(w, ImGui::GetFrameHeight() + 6.0f), tc, false)) { app.seqCursorTrack = ti; app.detailOpen = true; }
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x + 2, b.y - 4), ImVec2(b.x - 2, b.y - 1), TrackColor(ti), 1.5f);
        if (ImGui::IsItemHovered()) Hint("%s: touch to show its sound.", name.c_str());
    }
    ImGui::PopFont();
    const float rest = std::max(120.0f, h - ImGui::GetFrameHeight() - 6.0f - ImGui::GetStyle().ItemSpacing.y);
    // the tabs stand under PRESET + OUTPUT here (sem 2026-12-15: no sideways scrolling while there is room below); a row that is
    // still too wide can scroll sideways as a last resort
    BeginBox("TouchContext", rest, ImVec2(10, 6), ImGuiWindowFlags_HorizontalScrollbar);
    p.contextPanel.SetStacked(true);
    p.contextPanel.Draw(app, ArrowKeys(app));
    p.contextPanel.SetStacked(false);
    EndBox();
    p.bottomPanel.DrawBrowsers(app);
}

void DrawChords(AppState& app, ShellPanels& p, float h) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
    ImGui::PushStyleColor(ImGuiCol_Border, vis::kChordV);
    ImGui::BeginChild("TouchChordLab", ImVec2(0, h), ImGuiChildFlags_Borders, kFixed);
    ImGui::PopStyleColor();
    {   // the draft strip (A BEFORE | B DRAFT, KEEP, UNDO ALL) on top, as in the tool strip of the Mac
        const DraftAct act = DrawDraftStrip(p.chordLabPanel.DraftView(app), kTouchGap, kTouchDangerGap);
        if (act != DraftAct::None) p.chordLabPanel.DraftDo(app, act);
    }
    p.chordLabPanel.SetSoundBody([&](AppState& a) {   // the SOUND view: the instrument block of the chord track
        p.contextPanel.ShowChordSound();
        p.contextPanel.Draw(a, ArrowKeys(a));
    });
    p.chordLabPanel.SetSoundColumn([&](AppState& a, ImVec2 at, float w, float h) { return p.contextPanel.DrawChordSoundColumn(a, at, w, h); });
    p.chordLabPanel.Draw(app, ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// The names of the mixer rows (touch = select the instrument) with M and S, the same switches as beside the step grid; lined up with MixerPanel's rows.
void DrawMixerNames(AppState& app, const LiveLayout& layout, float h) {
    ImGui::BeginChild("TouchMixNames", ImVec2(216.0f, h), ImGuiChildFlags_Borders, kFixed);
    constexpr float kNameW = 92.0f, kSwitchW = 46.0f;
    const float switchH = std::min(26.0f, layout.rowH - 4.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    SceneLock lock(app.sequencer.PatternMutex(), "TOUCH MIX NAMES");
    bool anySolo = false;
    for (int ti = 0; ti < kNumTracks; ++ti) anySolo = anySolo || app.TrackIsSolo(ti);
    for (int ti = 0; ti < kNumTracks; ++ti) {
        const std::string name = TrackDisplayName(app.CurrentPattern().tracks[static_cast<size_t>(ti)]);
        const bool muted = app.TrackIsMuted(ti), solo = app.TrackIsSolo(ti), quiet = muted || (anySolo && !solo);
        const float y = o.y + layout.headerH + TrackDisplayPos(ti) * layout.rowH;
        ImGui::SetCursorScreenPos(ImVec2(o.x, y));
        ImGui::PushID(ti);
        if (ImGui::InvisibleButton("##mixName", ImVec2(kNameW, layout.rowH - 2.0f))) app.seqCursorTrack = ti;
        if (ImGui::IsItemHovered()) Hint("%s: touch to select it (SOUND shows its sound).", name.c_str());
        const float by = y + std::floor((layout.rowH - 2.0f - switchH) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
        ImGui::SetCursorScreenPos(ImVec2(o.x + kNameW, by));
        if (ToggleButton("M", muted, ImVec2(kSwitchW, switchH), ToggleRed())) ToggleTrackMute(app, ti);
        if (ImGui::IsItemHovered()) Hint("M: mute %s in this scene.", name.c_str());
        ImGui::SetCursorScreenPos(ImVec2(o.x + kNameW + kSwitchW + kTouchGap, by));
        if (ToggleButton("S", solo, ImVec2(kSwitchW, switchH))) ToggleTrackSolo(app, ti);
        if (ImGui::IsItemHovered()) Hint("S: solo %s in this scene. Press again to bring the others back.", name.c_str());
        ImGui::PopStyleVar();
        ImGui::PopID();
        const bool sel = app.seqCursorTrack == ti;
        if (sel) dl->AddRectFilled(ImVec2(o.x - 2, y), ImVec2(o.x + kNameW - 6.0f, y + layout.rowH - 2.0f), vis::kAccentGlow, 4.0f);
        dl->AddRectFilled(ImVec2(o.x, y + 3), ImVec2(o.x + 4, y + layout.rowH - 5.0f), quiet ? ColorAlpha(TrackColor(ti), 90) : TrackColor(ti), 1.5f);
        const float fs = 14.0f;
        dl->PushClipRect(ImVec2(o.x, y), ImVec2(o.x + kNameW - 6.0f, y + layout.rowH), true);   // a long name of the performer's own stops before M
        dl->AddText(ImGui::GetFont(), fs, ImVec2(o.x + 10, y + (layout.rowH - 2.0f - fs) * 0.5f), quiet ? vis::kTextDim : sel ? vis::kAccentHi : vis::kText, name.c_str());
        dl->PopClipRect();
    }
    ImGui::EndChild();
}

void DrawMix(AppState& app, ShellPanels& p, float h) {
    ShellPanels::Touch& t = p.touch;
    ImGui::PushFont(nullptr, kTouchFont);
    static const char* const kViews[3] = {"MIXER", "MIX LAB", "MASTER FX"};
    if (TouchSegments("##touchMixView", &t.mixView, kViews, 3, 110.0f)) app.OpenTool(ToolFor(t));
    if (ImGui::IsItemHovered()) Hint("MIXER: level, pan, mute and solo of every instrument. MIX LAB: where they fight for the same frequencies. MASTER FX: delay, reverb, sidechain and the master chain.");
    if (t.mixView == 1) {
        ImGui::SameLine(0, 18);
        const DraftAct act = DrawDraftStrip(p.mixLabPanel.DraftView(app), kTouchGap, kTouchDangerGap);
        if (act != DraftAct::None) p.mixLabPanel.DraftDo(app, act);
    }
    ImGui::PopFont();
    const float rest = std::max(120.0f, h - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.y);
    if (t.mixView == 0) {
        LiveLayout layout;
        const float overhead = layout.padY * 2 + layout.headerH + layout.footerH + 4.0f;
        layout.rowH = std::max(18.0f, (rest - overhead) / kNumTracks);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.padX, layout.padY));
        DrawMixerNames(app, layout, rest);   // on the Mac the step grid beside the mixer names its rows
        ImGui::SameLine(0, 4);
        ImGui::BeginChild("TouchMixer", ImVec2(0, rest), ImGuiChildFlags_Borders, kFixed);
        p.mixPanel.Draw(app, layout);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    } else if (t.mixView == 1) {
        BeginBox("TouchMixLab", rest, ImVec2(10, 6), kFixed, false);
        p.mixLabPanel.Draw(app, ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
        EndBox();
    } else {
        BeginBox("TouchMasterFx", rest, ImVec2(12, 8), ImGuiWindowFlags_None);   // two tabs, nothing scrolls
        p.headerPanel.DrawMasterFx(app);
        EndBox();
    }
}

void DrawTrack(AppState& app, ShellPanels& p, float h) {
    const float sp = ImGui::GetStyle().ItemSpacing.y;
    const bool emptyTrack = app.project.songChainLength == 0;
    // the inspector is wider than 7" with a brick open: it scrolls sideways (the scrollbar gets its own room under it)
    const float inspH = emptyTrack ? 0.0f : BricksPanel::InspectorHeight() + ImGui::GetStyle().ScrollbarSize;
    const float stripH = std::max(150.0f, h - inspH - (emptyTrack ? 0.0f : sp));
    BeginBox("TouchBricks", stripH, ImVec2(10, 6));
    p.bricksPanel.Draw(app, p.chainPanel, true);
    EndBox();
    if (!emptyTrack) {
        BeginBox("TouchInspector", inspH, ImVec2(10, 5), ImGuiWindowFlags_HorizontalScrollbar);
        p.bricksPanel.DrawInspector(app, p.chainPanel);
        EndBox();
    }
    p.chainPanel.DrawEditors(app);
    p.bottomPanel.DrawBrowsers(app);
}

// MENU: the Mac menu bar (File, Edit, View, Library, Settings) on a bigger row, and the switch back to the Mac layout.
void DrawMenu(AppState& app, ShellPanels& p, float h) {
    ImGui::PushFont(nullptr, 21.0f);   // the box's menu bar height comes from these (MenuBar draws its touch size inside)
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(22, 12));
    BeginBox("TouchMenu", h, ImVec2(12, 10), ImGuiWindowFlags_MenuBar);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    p.menuBar.SetTouch(true);
    p.menuBar.Draw(app);
    p.menuBar.SetTouch(false);
    ImGui::Dummy(ImVec2(1, 12));
    ImGui::PushFont(nullptr, kTouchFont);
    ImGui::TextDisabled("All of the Mac menu bar is in the row above, in a finger size: touch a word to open it.");
    ImGui::Dummy(ImVec2(1, 12));
    if (ImGui::Button("DESKTOP LAYOUT###touchToDesktop", ImVec2(220, 44))) app.touchLayout = false;
    if (ImGui::IsItemHovered()) Hint("Back to the Mac layout (all panels side by side). View > Touch Layout brings this one back.");
    ImGui::SameLine(0, kTouchGap);
    if (ImGui::Button("MINIMIZE###touchMinimize", ImVec2(220, 44))) app.minimizeRequested = true;
    if (ImGui::IsItemHovered()) Hint("Hide TR-Brick (it keeps playing) to use the rest of the Pi; its icon in the taskbar brings it back.");
    ImGui::PopFont();
    EndBox();
}

} // namespace

void DrawTouchShellFrame(AppState& app, ShellPanels& p, const DesktopFonts& fonts) {
    ShellFrameBegin(app);
    ShellPanels::Touch& t = p.touch;
    {   // a key (C, M, F, Esc) or the Launchkey opened or closed a tool: the tabs follow it
        const int tool = static_cast<int>(app.tool);
        if (tool != t.lastTool) {
            if (app.tool == AppState::Tool::ChordLab) t.tab = kChords;
            else if (app.tool == AppState::Tool::MixLab) { t.tab = kMix; t.mixView = 1; }
            else if (app.tool == AppState::Tool::MasterFx) { t.tab = kMix; t.mixView = 2; }
            else if (t.tab == kChords || (t.tab == kMix && t.mixView != 0)) t.tab = kLive;   // Esc closed it
        }
        if (app.uiTabRequest == 1) { t.tab = kTrack; app.OpenTool(AppState::Tool::None); }   // THROW ONTO THE TRACK and friends
        else if (app.uiTabRequest == 2 && t.tab == kTrack) t.tab = kLive;
        app.uiTabRequest = 0;
        // The DAW screen follows the Launchkey (sem, PR 134): the Mac shows the instrument block, the grid and the labs at once,
        // here the tab that holds what was touched comes up. CHORD LAB keeps its own sound column (PLAY · SOUND).
        const bool wantSound = !midimap::G().wantPanelTab.empty() || app.openChannelTab || app.touchFollow == 1;
        if (app.touchFollow == 4) { t.tab = kChords; p.chordLabPanel.ShowNarrowPlay(); }
        else if (app.touchFollow == 2 || app.touchFollow == 3) {
            t.tab = kLive;
            if (!app.liveDecks) t.liveView = 0;   // the decks stay up when they are on
            if (app.touchFollow == 3 && !app.liveDecks) t.liveView = app.seqCursorTrack < kNumDrumTracks ? 2 : 1;   // HUMANIZE: drums' VEL lane / the roll's VEL
            app.grooveViewOpen = false;
        } else if (wantSound) {
            if (t.tab == kChords) p.chordLabPanel.ShowNarrowPlay();
            else t.tab = kSound;
        }
        app.touchFollow = 0;
        if (app.tool != ToolFor(t)) app.OpenTool(ToolFor(t));
        t.lastTool = static_cast<int>(app.tool);
        ShowTab(app, t.tab == kTrack ? 1 : 2);
    }
    if (app.tool != AppState::Tool::MixLab) p.mixLabPanel.Leave(app);
    if (app.tool != AppState::Tool::ChordLab) p.chordLabPanel.Leave(app);

    ImGui::PushFont(fonts.uiRegular);
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 4));
    const ImGuiWindowFlags shellFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::Begin("##TouchShell", nullptr, shellFlags);
    ImGui::PopStyleVar();

    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 7));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 5));
    const float sp = ImGui::GetStyle().ItemSpacing.y;
    DrawTopBar(app, p);
    if (t.songSheet) DrawSongSheet(app, p);
    const float above = ImGui::GetCursorPosY();
    const float bodyH = std::max(150.0f, ImGui::GetWindowHeight() - above - kTabsH - kInfoH - 4.0f - 2 * sp);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
    ImGui::BeginChild("TouchBody", ImVec2(0, bodyH), ImGuiChildFlags_None, kFixed);
    const float h = ImGui::GetContentRegionAvail().y;
    switch (t.tab) {
    case kLive: DrawLive(app, p, h); break;
    case kSound: DrawSound(app, p, h); break;
    case kChords: DrawChords(app, p, h); break;
    case kMix: DrawMix(app, p, h); break;
    case kTrack: DrawTrack(app, p, h); break;
    default: DrawMenu(app, p, h); break;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - kTabsH - 4.0f);
    DrawBottomTabs(app, p);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();

    DrawDocumentDialogs(app);   // Save changes? / name / Open / recovery
    midilearn::DrawMenu();      // MIDI LEARN: the right-click menu of a knob
    // the info line sits between the body and the tabs
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const ImVec2 a(wp.x + 6.0f, wp.y + ws.y - 4.0f - kTabsH - kInfoH), b(wp.x + ws.x - 6.0f, wp.y + ws.y - 4.0f - kTabsH - 2.0f);
        ImGui::PushFont(nullptr, 14.0f);
        if (midilearn::On()) { Hint("%s", midilearn::ModeText().c_str()); HintGestures(""); }
        DrawInfoLine(dl, a, b, ImGui::GetTime());
        ImGui::PopFont();
    }
    ImGui::End();
    DrawHelpScreen(app);
    ImGui::PopFont();
    ShellFrameCursor();
}

} // namespace t8::desktop
