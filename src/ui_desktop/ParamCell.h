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
#include "CellFace.h"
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

    const bool discrete = norm < 0.0f;
    CellFace face; face.norm = norm; face.mark = style.mark; face.beside = style.beside; face.selected = selected; face.hovered = hovered; face.active = active; face.dim = dim;
    DrawCellFace(dl, p0, p1, caption, valueText, face);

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
