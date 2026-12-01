#pragma once
// One visual system for every desktop panel: named colour / metric tokens
// instead of scattered IM_COL32 literals. The ImGui style colours in
// DesktopTheme.cpp use the same palette (amber accent on a cool charcoal
// ground); anything custom-drawn with ImDrawList should take its colours from
// here so a palette tweak is a one-file change.
// C5 colour roles: one colour, one meaning, on every tab. Use the role names (kOn, kPlaying ...) in new code.
//   amber   kOn       = "on / selected / primary action"
//   teal    kPlaying  = "this is sounding / playing now" (transport PLAY, a scene that plays or is about to)
//   violet  kChord    = chords (chord track, CHORD LAB)
//   red     kDanger   = record / clip / overload / destructive
//   grey    kHeading  = section headings and captions (never amber: amber is a state, a heading is not)
#include "imgui.h"

namespace t8::desktop::vis {

// -- hues ---------------------------------------------------------------
constexpr ImU32 kAccent    = IM_COL32(242, 163, 61, 255);
constexpr ImU32 kAccentHi  = IM_COL32(255, 196, 122, 255);
constexpr ImU32 kAccentDim = IM_COL32(242, 163, 61, 90);
constexpr ImU32 kAccentGlow= IM_COL32(242, 163, 61, 26);
constexpr ImU32 kTeal      = IM_COL32(95, 225, 201, 255);
constexpr ImU32 kViolet    = IM_COL32(178, 140, 242, 255);
constexpr ImU32 kRed       = IM_COL32(232, 76, 76, 255);
// -- roles (C5) -------------------------------------------------------------
constexpr ImU32 kOn        = kAccent;
constexpr ImU32 kPlaying   = kTeal;
constexpr ImU32 kChord     = kViolet;
constexpr ImU32 kDanger    = kRed;
// -- text ---------------------------------------------------------------
constexpr ImU32 kText      = IM_COL32(236, 237, 242, 255);
constexpr ImU32 kTextDim   = IM_COL32(142, 146, 163, 255);
constexpr ImU32 kHeading   = kTextDim;
// The same roles as ImVec4 for ImGui style colours (PushStyleColor, TextColored, ToggleColors).
constexpr ImVec4 V4(ImU32 c) {
    return ImVec4(static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                  static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
}
constexpr ImVec4 kOnV       = V4(kOn);
constexpr ImVec4 kPlayingV  = V4(kPlaying);
constexpr ImVec4 kChordV    = V4(kChord);
constexpr ImVec4 kDangerV   = V4(kDanger);
constexpr ImVec4 kHeadingV  = V4(kHeading);
constexpr ImVec4 kTextV     = V4(kText);
constexpr ImVec4 kTextOnV   = ImVec4(0.10f, 0.07f, 0.03f, 1.0f);   // dark text on a lit amber / teal / violet button
// A section heading ("OUTPUT", "DELAY", "LANES"): grey capitals, the same on every tab.
inline void Heading(const char* text) { ImGui::TextColored(kHeadingV, "%s", text); }
// -- surfaces (dark -> light) ---------------------------------------------
constexpr ImU32 kInset     = IM_COL32(24, 26, 33, 255);    // recessed wells, graph backgrounds
constexpr ImU32 kCell      = IM_COL32(30, 32, 40, 255);    // idle buttons / step cells
constexpr ImU32 kCellHover = IM_COL32(40, 43, 55, 255);
constexpr ImU32 kLine      = IM_COL32(52, 56, 72, 255);    // separators, outlines
constexpr ImU32 kLineHi    = IM_COL32(70, 74, 90, 255);    // stronger outlines, grid emphasis
constexpr ImU32 kGrid      = IM_COL32(255, 255, 255, 14);  // faint graph grid

// -- metrics --------------------------------------------------------------
// C5 (audit UI-12): no text is drawn smaller than this (in layout points; AUTO zoom shrinks the whole window evenly on a small
// screen). A label that does not fit gets a shorter name (the full name is in the info line), it is never shrunk below this.
constexpr float kMinTextPt = 11.0f;
// Custom-drawn labels that still did not fit at kMinTextPt and had to be cut: t8_uitest fails when this is not 0 (C5 fit check).
inline int g_cutLabels = 0;
inline char g_lastCutLabel[64] = "";
constexpr float kRound     = 5.0f;   // buttons, cells
constexpr float kRoundWell = 4.0f;   // graph wells

// Recessed graph well with a faint 4-column grid; returns the inner rect via
// out-params. Used by the scope, ADSR and LFO previews so they all read alike.
inline void DrawWell(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    dl->AddRectFilled(a, b, kInset, kRoundWell);
    for (int i = 1; i < 4; ++i) {
        float x = a.x + (b.x - a.x) * i / 4.0f;
        dl->AddLine(ImVec2(x, a.y + 2.0f), ImVec2(x, b.y - 2.0f), kGrid, 1.0f);
    }
    dl->AddRect(a, b, kLine, kRoundWell);
}

} // namespace t8::desktop::vis

namespace vis = t8::desktop::vis;
