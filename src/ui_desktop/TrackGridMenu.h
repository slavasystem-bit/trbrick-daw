#pragma once
// Own grid of a track (format 23): the same choice in two places, the GRID field in the title strip of the instrument and
// "Grid of this track" in the right-click menu of its name in the sequencer. SCENE = follow the scene's GRID (as before).
// The chord track always follows the scene (CHORD LAB has its own chord blocks, ARP its own RATE).
#include "app/AppState.h"
#include "InfoLine.h"
#include "ValueField.h"
#include "imgui.h"
#include <cstdio>

namespace t8::desktop {

inline void TrackGridLabel(const Track& t, const Pattern& p, char* buf, size_t n) {
    if (t.grid == 0 || t.type == TrackType::Chord) std::snprintf(buf, n, "SCENE (%s)", GridLabel(ClampGrid(p.stepsPerBeat)));
    else std::snprintf(buf, n, "%s", GridLabel(ClampGrid(t.grid)));
}

// The words for the info line, shared by both places.
inline void TrackGridHint(const Track& t, const Pattern& p) {
    const int spb = TrackGrid(t, p);
    Hint("GRID of this instrument: SCENE follows the scene's GRID (%s); 1/16, 1/32, 1/16T, 1/8T give it a grid of its own,\n"
         "so a bass can play triplets while the drums stay in 1/16. Now: %d steps per beat, %d per bar.\n"
         "Switching keeps every note where it sounds (16ths between triplet steps move to the nearest one). Undoable.%s",
         GridLabel(ClampGrid(p.stepsPerBeat)), spb, 4 * spb, (spb == 3 || spb == 6) ? "\nSwing is not used on a triplet grid." : "");
}

// The items: SCENE, then the four grids. Returns true when one was picked.
inline bool TrackGridItems(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    const Track& t = app.StepTrack(pat, ti);
    char scene[24]; std::snprintf(scene, sizeof scene, "SCENE (%s)", GridLabel(ClampGrid(pat.stepsPerBeat)));
    bool picked = false;
    if (ImGui::MenuItem(scene, nullptr, t.grid == 0)) { app.SetTrackGrid(ti, 0); picked = true; }
    ImGui::Separator();
    for (int g : kGridChoices) {
        if (g == 3 || g == 6) continue;   // straight grids first, then the triplets
        if (ImGui::MenuItem(GridLabel(g), nullptr, t.grid == g)) { app.SetTrackGrid(ti, g); picked = true; }
    }
    for (int g : {6, 3}) if (ImGui::MenuItem(GridLabel(g), nullptr, t.grid == g)) { app.SetTrackGrid(ti, g); picked = true; }
    return picked;
}

// Right-click menu of a track name.
inline void DrawTrackGridMenu(AppState& app, int ti) {
    const Track& t = app.StepTrack(app.CurrentPattern(), ti);
    if (t.type == TrackType::Chord) {
        ImGui::MenuItem("Grid of this track: follows the scene", nullptr, false, false);
        return;
    }
    if (ImGui::BeginMenu("Grid of this track")) {
        TrackGridItems(app, ti);
        ImGui::EndMenu();
    }
}

// The GRID field in the title strip of the instrument (not for the chord track).
inline void DrawTrackGridField(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    const Track& t = app.StepTrack(pat, ti);
    if (t.type == TrackType::Chord) return;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("GRID");
    ImGui::SameLine(0, 4);
    char cur[24]; TrackGridLabel(t, pat, cur, sizeof cur);
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("SCENE (1/16T)").x + ImGui::GetFrameHeight() + 10.0f);
    const bool own = TrackOnOwnGrid(t, pat);
    if (own) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(vis::kTeal));
    const bool open = ChoiceBegin("##trackgrid", cur);
    if (own) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) TrackGridHint(t, pat);
    if (open) {
        TrackGridItems(app, ti);
        ChoiceEnd();
    }
}

} // namespace t8::desktop
