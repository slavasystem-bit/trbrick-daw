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
#include <algorithm>
#include <cmath>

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
// The four knobs under the fingers (circle, square, triangle, diamond), the colours of the approved 4-knob design; then the marks of the
// tabs EQ, AUTO, CHORDS. A tab of the sound block has the colour of its place in the row (SoundBlock.h).
inline constexpr ImU32 kKnobMark[7] = {IM_COL32(255, 90, 77, 255), IM_COL32(246, 185, 59, 255), IM_COL32(95, 208, 122, 255), IM_COL32(76, 195, 245, 255),
                                       kViolet, IM_COL32(255, 154, 74, 255), IM_COL32(226, 120, 222, 255)};
constexpr ImU32 kText      = IM_COL32(236, 237, 242, 255);
constexpr ImU32 kTextDim   = IM_COL32(142, 146, 163, 255);
constexpr ImU32 kInkOnLit  = IM_COL32(18, 20, 26, 225);   // dark marks printed on a lit step cell (badges, the step condition)
constexpr ImU32 kHeading   = kTextDim;
// C5: the transport display (an LCD in the tab row)
constexpr ImU32 kLcdBg     = IM_COL32(11, 14, 13, 255);
constexpr ImU32 kLcdLine   = IM_COL32(43, 58, 51, 255);
constexpr ImU32 kLcdText   = IM_COL32(159, 245, 220, 255);
constexpr ImU32 kLcdDim    = IM_COL32(91, 143, 128, 255);
// MIDI LEARN (approved mockup midi_learn): blue = can be learned / learned from the Launchkey; amber = waiting for a knob
constexpr ImU32 kLearn       = IM_COL32(90, 160, 255, 255);
constexpr ImU32 kLearnLine   = IM_COL32(90, 160, 255, 150);
constexpr ImU32 kLearnTint   = IM_COL32(70, 140, 255, 40);
constexpr ImU32 kLearnOn     = IM_COL32(29, 79, 143, 255);    // the lit MIDI MAP button
constexpr ImU32 kLearnInk    = IM_COL32(13, 26, 44, 255);     // dark text on a blue / amber tag
// The Launchkey screen editor: the device's black screen, its frame, its white dots; LIVE ON THE LAUNCHKEY
constexpr ImU32 kOledBg     = IM_COL32(0, 0, 0, 255);
constexpr ImU32 kOledFrame  = IM_COL32(60, 64, 76, 255);
constexpr ImU32 kOledDot    = IM_COL32(236, 240, 246, 255);
constexpr ImU32 kOledBand   = IM_COL32(120, 124, 136, 90);    // MY DRAWING: where the program writes name and value
constexpr ImU32 kLiveOn     = IM_COL32(94, 209, 122, 255);
constexpr ImU32 kArmedTint   = IM_COL32(240, 184, 74, 46);
constexpr ImU32 kDangerBtn   = IM_COL32(74, 33, 33, 255);     // a button that forgets things (RESET ALL)
constexpr ImU32 kDangerBtnHi = IM_COL32(102, 43, 43, 255);
// A Launchkey pad's own colour 1..8 in MIDI Map > PAD PAGES (the palette entries LaunchkeyDaw lights): red, orange, yellow, green,
// blue, purple, pink, white.
inline ImU32 PadSwatch(int colour) {
    static const ImU32 k[8] = {IM_COL32(232, 76, 60, 255), IM_COL32(242, 150, 50, 255), IM_COL32(236, 224, 80, 255), IM_COL32(80, 200, 110, 255),
                               IM_COL32(70, 140, 240, 255), IM_COL32(160, 110, 240, 255), IM_COL32(240, 120, 184, 255), IM_COL32(230, 232, 238, 255)};
    return k[(colour < 1 ? 1 : colour > 8 ? 8 : colour) - 1];
}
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

// C5: the one knob look (instrument cells, MASTER FX, MIX LAB ...): a 270-degree track, the value as an amber arc from the left
// stop, a dark cap with a light pointer. Drawn into [a, b] (the largest circle that fits, centred).
inline void DrawKnob(ImDrawList* dl, ImVec2 a, ImVec2 b, float norm, bool selected, bool hovered, bool active, bool dim) {
    const float r = std::max(4.0f, std::min(b.x - a.x, b.y - a.y) * 0.5f - 1.0f);
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    constexpr float kA0 = 2.356194f, kSweep = 4.712389f;            // 135 degrees (lower left) .. +270 degrees (lower right)
    const float arcR = r - 2.0f, th = std::max(2.0f, r * 0.16f);
    dl->PathArcTo(c, arcR, kA0, kA0 + kSweep, 32);
    dl->PathStroke(kLine, 0, th + 1.0f);   // the unlit track shows the whole range
    if (norm > 0.002f) {
        dl->PathArcTo(c, arcR, kA0, kA0 + kSweep * norm, 32);
        dl->PathStroke(dim ? IM_COL32(120, 90, 50, 255) : (active ? kAccentHi : kAccent), 0, th);
    }
    const float capR = arcR - th - 1.5f;
    dl->AddCircleFilled(c, capR, active ? IM_COL32(58, 62, 76, 255) : (hovered ? IM_COL32(52, 56, 70, 255) : IM_COL32(44, 47, 59, 255)), 24);
    dl->AddCircle(c, capR, selected ? kAccent : kLineHi, 24, selected ? 2.0f : 1.0f);
    const float ang = kA0 + kSweep * norm;
    const ImVec2 dir(std::cos(ang), std::sin(ang));
    dl->AddLine(ImVec2(c.x + dir.x * capR * 0.25f, c.y + dir.y * capR * 0.25f), ImVec2(c.x + dir.x * capR * 0.92f, c.y + dir.y * capR * 0.92f),
                dim ? kTextDim : kText, std::max(1.5f, r * 0.10f));
    if (selected) dl->AddCircle(c, r + 1.5f, kAccentDim, 32, 2.0f);
}

// C5: the one level meter (instrument panel, sequencer rows): `peak` is the linear peak (1.0 = full scale). Teal while safe,
// amber from -6 dB, red from -1 dB; at or over full scale the whole bar is red (clip).
inline void DrawMeter(ImDrawList* dl, ImVec2 a, ImVec2 b, float peak, bool vertical = false) {
    dl->AddRectFilled(a, b, kInset, 2.0f);
    const float p = std::clamp(peak, 0.0f, 1.0f);
    if (p > 0.001f) {
        const ImU32 col = peak >= 1.0f ? kDanger : p >= 0.89f ? kDanger : p >= 0.5f ? kAccent : kPlaying;
        if (vertical) dl->AddRectFilled(ImVec2(a.x, b.y - (b.y - a.y) * p), b, col, 2.0f);
        else dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * p, b.y), col, 2.0f);
    }
    dl->AddRect(a, b, kLine, 2.0f);
}

// C5: the playing step, the same in every grid: a light wash over the cell and a white frame (brighter on a lit step).
inline void DrawPlayhead(ImDrawList* dl, ImVec2 a, ImVec2 b, bool lit, float round = 4.0f) {
    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, lit ? 90 : 34), round);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, 240), round, 0, 2.0f);
}

// C5: an instrument panel reads as one device: a slightly lighter band behind its title row, with a line under it.
inline void DrawDeviceBand(ImDrawList* dl, float x0, float x1, float y0, float y1) {
    dl->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 14), IM_COL32(255, 255, 255, 14), IM_COL32(255, 255, 255, 4), IM_COL32(255, 255, 255, 4));
    dl->AddLine(ImVec2(x0, y1), ImVec2(x1, y1), kLine, 1.0f);
}

} // namespace t8::desktop::vis

namespace vis = t8::desktop::vis;
