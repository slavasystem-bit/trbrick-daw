#include "DeckPanel.h"
#include "ValueField.h"
#include "Visual.h"
#include "LiveWidgets.h"
#include "TrackStyle.h"
#include "StepGlyphs.h"
#include "BrickGlyphs.h"
#include "InfoLine.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace t8::desktop {

namespace {
constexpr ImU32 kNowGreen = IM_COL32(95, 208, 122, 255);
constexpr ImU32 kNextTeal = IM_COL32(64, 208, 184, 255);
}

void DeckPanel::DrawHeader(AppState& app, bool deckB) {
    const int a = app.DeckA();
    const int scene = deckB ? app.deckNext : a;
    const Pattern& pat = app.project.patterns[static_cast<size_t>(scene)];
    const ImVec2 o = ImGui::GetCursorPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float bh = 22.0f, ty = o.y + (kHeaderH - 8.0f - bh) * 0.5f;
    ImGui::SetCursorPos(ImVec2(o.x, ty));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(deckB ? kNextTeal : kNowGreen), deckB ? "B  NEXT" : "A  NOW");
    if (ImGui::IsItemHovered()) Hint(deckB ? "Deck B: the scene that comes next. It is silent until GO; what you change here plays after GO." : "Deck A: the scene that plays now. The LIVE panel below (mutes, groups, FILL, RISER, STUTTER) always plays this deck.");
    ImGui::SameLine(0, 10);
    ImGui::SetCursorPosY(ty);
    if (deckB) {
        ImGui::PushID("deckB");
        if (ImGui::ArrowButton("##prev", ImGuiDir_Left)) app.DeckSetNext(AppState::DeckStep(app.deckNext, -1, a));
        if (ImGui::IsItemHovered()) Hint("The previous scene on deck B (the scene that plays is skipped).");
        ImGui::SameLine(0, 6);
        ImGui::SetCursorPosY(ty);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("SCENE %02d", scene + 1);
        ImGui::SameLine(0, 6);
        ImGui::SetCursorPosY(ty);
        if (ImGui::ArrowButton("##next", ImGuiDir_Right)) app.DeckSetNext(AppState::DeckStep(app.deckNext, 1, a));
        if (ImGui::IsItemHovered()) Hint("The next scene on deck B (the scene that plays is skipped).");
        ImGui::PopID();
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("SCENE %02d", scene + 1);
    }
    const bool pending = app.SceneKitPending(scene);
    char kitText[96];
    std::snprintf(kitText, sizeof(kitText), "kit %s%s", app.SceneKitName(scene).c_str(), pending ? "  loading..." : "");
    bool showKit = true;
    int tempoWords = 2;   // deck B: 2 = "TEMPO 124 > 120", 1 = "124 > 120", 0 = no tempo text
    if (deckB) {   // a narrow deck (the Pi touch layout): the kit name, then the word TEMPO, then the numbers give way, so JUMP / RAMP / KEEP and GO never overlap
        char tt[48]; std::snprintf(tt, sizeof(tt), "TEMPO %.0f > %.0f", app.DeckABpm(), pat.bpm);
        const float fixedW = 6.0f + (46.0f + 48.0f + 70.0f) + 10.0f + 84.0f + 2.0f;
        const float room = o.x + w - (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x);
        const float kitW = 10.0f + ImGui::CalcTextSize(kitText).x, tempoW = 12.0f + ImGui::CalcTextSize(tt).x, wordW = ImGui::CalcTextSize("TEMPO ").x;
        showKit = kitW + tempoW + fixedW <= room;
        if (!showKit) tempoWords = tempoW + fixedW <= room ? 2 : tempoW - wordW + fixedW <= room ? 1 : 0;
    }
    if (showKit) {
    ImGui::SameLine(0, 10);
    ImGui::SetCursorPosY(ty);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", kitText);
    if (ImGui::IsItemHovered()) Hint(pending ? "The kit of this scene is still being read from disk. GO waits until it is ready, so the sound does not break." : "The kit of this scene. Every scene keeps its own sound.");
    }
    if (deckB) {   // TEMPO: what the next scene does with the tempo on GO (JUMP = its own, KEEP = the one that plays)
        const float from = app.DeckABpm(), to = pat.bpm;
        const bool same = std::fabs(from - to) < 0.05f;
        ImGui::SameLine(0, 12);
        ImGui::SetCursorPosY(ty);
        ImGui::AlignTextToFramePadding();
        const char* word = tempoWords == 2 ? "TEMPO " : "";
        if (tempoWords == 0) ImGui::Dummy(ImVec2(0, 0));
        else if (same) ImGui::TextDisabled("%s%.0f", word, to);
        else ImGui::Text("%s%.0f > %.0f", word, from, to);
        if (ImGui::IsItemHovered()) Hint(same ? "Both scenes have the same tempo." : "The tempo that plays now > the tempo of the next scene.");
        ImGui::SameLine(0, 6);
        ImGui::SetCursorPosY(ty);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        const ToggleColors tc = ToggleTab();   // C5: TEMPO JUMP / RAMP / KEEP is a choice, the same look as every other choice
        const bool keep = pat.launchTempo == Pattern::kLaunchTempoKeep;
        ImGui::BeginDisabled(same);
        if (ToggleButton("JUMP", pat.launchTempo == Pattern::kLaunchTempoJump, ImVec2(46, bh), tc)) app.SetLaunchTempo(scene, Pattern::kLaunchTempoJump);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("JUMP = %.0f BPM from the first beat of B (as before).", to);
        ImGui::SameLine(0, 0);
        ImGui::SetCursorPosY(ty);
        if (ToggleButton("RAMP", pat.launchTempo == Pattern::kLaunchTempoRamp, ImVec2(48, bh), tc)) app.SetLaunchTempo(scene, Pattern::kLaunchTempoRamp);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("RAMP = after GO the tempo glides from %.0f to %.0f while B waits, and B starts at %.0f.\nThe glide lasts the wait: LAUNCH: LOOP = to the end of A's loop, BAR = to the next bar line.\nSample loops follow the glide by speed, so their pitch bends with it (like a turntable).", from, to, to);
        ImGui::SameLine(0, 0);
        ImGui::SetCursorPosY(ty);
        char kl[24]; std::snprintf(kl, sizeof(kl), "KEEP %.0f###keep", from);
        if (ToggleButton(kl, keep, ImVec2(70, bh), tc)) app.SetLaunchTempo(scene, Pattern::kLaunchTempoKeep);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("KEEP = B plays at %.0f, like a continuation of the same song. Its own tempo (%.0f) is not changed.", from, to);
        ImGui::EndDisabled();
        ImGui::PopStyleVar(2);
    }

    // right side: deck A = where the loop is; deck B = GO
    const int spb = ClampGrid(pat.stepsPerBeat), bars = std::max(1, (pat.masterLength + 4 * spb - 1) / (4 * spb));
    if (!deckB) {
        const bool playing = app.sequencer.IsPlaying();
        const double prog = playing ? app.sequencer.SceneProgress() : 0.0;
        char info[96];
        if (playing) std::snprintf(info, sizeof(info), "BAR %d / %d  -  LOOP %d", std::min(bars, 1 + static_cast<int>(prog * bars)), bars, 1 + app.sequencer.GlobalTick() / std::max(1, pat.masterLength));
        else std::snprintf(info, sizeof(info), "%d %s  -  STOPPED", bars, bars == 1 ? "BAR" : "BARS");
        const float iw = ImGui::CalcTextSize(info).x;
        ImGui::SameLine(o.x + w - iw - 2.0f);
        ImGui::SetCursorPosY(ty);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", info);
        // the loop bar under the strip
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 p0(wp.x + o.x, wp.y + o.y + kHeaderH - 6.0f), p1(wp.x + o.x + w, p0.y + 4.0f);
        dl->AddRectFilled(p0, p1, vis::kInset, 2.0f);
        if (prog > 0.0) dl->AddRectFilled(p0, ImVec2(p0.x + static_cast<float>(w * std::clamp(prog, 0.0, 1.0)), p1.y), kNowGreen, 2.0f);
    } else {
        const bool queued = app.DeckGoQueued();
        char lbl[40];
        if (app.deckGoWaiting) std::snprintf(lbl, sizeof(lbl), "WAIT KIT###GO DECK B");
        else if (queued) std::snprintf(lbl, sizeof(lbl), "IN %.1f###GO DECK B", app.sequencer.BeatsUntilLaunch());
        else std::snprintf(lbl, sizeof(lbl), "GO > B###GO DECK B");
        const float gw = 84.0f;
        ImGui::SameLine(o.x + w - gw - 2.0f);
        ImGui::SetCursorPosY(ty);
        ToggleColors gc; gc.on = vis::kOnV; gc.textOn = vis::kTextOnV;
        if (ToggleButton(lbl, queued, ImVec2(gw, bh), gc)) app.DeckGo();
        if (ImGui::IsItemHovered()) {
            if (queued) Hint("GO: scene %02d starts in %.1f beats. Click GO again to cancel.", app.deckNext + 1, app.sequencer.BeatsUntilLaunch());
            else Hint("GO (key G): scene %02d plays from the %s (LAUNCH in the header). Deck B then moves over to deck A.", app.deckNext + 1, app.DeckLaunchWord());
        }
    }
    ImGui::SetCursorPos(ImVec2(o.x, o.y + kHeaderH));
}

bool DeckPanel::DrawPicture(AppState& app, int scene, bool deckA, const LiveLayout& layout) {
    const Pattern& pat = app.project.patterns[static_cast<size_t>(scene)];
    const int spb = ClampGrid(pat.stepsPerBeat);
    const int kPageSteps = PageStepsFor(spb), kGroup = GroupStepsFor(spb);
    const float kLabelW = 152.0f, kCellGap = 2.0f, kGroupGap = 6.0f;
    const ImVec2 origin = ImGui::GetCursorPos();
    const float innerW = ImGui::GetContentRegionAvail().x;
    const float cellW = std::max(6.0f, CellWidthFor(innerW, kLabelW, kCellGap, kGroupGap, kPageSteps, kGroup));
    const float rowH = layout.rowH;
    const float rowsTop = origin.y + layout.headerH;
    const bool playing = deckA && app.sequencer.IsPlaying();
    // the page: deck A follows the playhead, deck B shows its start
    int page = 0;
    if (playing) page = (std::max(0, app.sequencer.GlobalTick()) % std::max(1, pat.masterLength)) / kPageSteps;   // the scene's step (the kick may have its own grid)
    const int base = page * kPageSteps;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    ImGui::SetCursorPos(ImVec2(origin.x, origin.y + (layout.headerH - ImGui::GetTextLineHeight()) * 0.5f));
    ImGui::TextDisabled("STEPS %d-%d   click to edit this deck", base + 1, base + kPageSteps);
    for (int row = 0; row < kNumTracks; ++row) {
        const Track& t = app.StepTrack(pat, row);
        const float ry = wp.y + rowsTop + TrackDisplayPos(row) * rowH;   // CHORD 2 right after CHORD, as in the sequencer
        const bool muted = pat.tracks[static_cast<size_t>(row)].mute;
        DrawInstrumentGlyph(dl, row, ImVec2(wp.x + origin.x + 16.0f, ry + (rowH - 1.0f) * 0.5f), std::clamp(rowH - 8.0f, 11.0f, 15.0f), muted ? ColorAlpha(TrackColor(row), 90) : TrackColor(row));
        char nameBuf[16];
        std::snprintf(nameBuf, sizeof(nameBuf), "%.8s", TrackDisplayName(t).c_str());
        dl->AddText(ImVec2(wp.x + origin.x + 28.0f, ry + (rowH - 1.0f - ImGui::GetTextLineHeight()) * 0.5f), muted ? IM_COL32(110, 114, 130, 255) : vis::kText, nameBuf);
        if (muted) dl->AddText(ImVec2(wp.x + origin.x + kLabelW - 40.0f, ry + (rowH - 1.0f - ImGui::GetTextLineHeight()) * 0.5f), vis::kRed, "M");
        const int trackLen = TrackLoopSteps(t, pat);   // format 23: an own grid shows its own steps in the page's time
        const int playStep = playing ? app.sequencer.StepForTrack(row) : -1;
        RowGeom rg; rg.g = PageGeom{origin.x + kLabelW, cellW, kCellGap, kGroupGap, base, kPageSteps, kGroup}; rg.spbS = spb; rg.spbT = TrackGrid(t, pat);
        for (int c = 0; c < rg.Count(); ++c) {
            const int col = rg.First() + c;
            const ImVec2 p0(wp.x + rg.X(c), ry + 1.0f), p1(p0.x + rg.W(), p0.y + rowH - 4.0f);
            const bool inRange = col < trackLen && col < kMaxSteps;
            const bool shaded = rg.Shaded(c);
            if (inRange && t.steps[static_cast<size_t>(col)].active) dl->AddRectFilled(p0, p1, deckA ? TrackColor(row) : ColorAlpha(TrackColor(row), 190), 4.0f);
            else dl->AddRectFilled(p0, p1, inRange ? (shaded ? vis::kLine : vis::kCellHover) : vis::kInset, 4.0f);
            if (inRange && playStep == col) vis::DrawPlayhead(dl, p0, p1, false);   // C5: the same playhead as the sequencer
        }
    }
    // the whole picture is one button: a click moves the EDITING frame here
    ImGui::SetCursorPos(origin);
    const bool clicked = ImGui::InvisibleButton("##deckpic", ImVec2(innerW, layout.headerH + rowH * kNumTracks));
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        Hint(deckA ? "Click to edit deck A (the scene that plays): your changes are heard at once." : "Click to edit deck B (the next scene): your changes are heard after GO.");
    }
    ImGui::SetCursorPos(ImVec2(origin.x, rowsTop + kNumTracks * rowH + 4.0f));
    ImGui::TextDisabled(deckA ? "plays now" : "silent until GO");
    return clicked;
}

void DeckPanel::Draw(AppState& app, const LiveLayout& layout, float height, SequencerPanel& seq) {
    const ImGuiWindowFlags fixedFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const bool editB = app.DeckEditingB();
    const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    for (int d = 0; d < 2; ++d) {
        const bool deckB = d == 1;
        const bool editing = deckB == editB;
        if (deckB) ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Border, editing ? ImGui::ColorConvertU32ToFloat4(vis::kAccent) : ImGui::GetStyleColorVec4(ImGuiCol_Border));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, editing ? 2.0f : 1.0f);
        ImGui::BeginChild(deckB ? "DeckB" : "DeckA", ImVec2(deckB ? 0.0f : w, height), ImGuiChildFlags_Borders, fixedFlags);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        {
            SceneLock lock(app.sequencer.PatternMutex(), "DECKS");
            DrawHeader(app, deckB);
        }
        if (editing) {
            seq.Draw(app, layout);
        } else {
            bool clicked = false;
            {
                SceneLock lock(app.sequencer.PatternMutex(), "DECKS");
                clicked = DrawPicture(app, deckB ? app.deckNext : app.DeckA(), !deckB, layout);
            }
            if (clicked) app.DeckFocus(deckB);
        }
        ImGui::EndChild();
    }
}

} // namespace t8::desktop
