#pragma once
// One selectable parameter cell for the LIVE screen's context block: a
// caption, a small value box, and the value text -- editable with the mouse and the arrow keys.
//
// Interaction (the same for every parameter, whatever it edits):
//   - click           -> selects the cell (the caller keeps the selection index;
//                        arrow LEFT/RIGHT move it). UP/DOWN change the cell under
//                        the mouse while the mouse is on it (C3), else the selected
//                        cell -- see ContextPanel.cpp
//   - drag up / down  -> changes the value; reported as integer `steps`
//                        (pxPerStep pixels of drag per step) so patch params
//                        (AdjustPatchParam-style +1/-1) and float params
//                        (value += steps * stepSize) share one code path
//   - discrete cells  -> (norm < 0) a plain click cycles +1, right-click -1,
//                        for on/off, enum and list-like values
//   - C3 (UI-2): the same modifiers as every ValueField (Interaction.h): Shift while dragging = finer (x0.1),
//                Option(Alt)+click = `reset` (the caller puts the default back; that press does not drag), and the
//                gestures are named in the info line on hover.
// Continuous cells (norm in 0..1) draw a proportional fill like KnobAbsolute
// in KnobWidgets.h; that file's knobs stay for FxPanel.
#include "imgui.h"
#include "Visual.h"
#include "SoundBlock.h"
#include "Interaction.h"
#include "InfoLine.h"
#include "MidiLearn.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace t8::desktop {

struct ParamCellResult {
    bool clicked = false;     // left press landed on the cell (select it)
    bool activated = false;   // a drag gesture just started (push undo once here)
    int steps = 0;            // net +/- steps from drag, or +1/-1 from a click on a discrete cell
    bool reset = false;       // C3 (UI-2): Option(Alt)+click: put the default back (no steps this press)
    bool hovered = false;     // C3: the mouse is on the cell (the caller sends Up / Down to it while it stays there)
};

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

// How the next cell is drawn (used up by it): `mark` = its place in a four (SoundBlock.h; -1 = none), `beside` = always the knob at the
// left and the value at its right, whatever the height (the sound block looks the same on the Mac and on the touch screen).
struct ParamCellStyle { int mark = -1; bool beside = false; };
inline ParamCellStyle& NextCellStyle() { static ParamCellStyle s; return s; }

inline ParamCellResult ParamCell(const char* id, const char* caption, const char* valueText,
                                 float norm, bool selected, float* accumPx, float pxPerStep,
                                 ImVec2 size, bool dim = false) {
    ParamCellResult res;
    const ParamCellStyle style = NextCellStyle();
    NextCellStyle() = ParamCellStyle{};
    ImGui::PushID(id);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##cell", size);
    ImVec2 p1(p0.x + size.x, p0.y + size.y);
    bool active = ImGui::IsItemActive();
    bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float lineH = ImGui::GetTextLineHeight();
    ImVec2 capMax(p1.x, p0.y + lineH + 2.0f);
    ImVec2 boxMin(p0.x, capMax.y + 1.0f);
    bool discrete = norm < 0.0f;
    ImVec2 boxMax(p1.x, discrete ? p1.y : p1.y - lineH - 3.0f);
    const bool compact = !discrete && (style.beside || (boxMax.y - boxMin.y) < 26.0f);   // see the knob drawing below
    if (discrete && style.beside) {   // a choice keeps the height of a button, in the middle of the room under the caption
        const float room = p1.y - boxMin.y, bh = std::min(room, lineH + 14.0f);
        boxMin.y += (room - bh) * 0.5f;
        boxMax.y = boxMin.y + bh;
    }

    ImVec2 capMin = p0;
    if (style.mark >= 0) {
        DrawKnobMark(dl, style.mark, ImVec2(p0.x + 5.5f, p0.y + lineH * 0.5f + 1.0f), 4.2f, dim ? (vis::kKnobMark[style.mark] & 0x00FFFFFF) | (110u << 24) : vis::kKnobMark[style.mark]);
        capMin.x += 15.0f;
    }
    ParamCellCenteredText(dl, capMin, capMax, caption,
                          selected ? vis::kAccentHi : (dim ? IM_COL32(95, 99, 112, 255) : vis::kTextDim), compact || style.mark >= 0);

    if (discrete) {   // a choice (ON / OFF, SINE / SAW ...): a small button-like box, as before
        ImU32 bg = active ? IM_COL32(40, 36, 28, 255) : vis::kCell;
        dl->AddRectFilled(boxMin, boxMax, bg, 4.0f);
        dl->AddRect(boxMin, boxMax, selected ? vis::kAccent : vis::kLineHi, 4.0f, 0, selected ? 2.0f : 1.0f);
        if (selected) dl->AddRect(ImVec2(boxMin.x - 2, boxMin.y - 2), ImVec2(boxMax.x + 2, boxMax.y + 2), vis::kAccentDim, 5.0f, 0, 2.0f);
    }
    // C5 (approved mockup c5_channel, variant B): a short cell (a panel with two rows of knobs) puts the knob at the left and
    // the value at its right, so the knob gets the whole height under the caption instead of a sliver between two lines.
    if (compact) {
        const float d = std::min(p1.y - boxMin.y - 1.0f, (p1.x - p0.x) * 0.42f);
        const float ky = style.beside ? boxMin.y + std::max(0.0f, (p1.y - boxMin.y - d) * 0.5f) : boxMin.y;
        const ImVec2 ka(p0.x + 2.0f, ky), kb(p0.x + 2.0f + d, ky + d);
        vis::DrawKnob(dl, ka, kb, std::clamp(norm, 0.0f, 1.0f), selected, hovered, active, dim);
        ParamCellCenteredText(dl, ImVec2(kb.x + 4.0f, ka.y), ImVec2(p1.x, kb.y), valueText, kParamValueCol, true);
    } else if (!discrete) {   // C5 (approved mockup): a value is a rotary knob with an amber arc, not a filled tile (a tile read as a lit button)
        vis::DrawKnob(dl, boxMin, boxMax, std::clamp(norm, 0.0f, 1.0f), selected, hovered, active, dim);
    }

    if (discrete) {
        ParamCellCenteredText(dl, boxMin, boxMax, valueText, dim ? IM_COL32(120, 124, 138, 255) : vis::kText);
    } else if (!compact) {
        ParamCellCenteredText(dl, ImVec2(p0.x, boxMax.y + 2.0f), p1, valueText, kParamValueCol);
    }

    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID kSkip = ImGui::GetID("skip");
    if (ImGui::IsItemActivated()) {
        res.clicked = true;
        if (interaction::IsReset()) { res.reset = true; st->SetInt(kSkip, 1); }   // Option+click: the default, and this press does not drag
        else { res.activated = true; st->SetInt(kSkip, 0); }
    }
    const bool skip = st->GetInt(kSkip, 0) != 0;
    res.hovered = hovered;
    if (active && !skip) {
        *accumPx -= ImGui::GetIO().MouseDelta.y * (interaction::IsFine() ? interaction::kFineFactor : 1.0f);   // Shift = finer
        while (*accumPx >= pxPerStep) { res.steps++; *accumPx -= pxPerStep; }
        while (*accumPx <= -pxPerStep) { res.steps--; *accumPx += pxPerStep; }
    } else {
        *accumPx = 0.0f;
    }
    if (hovered || active) {
        if (valueText && *valueText) HintValue(caption, valueText);   // C5: big readout at the left of the info line
        HintGestures(discrete ? "Click: next   Right-click: back   Drag: scrub   Up / Down: change   Left / Right: next cell"
                              : "Drag up / down: change   Shift: finer   Option+click: default   Up / Down: change (Shift: finer)   Left / Right: next cell");
    }
    if (discrete && !skip) {
        // A click that never turned into a drag cycles forward; a right
        // click cycles back. (Drag on a discrete cell still steps, so an
        // enum can be scrubbed.)
        if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
            std::fabs(ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y) < 3.0f && res.steps == 0) {
            res.steps = 1;
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { res.clicked = true; res.steps = -1; }
    }
    {   // MIDI LEARN (MidiLearn.h): the cell reports itself; a learned Launchkey knob turns it like a drag (a list: 3 detents a step)
        midilearn::Ctx& lc = midilearn::C();
        const std::string key = lc.nextKey.empty() ? std::string("c:") + id : lc.nextKey;
        lc.nextKey.clear();
        bool newGesture = false;
        const int d = midilearn::Item(key, caption ? caption : "", valueText ? valueText : "", !discrete, &newGesture);
        midilearn::Overlay(key, p0, p1);
        if (midilearn::On()) {   // MIDI MAP mode: a click picks the cell, it changes nothing
            res.activated = false; res.reset = false; res.steps = 0;
        } else if (d != 0) {
            int add = d;
            if (discrete) {
                const ImGuiID kMl = ImGui::GetID("mlacc");
                const int acc = st->GetInt(kMl, 0) + d;
                add = acc / 3;
                st->SetInt(kMl, acc - add * 3);
            }
            res.steps += add;
            if (newGesture) res.activated = true;
        }
    }
    ImGui::PopID();
    return res;
}

} // namespace t8::desktop
