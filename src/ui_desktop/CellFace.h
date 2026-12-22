#pragma once
// The face of one knob, the same in the whole program (approved mockup mockups/one_look_controls, sem 2026-12-22): the caption on
// top, under it the knob with its value at the right; a choice is a framed box instead of the knob. ParamCell (the sound block)
// and ValueField with a caption (MASTER FX, CHORD LAB, MIX LAB) both draw this, so a parameter looks the same wherever it stands.
// Here only the drawing; the gestures are in ParamCell.h and ValueField.h.
#include "imgui.h"
#include "Visual.h"
#include "SoundBlock.h"
#include <algorithm>
#include <cstdio>

namespace t8::desktop {

// UI-7: a caption or value wider than its cell is drawn smaller to fit instead of being cut
// ("KEY LOCI", "FORWARI"); it never goes below kParamCellMinFont points, and only past that is it clipped.
inline constexpr float kParamCellMinFont = vis::kMinTextPt;   // C5: the one minimum text size
inline constexpr ImU32 kParamValueCol = IM_COL32(210, 212, 222, 255);   // a knob's value under / beside it
inline void ParamCellCenteredText(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const char* text, ImU32 col, bool leftAlign = false) {
    float size = ImGui::GetFontSize();
    ImVec2 ts = ImGui::CalcTextSize(text);
    const float room = (p1.x - p0.x) - 2.0f;
    if (ts.x > room && ts.x > 0.0f) {
        const float fit = std::max(kParamCellMinFont, size * room / ts.x);
        if (fit < size) { ts.x *= fit / size; ts.y *= fit / size; size = fit; }
        if (ts.x > room + 1.0f) { ++vis::g_cutLabels; std::snprintf(vis::g_lastCutLabel, sizeof vis::g_lastCutLabel, "%s", text); }   // C5: cut even at the minimum size: give it a shorter name
    }
    float x = leftAlign ? p0.x : p0.x + ((p1.x - p0.x) - ts.x) * 0.5f;
    if (x < p0.x) x = p0.x;
    dl->PushClipRect(p0, p1, true);
    dl->AddText(ImGui::GetFont(), size, ImVec2(x, p0.y + ((p1.y - p0.y) - ts.y) * 0.5f), col, text);
    dl->PopClipRect();
}

// `norm` < 0 = a choice. `mark` = the place in a four the Launchkey turns (SoundBlock.h), -1 = none. `beside` = the knob at the left
// and the value at its right whatever the height; without it a tall cell has the knob in the middle and the value under it.
struct CellFace {
    float norm = 0.0f;
    int mark = -1;
    bool beside = true, selected = false, hovered = false, active = false, dim = false;
};
inline void DrawCellFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const char* caption, const char* valueText, const CellFace& f) {
    const float lineH = ImGui::GetTextLineHeight();
    ImVec2 capMax(p1.x, p0.y + lineH + 2.0f);
    ImVec2 boxMin(p0.x, capMax.y + 1.0f);
    bool discrete = f.norm < 0.0f;
    ImVec2 boxMax(p1.x, discrete ? p1.y : p1.y - lineH - 3.0f);
    const bool compact = !discrete && (f.beside || (boxMax.y - boxMin.y) < 26.0f);   // see the knob drawing below
    if (discrete && f.beside) {   // a choice keeps the height of a button, in the middle of the room under the caption
        const float room = p1.y - boxMin.y, bh = std::min(room, lineH + 14.0f);
        boxMin.y += (room - bh) * 0.5f;
        boxMax.y = boxMin.y + bh;
    }

    ImVec2 capMin = p0;
    if (f.mark >= 0) {
        DrawKnobMark(dl, f.mark, ImVec2(p0.x + 5.5f, p0.y + lineH * 0.5f + 1.0f), 4.2f, f.dim ? (vis::kKnobMark[f.mark] & 0x00FFFFFF) | (110u << 24) : vis::kKnobMark[f.mark]);
        capMin.x += 15.0f;
    }
    ParamCellCenteredText(dl, capMin, capMax, caption,
                          f.selected ? vis::kAccentHi : (f.dim ? IM_COL32(95, 99, 112, 255) : vis::kTextDim), compact || f.beside || f.mark >= 0);

    if (discrete) {   // a choice (ON / OFF, SINE / SAW ...): a small button-like box, as before
        ImU32 bg = f.active ? IM_COL32(40, 36, 28, 255) : vis::kCell;
        dl->AddRectFilled(boxMin, boxMax, bg, 4.0f);
        dl->AddRect(boxMin, boxMax, f.selected ? vis::kAccent : vis::kLineHi, 4.0f, 0, f.selected ? 2.0f : 1.0f);
        if (f.selected) dl->AddRect(ImVec2(boxMin.x - 2, boxMin.y - 2), ImVec2(boxMax.x + 2, boxMax.y + 2), vis::kAccentDim, 5.0f, 0, 2.0f);
    }
    // C5 (approved mockup c5_channel, variant B): a short cell (a panel with two rows of knobs) puts the knob at the left and
    // the value at its right, so the knob gets the whole height under the caption instead of a sliver between two lines.
    if (compact) {
        const float d = std::min(p1.y - boxMin.y - 1.0f, (p1.x - p0.x) * 0.42f);
        const float ky = f.beside ? boxMin.y + std::max(0.0f, (p1.y - boxMin.y - d) * 0.5f) : boxMin.y;
        const ImVec2 ka(p0.x + 2.0f, ky), kb(p0.x + 2.0f + d, ky + d);
        vis::DrawKnob(dl, ka, kb, std::clamp(f.norm, 0.0f, 1.0f), f.selected, f.hovered, f.active, f.dim);
        ParamCellCenteredText(dl, ImVec2(kb.x + 4.0f, ka.y), ImVec2(p1.x, kb.y), valueText, kParamValueCol, true);
    } else if (!discrete) {   // C5 (approved mockup): a value is a rotary knob with an amber arc, not a filled tile (a tile read as a lit button)
        vis::DrawKnob(dl, boxMin, boxMax, std::clamp(f.norm, 0.0f, 1.0f), f.selected, f.hovered, f.active, f.dim);
    }

    if (discrete) {
        ParamCellCenteredText(dl, boxMin, boxMax, valueText, f.dim ? IM_COL32(120, 124, 138, 255) : vis::kText);
    } else if (!compact) {
        ParamCellCenteredText(dl, ImVec2(p0.x, boxMax.y + 2.0f), p1, valueText, kParamValueCol);
    }
}

// The frame around a four; `lit` = the colour when the Launchkey's knobs are on it now (0 = they are not).
inline void DrawFourFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 lit = 0) {
    dl->AddRectFilled(a, b, vis::kInset, 5.0f);
    dl->AddRect(a, b, lit ? lit : vis::kLine, 5.0f, 0, lit ? 2.0f : 1.0f);
}

} // namespace t8::desktop
