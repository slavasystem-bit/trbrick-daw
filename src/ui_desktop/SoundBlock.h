#pragma once
// The one design of the sound block (approved mockup mockups/sound_logic_4knobs/v2, sem 2026-12-22): the same tabs in the same
// order for all 12 instruments, on the Mac and on the touch screen: VOICE, FX, OSC / LFO, ENV, EQ, AUTO (and CHORDS on the chord tracks).
// The knobs of a tab stand in fours; the first four are the ones turned most, in the order of the performer's own Launchkey layout.
// Every knob of a four has a mark (circle, square, triangle, diamond) = the 1st, 2nd, 3rd, 4th knob under the fingers.
// Here: the names, the marks, the small pictures on the tabs, and which tab a cell is on. The cells are in ContextPanel.cpp.
#include "Visual.h"
#include "core/Types.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace t8::desktop {

enum SoundTab { kTabVoice, kTabFx, kTabOsc, kTabEnv, kTabEq, kTabAuto, kTabChords, kNumSoundTabs };
// The names MIDI LEARN stores and the Launchkey asks for. The third tab reads SAMPLE where a sample is the source (SoundTabLabel).
inline constexpr const char* kSoundTabNames[kNumSoundTabs] = {"VOICE", "FX", "OSC / LFO", "ENV", "EQ", "AUTO", "CHORDS"};

inline const char* SoundTabLabel(int tab, TrackType type, SynthEngineType engine) {
    if (tab == kTabOsc && type == TrackType::Drum) return "SAMPLE";   // drums have no LFO
    if (tab == kTabOsc && (type == TrackType::Sampler || engine == SynthEngineType::Sample)) return "SAMPLE / LFO";
    return kSoundTabNames[std::clamp(tab, 0, kNumSoundTabs - 1)];
}

inline bool KeyIs(const std::string& k, std::initializer_list<const char*> names) {
    for (const char* n : names) if (k == n) return true;
    return false;
}

// The tab a cell is on (its MIDI LEARN key: "c:p:CUTOFF" = a patch knob, "c:rev" = another cell), -1 = on no tab (OUTPUT) or unknown.
// Asked by the cell and not by a stored tab name, so knobs learned before the tabs changed still find their place.
inline int SoundTabOfCell(const std::string& key, TrackType type, SynthEngineType engine) {
    const bool sample = engine == SynthEngineType::Sample;
    if (key.rfind("c:p:", 0) == 0) {
        const std::string n = key.substr(4);
        if (KeyIs(n, {"CUTOFF", "RESONANCE", "ENV AMT", "FILT DECAY", "FILTER", "KEYTRACK", "DRIVE", "VOLUME", "ALGORITHM", "MOD ENV", "MOD RANGE"}) ||
            n.rfind("OP", 0) == 0) return kTabVoice;
        if (KeyIs(n, {"ATTACK", "DECAY", "SUSTAIN", "RELEASE", "GLIDE", "UNI DETUNE", "SUB LEVEL"})) return kTabEnv;
        if (sample && KeyIs(n, {"UNISON", "NOISE", "UNI SPREAD", "SUB OCT"})) return kTabEnv;
        return kTabOsc;
    }
    if (key.rfind("c:", 0) != 0) return -1;
    const std::string n = key.substr(2);
    if (KeyIs(n, {"rev", "del", "drv", "cho", "wid", "spr", "apr", "apd"})) return kTabFx;
    if (KeyIs(n, {"hpf", "hps", "lg", "lf", "mg", "mf", "mq", "hg", "hf", "eq", "eqflat"})) return kTabEq;
    if (n.rfind("arp", 0) == 0) return kTabChords;
    if (KeyIs(n, {"decay", "sattack", "seatk", "sedec", "sesus", "serel"})) return kTabEnv;
    if (KeyIs(n, {"tune", "klevel", "sfcut", "sfres", "sftype", "sfkey", "sfenv", "sfdec"})) return kTabVoice;
    if (type == TrackType::Drum && KeyIs(n, {"skey", "sgain", "stune"})) return kTabVoice;
    if (KeyIs(n, {"skey", "sgain", "stune", "sstart", "sdecay", "srev", "smode", "sroot", "sslices", "sfind", "ssens", "slay", "sbars", "spoly",
                  "sltgt", "slrate", "sldep", "slshape", "dvar"}) || n.rfind("k", 0) == 0) return kTabOsc;
    return -1;
}

// A tab asked for by name: the names of today and the ones before 2026-12-22 (old MIDI MAP files). "LAYERS" = where UNISON and NOISE are.
inline int SoundTabByName(const std::string& w, SynthEngineType engine) {
    for (int i = 0; i < kNumSoundTabs; ++i) if (w == kSoundTabNames[i]) return i;
    if (w == "LAYERS") return engine == SynthEngineType::Sample ? kTabEnv : kTabOsc;
    if (w == "FILTER") return kTabVoice;
    if (w == "OSC") return kTabOsc;
    if (w == "ENV + LFO") return kTabEnv;
    if (w == "CHANNEL") return kTabFx;
    return -1;
}

// The mark of the 1st .. 4th knob of a four; 4 .. 6 are the marks of the tabs EQ, AUTO and CHORDS.
inline void DrawKnobMark(ImDrawList* dl, int i, ImVec2 c, float r, ImU32 col) {
    switch (i) {
        case 0: dl->AddCircleFilled(c, r, col, 16); break;
        case 1: dl->AddRectFilled(ImVec2(c.x - r * 0.88f, c.y - r * 0.88f), ImVec2(c.x + r * 0.88f, c.y + r * 0.88f), col); break;
        case 2: dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y + r * 0.85f), ImVec2(c.x - r, c.y + r * 0.85f), col); break;
        case 3: dl->AddQuadFilled(ImVec2(c.x, c.y - r * 1.15f), ImVec2(c.x + r * 1.15f, c.y), ImVec2(c.x, c.y + r * 1.15f), ImVec2(c.x - r * 1.15f, c.y), col); break;
        case 4: dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, r * 0.7f); dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, r * 0.7f); break;
        case 5: { const ImVec2 p[3] = {{c.x - r, c.y + r * 0.7f}, {c.x, c.y - r * 0.7f}, {c.x + r, c.y + r * 0.7f}}; dl->AddPolyline(p, 3, col, 0, r * 0.6f); break; }
        default: for (int k = 0; k < 3; ++k) dl->AddRectFilled(ImVec2(c.x - r, c.y - r + k * r * 0.8f), ImVec2(c.x + r, c.y - r + k * r * 0.8f + r * 0.4f), col); break;
    }
}

// The small picture on a tab (not the values, only what the tab is about).
inline void DrawTabPicture(ImDrawList* dl, int tab, bool drum, bool sample, bool fm, ImVec2 a, ImVec2 b, ImU32 col) {
    const float w = b.x - a.x, h = b.y - a.y;
    auto P = [&](float x, float y) { return ImVec2(a.x + w * x, a.y + h * y); };
    auto line = [&](std::initializer_list<ImVec2> pts, float th = 1.6f) { dl->AddPolyline(pts.begin(), static_cast<int>(pts.size()), col, 0, th); };
    switch (tab) {
        case kTabVoice:
            if (drum) { for (int i = 0; i < 7; ++i) { const float x = 0.08f + i * 0.14f, d = i == 3 ? 0.5f : 0.22f; line({P(x, 0.5f - d), P(x, 0.5f + d)}, i == 3 ? 2.4f : 1.2f); } }
            else if (fm) { for (int i = 0; i < 4; ++i) { const ImVec2 p = P(0.02f + i * 0.25f, 0.28f), q(p.x + h * 0.44f, p.y + h * 0.44f); if (i == 3) dl->AddRectFilled(p, q, col); else dl->AddRect(p, q, col); } }
            else line({P(0, 0.45f), P(0.42f, 0.45f), P(0.6f, 0.08f), P(0.72f, 0.45f), P(0.95f, 1.0f)});
            break;
        case kTabFx:
            for (int i = 0; i < 5; ++i) line({P(0.06f + i * 0.2f, 0.95f), P(0.06f + i * 0.2f, 0.95f - 0.9f * std::pow(0.62f, static_cast<float>(i)))}, 2.4f);
            break;
        case kTabOsc:
            if (sample) { for (int i = 0; i < 12; ++i) { const float d = 0.5f * std::exp(-0.22f * i) * (i % 3 == 1 ? 0.7f : 1.0f), x = 0.04f + i * 0.083f; line({P(x, 0.5f - d), P(x, 0.5f + d)}); } }
            else {
                line({P(0, 0.95f), P(0.22f, 0.05f), P(0.22f, 0.95f), P(0.44f, 0.05f), P(0.44f, 0.95f)});
                ImVec2 s[13];
                for (int i = 0; i < 13; ++i) s[i] = P(0.54f + i * 0.0383f, 0.5f - 0.42f * std::sin(i / 12.0f * 6.2831853f));
                dl->AddPolyline(s, 13, col, 0, 1.6f);
            }
            break;
        case kTabEnv:
            if (drum) line({P(0.02f, 1.0f), P(0.1f, 0.0f), P(0.25f, 0.55f), P(0.5f, 0.85f), P(0.95f, 1.0f)});
            else line({P(0, 1.0f), P(0.2f, 0.0f), P(0.42f, 0.42f), P(0.72f, 0.42f), P(1.0f, 1.0f)});
            break;
        case kTabEq: line({P(0, 0.95f), P(0.12f, 0.25f), P(0.3f, 0.25f), P(0.5f, 0.75f), P(0.72f, 0.4f), P(1.0f, 0.3f)}); break;
        case kTabAuto: line({P(0, 0.85f), P(0.45f, 0.2f), P(0.62f, 0.6f), P(1.0f, 0.3f)}); break;
        default: for (int i = 0; i < 6; ++i) { const ImVec2 p = P(0.02f + i * 0.165f, 0.75f - 0.25f * (i % 4)); dl->AddRectFilled(p, ImVec2(p.x + w * 0.13f, p.y + h * 0.2f), col); } break;
    }
}

// The big picture of FX: how much of each of the first four effects (REVERB, DELAY, DRIVE, CHORUS) this instrument has, in the colours of their knobs.
inline void DrawFxPicture(ImDrawList* dl, ImVec2 a, ImVec2 b, float reverb, float delay, float drive, float chorus) {
    const float w = (b.x - a.x) / 4.0f, h = b.y - a.y, my = a.y + h * 0.5f;
    auto fade = [](ImU32 c, float k) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(std::clamp(k, 0.0f, 1.0f) * 255.0f) << 24); };
    const float base = 0.28f;   // an effect at 0 is still named by its dim picture
    {
        const ImVec2 c(a.x + w * 0.5f, my);
        for (int i = 1; i <= 4; ++i) dl->AddCircle(c, std::min(w * 0.12f, h * 0.1f) * i, fade(vis::kKnobMark[0], reverb > 0.004f ? base + 0.72f * std::clamp(reverb * 4.0f - (i - 1) * 0.8f, 0.0f, 1.0f) : base), 24, 2.0f);
    }
    for (int i = 0; i < 4; ++i) {
        const float x = a.x + w * (1.18f + i * 0.2f), hh = h * 0.36f * std::pow(0.68f, static_cast<float>(i));
        dl->AddLine(ImVec2(x, my - hh), ImVec2(x, my + hh), fade(vis::kKnobMark[1], delay > 0.004f ? base + 0.72f * std::clamp(delay * 4.0f - i * 0.8f, 0.0f, 1.0f) : base), 3.0f);
    }
    ImVec2 s[21];
    for (int i = 0; i <= 20; ++i) {   // DRIVE: a straight line that bends into a clipped one
        const float t = i / 10.0f - 1.0f, k = 1.0f + drive * 9.0f;
        s[i] = ImVec2(a.x + w * (2.5f + 0.4f * t), my - h * 0.34f * std::tanh(t * k) / std::tanh(k));
    }
    dl->AddPolyline(s, 21, fade(vis::kKnobMark[2], drive > 0.004f ? 1.0f : base), 0, 2.4f);
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i <= 20; ++i) s[i] = ImVec2(a.x + w * (3.1f + 0.8f * i / 20.0f), my + (k - 1) * h * 0.14f * (0.4f + chorus) - h * 0.08f * std::sin(i / 20.0f * 12.566f + k * 0.8f * chorus));
        dl->AddPolyline(s, 21, fade(vis::kKnobMark[3], chorus > 0.004f ? (k == 0 ? 1.0f : 0.75f) : base), 0, 2.0f);
    }
}

// The big picture of an FM sound: its four operators as they are wired (FMSynth.h); a filled one is heard, an outlined one shapes it.
inline void DrawFmPicture(ImDrawList* dl, ImVec2 a, ImVec2 b, int algorithm, ImU32 col) {
    const float w = b.x - a.x, h = b.y - a.y, r = std::min(w * 0.085f, h * 0.13f);
    ImVec2 at[4];   // operators 1 .. 4
    int to[4] = {-1, -1, -1, -1};
    switch (algorithm) {
        case 0: for (int i = 0; i < 4; ++i) at[i] = ImVec2(0.86f - 0.24f * i, 0.5f); to[3] = 2; to[2] = 1; to[1] = 0; break;               // 4 > 3 > 2 > 1
        case 1: at[0] = {0.72f, 0.28f}; at[1] = {0.28f, 0.28f}; at[2] = {0.72f, 0.72f}; at[3] = {0.28f, 0.72f}; to[1] = 0; to[3] = 2; break;   // 2 > 1, 4 > 3
        case 2: at[0] = {0.76f, 0.5f}; at[1] = {0.24f, 0.18f}; at[2] = {0.24f, 0.5f}; at[3] = {0.24f, 0.82f}; to[1] = to[2] = to[3] = 0; break; // 2, 3, 4 > 1
        default: for (int i = 0; i < 4; ++i) at[i] = ImVec2(0.14f + 0.24f * i, 0.5f); break;                                                     // all heard
    }
    for (ImVec2& p : at) p = ImVec2(a.x + w * p.x, a.y + h * p.y);
    for (int i = 0; i < 4; ++i) if (to[i] >= 0) dl->AddLine(at[i], at[to[i]], col, 2.0f);
    for (int i = 0; i < 4; ++i) {
        const ImVec2 p(at[i].x - r, at[i].y - r), q(at[i].x + r, at[i].y + r);
        dl->AddRectFilled(p, q, to[i] < 0 ? col : vis::kInset, 3.0f);
        dl->AddRect(p, q, col, 3.0f, 0, 2.0f);
        const char n[2] = {static_cast<char>('1' + i), 0};
        const ImVec2 ts = ImGui::CalcTextSize(n);
        dl->AddText(ImVec2(at[i].x - ts.x * 0.5f, at[i].y - ts.y * 0.5f), to[i] < 0 ? vis::kInkOnLit : vis::kText, n);
    }
}

// The big picture of a drum's VOICE: how far TUNE + KEY + FINE move it, on a scale of two octaves down to two octaves up.
inline void DrawPitchPicture(ImDrawList* dl, ImVec2 a, ImVec2 b, float semis) {
    const float w = b.x - a.x, h = b.y - a.y, my = a.y + h * 0.5f;
    for (int i = -4; i <= 4; ++i) {
        const float x = a.x + w * (0.5f + i * 0.105f), d = h * (i == 0 ? 0.3f : i % 2 == 0 ? 0.2f : 0.12f);
        dl->AddLine(ImVec2(x, my - d), ImVec2(x, my + d), i == 0 ? vis::kTextDim : vis::kLineHi, i == 0 ? 2.0f : 1.5f);
    }
    const float x = a.x + w * (0.5f + std::clamp(semis / 24.0f, -1.0f, 1.0f) * 0.42f);
    dl->AddRectFilled(ImVec2(x - 4.0f, my - h * 0.24f), ImVec2(x + 4.0f, my + h * 0.24f), vis::kKnobMark[0], 2.0f);
}

} // namespace t8::desktop
