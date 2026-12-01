#pragma once
// The one place where the program explains itself (U2, v44.17): an info line at the bottom of the window. Whatever is under
// the mouse says what it does there; the gestures that work on it come after it (like Quick Help in Logic, Info View in
// Live). No pop-up tooltips: a tooltip hides what is next to it and appears late.
//
//   if (ImGui::IsItemHovered()) Hint("What this does.");      // printf-style; call it where a SetTooltip would have been
//   ValueTip("%d bar%s", n, n == 1 ? "" : "s");               // only for the number that follows a drag (a value bubble)
//
// ValueField reports its own gestures (HintGestures) so a field with no text still explains how to use it.
#include "imgui.h"
#include "Visual.h"
#include <algorithm>
#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace t8::desktop {
namespace info_detail {
struct State {
    std::string text, gestures;
    int textFrame = -1, gestFrame = -1;
    std::string heldText, heldGest;
    double heldAt = -100.0;
    std::string caption, value, heldCaption, heldValue;   // C5: the big readout of the knob under the mouse
    int valueFrame = -1;
};
inline State& St() { static State s; return s; }
inline std::string Flatten(const char* in) {   // line breaks become spaces; the info line wraps by itself
    std::string o;
    for (const char* p = in; *p; ++p) {
        if (*p == '\n') { if (!o.empty() && o.back() != ' ') o += "  "; }
        else o += *p;
    }
    return o;
}
} // namespace info_detail

inline void Hint(const char* fmt, ...) {
    char buf[768];
    va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    info_detail::State& s = info_detail::St();
    s.text = info_detail::Flatten(buf);
    s.textFrame = ImGui::GetFrameCount();
}
inline void HintGestures(const char* gestures) {
    info_detail::State& s = info_detail::St();
    s.gestures = gestures;
    s.gestFrame = ImGui::GetFrameCount();
}
// C5 (groovebox principle "big values"): the knob or cell under the mouse (or being turned) shows its name and value large at
// the left of the info line, like the value screen of a hardware instrument. The hint text moves right to make room.
inline void HintValue(const char* caption, const char* value) {
    info_detail::State& s = info_detail::St();
    s.caption = caption ? caption : "";
    s.value = value ? value : "";
    s.valueFrame = ImGui::GetFrameCount();
}
// C5 (audit UI-13): a panel's "how to use it" sentence lives in the info line, not on the screen. It speaks while the mouse is
// over [a, b] and no control has said anything this frame (a control's own Hint wins, whether it is drawn before or after).
// A hovered control with no Hint of its own (a step cell, the groove picture) lets the area speak: its gestures live here.
inline void AreaHint(ImVec2 a, ImVec2 b, const char* fmt, ...) {
    if (!ImGui::IsMouseHoveringRect(a, b, false) || !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) return;
    info_detail::State& s = info_detail::St();
    if (s.textFrame == ImGui::GetFrameCount()) return;
    char buf[768];
    va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    s.text = info_detail::Flatten(buf);
    s.textFrame = ImGui::GetFrameCount();
}
// The same for the whole current window (child windows included).
inline void WindowHint(const char* text) {
    if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) return;
    const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    AreaHint(p, ImVec2(p.x + sz.x, p.y + sz.y), "%s", text);
}
// A short value bubble that follows the mouse while a drag is going (the one thing a tooltip is still good for).
inline void ValueTip(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); ImGui::SetTooltipV(fmt, ap); va_end(ap);
}

constexpr float kInfoLineHeight = 40.0f;

// Draws the line into the rectangle [a, b]. Call once per frame, after everything else has had its chance to call Hint().
inline void DrawInfoLine(ImDrawList* dl, ImVec2 a, ImVec2 b, double now) {
    info_detail::State& s = info_detail::St();
    const int f = ImGui::GetFrameCount();
    // a hint set by a window drawn after this call (a browser) is picked up one frame later: accept the last two frames
    std::string text = s.textFrame >= f - 1 ? s.text : std::string();
    std::string gest = s.gestFrame >= f - 1 ? s.gestures : std::string();
    std::string cap = s.valueFrame >= f - 1 ? s.caption : std::string();
    std::string val = s.valueFrame >= f - 1 ? s.value : std::string();
    if (!text.empty() || !gest.empty() || !val.empty()) {
        s.heldText = text; s.heldGest = gest; s.heldCaption = cap; s.heldValue = val; s.heldAt = now;
    } else if (now - s.heldAt < 0.25) {   // no flicker while the mouse crosses a gap
        text = s.heldText; gest = s.heldGest; cap = s.heldCaption; val = s.heldValue;
    }
    const bool idle = text.empty() && gest.empty();
    if (idle) text = "Point at anything to see what it does here.   ?  all gestures   Space  play / stop   Cmd+Z  undo   Shift+Cmd+Z  redo";

    dl->AddRectFilled(a, b, vis::kInset, 4.0f);
    dl->AddRect(a, b, vis::kLine, 4.0f);
    float pad = 10.0f;
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize(), lh = ImGui::GetTextLineHeight();
    if (!val.empty()) {   // big readout: small caption on top, large value under it, a divider, then the hint
        const float capFs = vis::kMinTextPt, bigFs = std::min(22.0f, (b.y - a.y) - capFs - 6.0f);
        const ImVec2 capSz = font->CalcTextSizeA(capFs, FLT_MAX, 0.0f, cap.c_str());
        const ImVec2 valSz = font->CalcTextSizeA(bigFs, FLT_MAX, 0.0f, val.c_str());
        const float boxW = std::max({capSz.x, valSz.x, 64.0f});
        const float y0 = a.y + ((b.y - a.y) - (capSz.y + valSz.y - 2.0f)) * 0.5f;
        dl->AddText(font, capFs, ImVec2(a.x + pad, y0), vis::kTextDim, cap.c_str());
        dl->AddText(font, bigFs, ImVec2(a.x + pad, y0 + capSz.y - 2.0f), vis::kAccentHi, val.c_str());
        const float dx = a.x + pad + boxW + 10.0f;
        dl->AddLine(ImVec2(dx, a.y + 6.0f), ImVec2(dx, b.y - 6.0f), vis::kLine);
        pad = dx - a.x + 10.0f;
    }
    const float wrapW = (b.x - a.x) - pad - 10.0f;
    const float maxH = (b.y - a.y) - 6.0f;
    // shorten what does not fit in the room (never spill out of the line)
    while (!text.empty() && ImGui::CalcTextSize(text.c_str(), nullptr, false, wrapW).y > maxH + 0.5f) {
        text.resize(text.size() > 12 ? text.size() - 10 : 0);
        text += "...";
        if (text.size() <= 3) break;
    }
    const float th = text.empty() ? 0.0f : ImGui::CalcTextSize(text.c_str(), nullptr, false, wrapW).y;
    const bool twoLines = !gest.empty() && th + lh <= maxH + 0.5f && !idle;
    const float total = th + (twoLines ? lh : 0.0f);
    float y = a.y + ((b.y - a.y) - total) * 0.5f;
    if (!text.empty()) dl->AddText(font, fs, ImVec2(a.x + pad, y), idle ? vis::kTextDim : vis::kText, text.c_str(), nullptr, wrapW);
    if (twoLines) dl->AddText(font, fs, ImVec2(a.x + pad, y + th), vis::kAccent, gest.c_str(), nullptr, wrapW);
}

} // namespace t8::desktop
