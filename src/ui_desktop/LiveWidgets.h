#pragma once
// Small hand-drawn widgets shared by the LIVE screen: name prompt, toggle buttons, name button.
// (The fader that used to live here is ValueField with BarSpec, see ValueField.h.)
#include "imgui.h"
#include "Visual.h"
#include "MidiLearn.h"
#include <algorithm>

namespace t8::desktop {

// Small modal-ish "type a name" popup. Open it with ImGui::OpenPopup(popupId)
// in the same ID scope; call this every frame right after. Returns true on
// the frame the user confirms (Enter or SAVE) with a non-empty name.
inline bool NamePrompt(const char* popupId, char* buf, size_t bufSize, const char* title, const char* confirmLabel = "SAVE") {
    bool confirmed = false;
    if (ImGui::BeginPopup(popupId)) {
        ImGui::TextDisabled("%s", title);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(220);
        bool enter = ImGui::InputText("##name", buf, bufSize, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0, 6);
        bool click = ImGui::Button(confirmLabel);
        if ((enter || click) && buf[0] != '\0') { confirmed = true; ImGui::CloseCurrentPopup(); }
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();   // Esc = cancel, like every window that asks
        ImGui::EndPopup();
    }
    return confirmed;
}

// A button with a persistent ON look. Every toggle in the LIVE screen goes
// through this so a lit button (mute, solo, stutter, chain, tabs ...) keeps
// its colour while it is hovered or pressed -- pushing only ImGuiCol_Button
// lets the hover/active colours replace it, which reads as "went dark".
struct ToggleColors {
    ImVec4 on = ImVec4(0.36f, 0.25f, 0.09f, 1.0f);       // one look of "on" (mockup one_look_controls): dark amber; bright amber = an action (THROW ONTO THE TRACK)
    ImVec4 off = ImVec4(0.15f, 0.16f, 0.20f, 1.0f);
    ImVec4 textOn = ImVec4(1.0f, 0.86f, 0.62f, 1.0f);
    ImVec4 textOff = ImVec4(0.91f, 0.91f, 0.93f, 1.0f);
    bool view = false;   // a choice between views, not a switch: never learned from the Launchkey (ToggleTab)
};
inline ImVec4 ToggleLighten(ImVec4 c, float a) {
    return ImVec4(std::min(1.0f, c.x + a), std::min(1.0f, c.y + a), std::min(1.0f, c.z + a), c.w);
}
// `learnable`: MIDI LEARN part 2 (MidiLearn.h) - a Launchkey pad can press it. A tab look (ToggleTab: a choice between views) is
// never learned: in MIDI MAP mode tabs still switch, so a knob on another tab can be reached.
inline bool ToggleButton(const char* label, bool on, ImVec2 size = ImVec2(0, 0), const ToggleColors& tc = ToggleColors(), bool learnable = true) {
    ImVec4 base = on ? tc.on : tc.off;
    ImGui::PushStyleColor(ImGuiCol_Button, base);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ToggleLighten(base, on ? 0.07f : 0.07f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ToggleLighten(base, on ? -0.06f : 0.14f));
    ImGui::PushStyleColor(ImGuiCol_Text, on ? tc.textOn : tc.textOff);
    bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    if (learnable && !tc.view) pressed = midilearn::Button(label, pressed);
    return pressed;
}
inline ToggleColors ToggleRed() { ToggleColors c; c.on = ImVec4(0.82f, 0.29f, 0.29f, 1.0f); c.textOn = ImVec4(1, 1, 1, 1); return c; }
// C5: teal only for "sounding / playing now" (PLAY, a FILL or RISER that is queued or playing). Everything that is merely
// switched on uses the default dark amber look; a choice between views looks the same and uses ToggleTab() (not learnable).
inline ToggleColors TogglePlaying() { ToggleColors c; c.on = vis::kPlayingV; c.textOn = vis::kTextOnV; return c; }
inline ToggleColors ToggleTab() { ToggleColors c; c.view = true; return c; }

// The one arrow button (mockup one_look_controls): a triangle, never the letters < >. `id` starts with ##; size 0 = the frame height.
inline bool ArrowKey(const char* id, ImGuiDir dir, ImVec2 size = ImVec2(0, 0)) {
    if (size.x <= 0.0f) size.x = ImGui::GetFrameHeight();
    if (size.y <= 0.0f) size.y = ImGui::GetFrameHeight();
    const bool hit = ImGui::Button(id, size);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float k = std::min(size.y * 0.22f, 7.0f), s = dir == ImGuiDir_Left || dir == ImGuiDir_Up ? -1.0f : 1.0f;
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);   // follows BeginDisabled
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (dir == ImGuiDir_Left || dir == ImGuiDir_Right) dl->AddTriangleFilled(ImVec2(c.x + s * k * 0.85f, c.y), ImVec2(c.x - s * k * 0.75f, c.y - k), ImVec2(c.x - s * k * 0.75f, c.y + k), col);
    else dl->AddTriangleFilled(ImVec2(c.x, c.y + s * k * 0.85f), ImVec2(c.x - k, c.y - s * k * 0.75f), ImVec2(c.x + k, c.y - s * k * 0.75f), col);
    return hit;
}

// The one close button: a drawn cross at the right end of a window's title row.
inline constexpr float kCloseW = 26.0f;
inline bool CloseKey(const char* id, float w = kCloseW, float h = 0.0f) {
    const bool hit = ImGui::Button(id, ImVec2(w, h));
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), col, 1.8f);
    dl->AddLine(ImVec2(c.x + 4.5f, c.y - 4.5f), ImVec2(c.x - 4.5f, c.y + 4.5f), col, 1.8f);
    return hit;
}

// The small triangle at the right of everything that opens a list.
inline void DrawListMark(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
    const float cy = (p0.y + p1.y) * 0.5f;
    dl->AddTriangleFilled(ImVec2(p1.x - 14, cy - 2), ImVec2(p1.x - 6, cy - 2), ImVec2(p1.x - 10, cy + 3), vis::kTextDim);
}


// the wide "current name" button of the KIT / BEAT rows (opens a browser window), same look as the PRESET button
inline bool NameButton(const char* id, float w, const std::string& label, ImU32 dot) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(p0, p1, hov ? vis::kCellHover : vis::kCell, 4.0f);
    dl->AddRect(p0, p1, hov ? vis::kAccent : vis::kLineHi, 4.0f);
    dl->AddCircleFilled(ImVec2(p0.x + 10, p0.y + h * 0.5f), 3.5f, dot);
    ImGui::PushClipRect(ImVec2(p0.x + 20, p0.y), ImVec2(p1.x - 16, p1.y), true);
    dl->AddText(ImVec2(p0.x + 20, p0.y + (h - ImGui::GetTextLineHeight()) * 0.5f), vis::kText, label.c_str());
    ImGui::PopClipRect();
    DrawListMark(dl, p0, p1);
    return clicked;
}

} // namespace t8::desktop
