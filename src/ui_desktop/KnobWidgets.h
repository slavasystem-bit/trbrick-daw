#pragma once
// KnobAbsolute: one knob of a panel that is not the instrument block (MASTER FX, SIDECHAIN), for a value whose whole range is known.
// It is a ValueField in the look every parameter has (CellFace.h: caption on top, the knob, its value at the right), so it follows
// every rule of Interaction.h: drag from where it is, Shift finer, Option+click = `def`, wheel or Up / Down over it = a step,
// double-click = type the number.
#include "imgui.h"
#include "InfoLine.h"
#include "Visual.h"
#include "ValueField.h"
#include "MidiLearn.h"
#include <algorithm>

namespace t8::desktop {

// `text`: the value as it is shown. Returns the new value; the caller pushes the undo. `scale`: what the tip and the typed number are
// in (100 = a 0..1 value in percent, 1000 = seconds in ms). `mark`: its place in a four the Launchkey turns, -1 = none.
inline float KnobAbsolute(const char* id, const char* caption, const char* text, float value, float minV, float maxV, const char* tooltipFmt, ImVec2 size,
                          float def, float scale = 1.0f, int mark = -1, bool enabled = true) {
    ValueSpec sp = CellSpec(caption, minV, maxV, def, size.y);
    sp.text = text; sp.mark = mark;
    sp.scale = scale;   // typed and shown as the knob's text shows it: a 0..1 value as percent (100), seconds as ms (1000)
    sp.fmt = scale >= 100.0f || maxV - minV >= 20.0f ? "%.0f" : "%.2f";
    float v = value;
    ValueField(id, &v, sp, size.x, enabled);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ValueTip(tooltipFmt, v * scale);
    return v;
}

} // namespace t8::desktop
