#pragma once
// Shared drawing + geometry for step cells and note-length bars, used by the
// Sequencer and the Piano Roll so ratchet / probability / tie / length read the
// same way in both.
//   probability < 100  -> the cell is only filled up to that percentage (from
//                         the bottom) and the number is printed top-left
//   ratchet > 1        -> that many dark ticks across the cell and "xN" top-right
//   SLIDE / full-loop  -> a small chain-link glyph (the note is tied, see
//                         Sequencer::FireTick) and a slanted slash for glide
//   length > 1         -> a translucent bar across the cells the note holds,
//                         with a grip at its right end to drag the length
#include "core/Types.h"
#include "TrackStyle.h"
#include "Visual.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>

namespace t8::desktop {

// x positions of the 16 columns of one page (same formula the cell loops use).
// Page layout of the step grids per Pattern::stepsPerBeat (v43): 16 columns in groups of 4 on 1/16 and 1/32, 12 in groups of 3 on the triplet grids.
inline int PageStepsFor(int spb) { return (spb == 6 || spb == 3) ? 12 : 16; }
inline int GroupStepsFor(int spb) { return (spb == 6 || spb == 3) ? 3 : 4; }
inline float CellWidthFor(float availW, float labelW, float gap, float groupGap, int pageSteps, int groupSteps) {
    return (availW - labelW - (pageSteps - 1) * gap - (pageSteps / groupSteps - 1) * groupGap) / pageSteps;
}

// The page of an editor that shows ONE track (piano roll, lanes): on the scene grid the usual page; on an own grid (format 23) the
// same time as the sequencer's page (its beats) in the track's own steps, grouped by beat.
struct PageSpec { int pageSteps = 16; int groupSteps = 4; int spb = 4; };
inline PageSpec RowPageSpec(int sceneSpb, int rowSpb) {
    sceneSpb = ClampGrid(sceneSpb); rowSpb = ClampGrid(rowSpb);
    if (sceneSpb == rowSpb) return {PageStepsFor(sceneSpb), GroupStepsFor(sceneSpb), sceneSpb};
    return {PageStepsFor(sceneSpb) / sceneSpb * rowSpb, rowSpb, rowSpb};
}

struct PageGeom {
    float x0 = 0.0f, cellW = 10.0f, gap = 2.0f, group = 6.0f;
    int base = 0;
    int pageSteps = 16;   // columns on a page (16, or 12 on the triplet grids)
    int groupSteps = 4;   // columns between the wider gaps (3 on the triplet grids)
    float X(int c) const { return x0 + c * (cellW + gap) + (c / groupSteps) * group; }
    // Column (0..15) whose cell, or the gap just after it, contains local x.
    int ColAtX(float x) const {
        for (int c = 0; c < pageSteps - 1; ++c) {
            float edge = X(c) + cellW + (X(c + 1) - X(c) - cellW) * 0.5f;
            if (x < edge) return c;
        }
        return pageSteps - 1;
    }
};

// The cells of ONE row on a page (own grid, format 23). A row on the scene grid has the page's columns (PageGeom). A row on its own
// grid shows the steps of ITS grid that fall in the page's time: every beat of the page (the same span as on the other rows, so the
// beats line up) is divided evenly into its steps, 3, 4, 6 or 8 of them.
struct RowGeom {
    PageGeom g;
    int spbS = 4, spbT = 4;   // steps per beat of the scene and of the row
    bool Own() const { return spbS != spbT; }
    int Count() const { return Own() ? g.pageSteps / spbS * spbT : g.pageSteps; }
    int First() const { return Own() ? g.base / spbS * spbT : g.base; }
    float W() const {
        if (!Own()) return g.cellW;
        const float span = g.X(spbS - 1) + g.cellW - g.X(0);
        return std::max(2.0f, (span - (spbT - 1) * g.gap) / spbT);
    }
    float X(int c) const {
        if (!Own()) return g.X(c);
        const int beat = c / spbT, k = c % spbT;
        return g.X(beat * spbS) + k * (W() + g.gap);
    }
    bool Shaded(int c) const { return Own() ? (((c * spbS / spbT) / g.groupSteps) % 2) == 1 : ((c / g.groupSteps) % 2) == 1; }   // the same time groups as the scene rows
    int ColAtX(float x) const {
        if (!Own()) return g.ColAtX(x);
        const int n = Count();
        for (int c = 0; c < n - 1; ++c) {
            const float edge = X(c) + W() + (X(c + 1) - X(c) - W()) * 0.5f;
            if (x < edge) return c;
        }
        return n - 1;
    }
};

// Held-note length of a pitched step, clipped to the track loop.
inline int StepSpan(const Step& s, int col, int trackLen) {
    return std::clamp(static_cast<int>(s.lengthSteps), 1, std::max(1, trackLen - col));
}

// A step is tied (no release / retrigger into the next note) when it has SLIDE
// set or is as long as its whole loop -- mirrors Sequencer::FireTick.
inline bool StepIsTied(const Track& t, const Step& s, int trackLen) {
    return t.type != TrackType::Drum && s.active && (s.slide || static_cast<int>(s.lengthSteps) >= trackLen);
}

inline void DrawStepFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 color, int probability, bool accent, float round) {
    if (probability >= 100) {
        dl->AddRectFilled(p0, p1, color, round);
    } else {
        dl->AddRectFilled(p0, p1, ColorAlpha(color, 64), round);
        float fillH = (p1.y - p0.y) * std::clamp(probability, 0, 100) / 100.0f;
        if (fillH > 0.5f)
            dl->AddRectFilled(ImVec2(p0.x, p1.y - fillH), p1, color, round, fillH > round * 2.0f ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersNone);
        dl->AddRect(p0, p1, ColorAlpha(color, 170), round);
    }
    if (accent) dl->AddRectFilled(ImVec2(p0.x + 3, p0.y + 2), ImVec2(p1.x - 3, p0.y + 4), IM_COL32(255, 255, 255, 220), 1.0f);
}

// condOnTop: the step's condition mark takes the top-left corner (a short cell, see DrawStepCondMark), so the probability number is
// left out there (the fill height still shows the probability).
inline void DrawStepBadges(ImDrawList* dl, ImVec2 p0, ImVec2 p1, int ratchet, int probability, bool condOnTop = false) {
    const float w = p1.x - p0.x, h = p1.y - p0.y;
    const ImU32 dark = IM_COL32(18, 20, 26, 215);
    if (ratchet > 1) {
        for (int i = 0; i < ratchet; ++i) {
            float x = p0.x + w * (i + 0.5f) / ratchet;
            dl->AddRectFilled(ImVec2(x - 1.0f, p0.y + h * 0.30f), ImVec2(x + 1.0f, p1.y - h * 0.12f), dark, 1.0f);
        }
        if (w >= 20.0f) {
            char b[6]; std::snprintf(b, sizeof(b), "x%d", ratchet);
            ImVec2 ts = ImGui::CalcTextSize(b);
            const float fs = vis::kMinTextPt; float sc = fs / ImGui::GetFontSize();
            dl->AddText(ImGui::GetFont(), fs, ImVec2(p1.x - ts.x * sc - 2.0f, p0.y + 1.0f), dark, b);
        }
    }
    if (probability < 100 && w >= 20.0f && !condOnTop) {
        char b[6]; std::snprintf(b, sizeof(b), "%d", probability);
        // light text when the lit part (bottom-up) does not reach the label
        ImU32 col = probability <= 60 ? vis::kText : dark;
        dl->AddText(ImGui::GetFont(), vis::kMinTextPt, ImVec2(p0.x + 3.0f, p0.y + 1.0f), col, b);
    }
}

// Step conditions: a cell too short for two lines of small text carries the condition mark in its top-left corner (instead of the
// probability number), a taller one at the bottom-left.
inline bool StepCondMarkOnTop(ImVec2 p0, ImVec2 p1) { return (p1.y - p0.y) < 2.0f * vis::kMinTextPt + 4.0f; }
// The condition mark ("4:4", "!4:4", "1ST", "FILL" ...). `tieGlyph`: the bottom-left corner holds the TIE / SLIDE link, so a mark at the
// bottom moves right of it. Where the text does not fit, a small corner triangle still says "this step has a condition".
inline void DrawStepCondMark(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const Step& s, bool tieGlyph) {
    if (!StepHasCond(s)) return;
    char b[8]; StepCondShort(s, b, sizeof(b));
    const float w = p1.x - p0.x;
    const bool top = StepCondMarkOnTop(p0, p1);
    const float fs = vis::kMinTextPt, sc = fs / ImGui::GetFontSize();
    const ImVec2 ts = ImGui::CalcTextSize(b);
    const float tw = ts.x * sc;
    float room = w - 5.0f;
    if (top && s.ratchet > 1) room -= ImGui::CalcTextSize("x4").x * sc + 3.0f;   // the ratchet label holds the top-right corner
    const float x = p0.x + 3.0f + (!top && tieGlyph ? 12.0f : 0.0f);
    const ImU32 dark = vis::kInkOnLit;
    // the lit part of a step with a probability below 100 grows from the bottom: light text where it does not reach
    const ImU32 col = top ? (s.probability <= 60 ? vis::kText : dark) : (s.probability == 0 ? vis::kText : dark);
    if (tw <= room - (x - p0.x - 3.0f)) {
        dl->AddText(ImGui::GetFont(), fs, ImVec2(x, top ? p0.y + 1.0f : p1.y - fs - 1.0f), col, b);
    } else {
        dl->AddTriangleFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p0.x + 7.0f, p0.y + 1.0f), ImVec2(p0.x + 1.0f, p0.y + 7.0f), col);
    }
}
// While playing, a step whose condition keeps it silent on this pass is dimmed.
inline void DrawStepCondSkip(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float round) { dl->AddRectFilled(p0, p1, ColorAlpha(vis::kInkOnLit, 150), round); }

// v39: ghost note = the cell is dimmed and gets a hollow dot; nudge = a marker on the bottom edge that sits left / right of
// the centre in proportion to the offset (+-50 % reaches the cell edge).
inline void DrawMicroBadges(ImDrawList* dl, ImVec2 p0, ImVec2 p1, int nudge, bool ghost) {   // pass StepIsGhost(s)
    const float w = p1.x - p0.x, h = p1.y - p0.y;
    const ImU32 dark = IM_COL32(18, 20, 26, 225);
    if (ghost) {
        dl->AddRectFilled(p0, p1, IM_COL32(18, 20, 26, 105), 4.0f);
        dl->AddCircle(ImVec2(p0.x + w * 0.5f, p0.y + h * 0.5f), std::max(2.5f, std::min(w, h) * 0.14f), IM_COL32(235, 238, 245, 200), 12, 1.4f);
    }
    if (nudge != 0) {
        const float x = p0.x + w * (0.5f + std::clamp(nudge, -50, 50) / 100.0f * 0.9f);
        dl->AddTriangleFilled(ImVec2(x - 3.0f, p1.y - 1.0f), ImVec2(x + 3.0f, p1.y - 1.0f), ImVec2(x, p1.y - 6.0f), dark);
    }
}

// Chain-link glyph (tie) at `at`; slanted slash for a glide.
inline void DrawTieGlyph(ImDrawList* dl, ImVec2 at, ImU32 col) {
    dl->AddCircle(ImVec2(at.x, at.y), 2.8f, col, 12, 1.4f);
    dl->AddCircle(ImVec2(at.x + 3.6f, at.y), 2.8f, col, 12, 1.4f);
}
inline void DrawSlideGlyph(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col) {
    dl->AddLine(ImVec2(p0.x + 3.0f, p1.y - 3.0f), ImVec2(p0.x + 10.0f, p1.y - 10.0f), col, 1.6f);
}

} // namespace t8::desktop
