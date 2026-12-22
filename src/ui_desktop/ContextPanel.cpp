#include "BrickGlyphs.h"
#include "ValueField.h"
#include "LaneWidget.h"
#include "ContextPanel.h"
#include "TrackGridMenu.h"
#include "Visual.h"
#include "Scope.h"
#include "SoundViz.h"
#include "LiveWidgets.h"
#include "SampleRow.h"
#include "SoundBlock.h"
#include "TrackStyle.h"
#include "MixerSync.h"
#include "SynthSync.h"
#include "core/SynthVoice.h"
#include "core/Persistence.h"
#include "core/ChordVoice.h"
#include "core/TrackEq.h"
#include "EqWidget.h"
#include "imgui.h"
#include "InfoLine.h"
#include "core/Scales.h"
#include "core/Chords.h"
#include "core/ChordProgressions.h"
#include "core/SynthPresets.h"
#include "core/Wavetables.h"
#include "app/SynthParams.h"
#include "app/LaunchkeyDaw.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace t8::desktop {

namespace {


// ---- patch-param presentation ------------------------------------------

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// C3 (UI-2): the defaults Option+click puts back (the values a new track / kick has)
const Mixer::TrackState& TsDef() { static const Mixer::TrackState d{}; return d; }
const KickSynthSettings& KickDef() { static const KickSynthSettings d{}; return d; }

// Shorter captions so ~19 cells (an FM patch) still fit one row.
std::string ShortName(const char* name) {
    std::string n = name;
    static const struct { const char* from; const char* to; } kMap[] = {
        {"FILT DECAY", "FLT DEC"}, {"RESONANCE", "RESO"}, {"WAVEFORM", "WAVE"}, {"WAVETABLE", "TABLE"},
        {"POSITION", "POS"}, {"ALGORITHM", "ALGO"}, {"LFO TARGET", "LFO TO"}, {"LFO RATE", "RATE"},
        {"LFO DEPTH", "DEPTH"}, {"LFO SHAPE", "SHAPE"}, {"OP1 RATIO", "RATIO 1"}, {"OP1 LEVEL", "LEVEL 1"},
        {"OP2 RATIO", "RATIO 2"}, {"OP2 LEVEL", "LEVEL 2"}, {"OP3 RATIO", "RATIO 3"}, {"OP3 LEVEL", "LEVEL 3"},
        {"OP4 RATIO", "RATIO 4"}, {"OP4 LEVEL", "LEVEL 4"},
        {"OSC2 WAVE", "OSC 2"}, {"OSC2 SEMI", "SEMI 2"}, {"OSC2 DETUNE", "FINE 2"}, {"OSC2 LEVEL", "LEVEL 2"},
        {"KEYTRACK", "KEYTRK"}, {"FILTER", "FILTER"}, {"UNI DETUNE", "DETUNE"}, {"UNI SPREAD", "UNI SPR"}, {"SUB LEVEL", "SUB"}, {"SUB OCT", "SUB OCT"}, {"PHASE SYNC", "PH.SYNC"},
        {"DRIVE", "OSC DRV"}, {"VOLUME", "PATCH V"},   // not the DRIVE of FX, not LEVEL: the sound's own
    };
    for (const auto& m : kMap) if (n == m.from) return m.to;
    return n;
}

// 0..1 fill for the continuous params; -1 for the discrete / enum ones.
float PatchNorm(const SynthPatch& p, const std::string& name) {
    if (name == "ATTACK") return std::sqrt(std::clamp(p.attack / 2.0f, 0.0f, 1.0f));
    if (name == "DECAY") return std::sqrt(std::clamp(p.decay / 2.0f, 0.0f, 1.0f));
    if (name == "RELEASE") return std::sqrt(std::clamp(p.release / 2.0f, 0.0f, 1.0f));
    if (name == "FILT DECAY") return std::sqrt(std::clamp(p.filterDecay / 2.0f, 0.0f, 1.0f));
    if (name == "SUSTAIN") return p.sustain;
    if (name == "GLIDE") return p.glideTime;
    if (name == "VOLUME") return p.volume / 2.0f;
    if (name == "LFO RATE") return (p.lfoRateHz - 0.05f) / 9.95f;
    if (name == "LFO DEPTH") return p.lfoDepth;
    if (name == "CUTOFF") return std::log(std::max(100.0f, p.cutoffHz) / 100.0f) / std::log(180.0f);
    if (name == "RESONANCE") return p.resonance / 0.99f;
    if (name == "ENV AMT") return p.envAmount;
    if (name == "POSITION") return p.wtPosition;
    if (name == "UNISON") return (p.unisonVoices - 1) / static_cast<float>(kMaxUnisonVoices - 1);
    if (name == "UNI DETUNE") return p.unisonDetune;
    if (name == "UNI SPREAD") return p.unisonSpread;
    if (name == "SUB LEVEL") return p.subLevel;
    if (name == "NOISE") return p.noiseLevel;
    if (name == "DRIVE") return p.drive;
    if (name == "DRIFT") return p.drift;
    if (name == "OSC2 LEVEL") return p.osc2Level;
    if (name == "OSC2 SEMI") return (p.osc2Semi + 24) / 48.0f;
    if (name == "OSC2 DETUNE") return (p.osc2Detune + 50) / 100.0f;
    if (name == "KEYTRACK") return p.keytrack;
    if (name == "MOD ENV") return p.fmModEnv;
    if (name == "MOD RANGE") return (p.fmIndexScale - 0.25f) / 7.75f;
    if (StartsWith(name, "OP") && name.size() >= 9) {
        int op = name[2] - '1';
        if (op >= 0 && op < 4) {
            if (name.find("RATIO") != std::string::npos) return std::sqrt(std::clamp((p.fmOps[op].ratio - 0.25f) / 15.75f, 0.0f, 1.0f));
            return p.fmOps[op].level;
        }
    }
    return -1.0f; // WAVEFORM, LFO TARGET, LFO SHAPE, ALGORITHM, WAVETABLE ...
}

void DrawWaveIcon(ImDrawList* dl, ImVec2 a, ImVec2 b, const SynthPatch& p, ImU32 col) {
    const int n = 28;
    std::vector<ImVec2> pts;
    float w = b.x - a.x, h = b.y - a.y, mid = a.y + h * 0.5f;
    for (int i = 0; i <= n; ++i) {
        float t = static_cast<float>(i) / n * 2.0f; // two cycles
        float ph = t - std::floor(t);
        float y = 0.0f;
        if (p.engineType == SynthEngineType::FM) {
            y = 0.65f * std::sin(ph * 6.2831853f) + 0.35f * std::sin(ph * 6.2831853f * 3.0f + 1.0f);
        } else if (p.engineType == SynthEngineType::Sample) {   // v44.53: a hit that dies away
            y = (1.0f - ph) * (0.8f * std::sin(ph * 6.2831853f * 4.0f) + 0.2f * std::sin(ph * 6.2831853f * 9.0f + 0.5f));
        } else if (p.engineType == SynthEngineType::Wavetable) {
            y = 0.55f * std::sin(ph * 6.2831853f) + 0.30f * std::sin(ph * 6.2831853f * 2.0f) + 0.15f * std::sin(ph * 6.2831853f * 5.0f);
        } else {
            switch (p.waveform) {
                case Waveform::Sine: y = std::sin(ph * 6.2831853f); break;
                case Waveform::Triangle: y = ph < 0.5f ? (ph * 4.0f - 1.0f) : (3.0f - ph * 4.0f); break;
                case Waveform::Saw: y = 1.0f - 2.0f * ph; break;
                case Waveform::Square: y = ph < 0.5f ? 1.0f : -1.0f; break;
            }
        }
        pts.push_back(ImVec2(a.x + w * i / n, mid - y * h * 0.42f));
    }
    dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, 2.0f);
}

} // namespace

// ===========================================================================
// cell + layout helpers
// ===========================================================================

template <class Apply>
void ContextPanel::FloatCell(AppState& app, const char* id, const char* cap, float cur, float lo, float hi,
                             float step, const char* text, Apply&& apply, bool dim, float def, bool wholeSteps) {
    int idx = cellCounter_++;
    bool sel = (idx == KeyCell());
    float norm = hi > lo ? (cur - lo) / (hi - lo) : 0.0f;
    ParamCellResult r = ParamCell(id, cap, text, norm, sel, &accum_[std::min(idx, 95)], 3.0f, cellSize_, dim);
    if (r.reset) {   // C3 (UI-2): Option+click = the default, one undo step
        const float d = std::clamp(def, lo, hi);
        if (d != cur) { app.PushUndo(); pendingUndo_ = false; apply(d); }
        return;
    }
    int steps = r.steps;
    int key = 0;
    if (sel) {   // C3 (review of #57): Shift = finer, as everywhere
        if (keys_.up) key += 1;
        if (keys_.down) key -= 1;
    }
    if (r.clicked) selCell_ = idx;
    if (r.hovered) hoverNow_ = idx;   // C3: Up / Down go to the cell under the mouse while it is there
    if (r.activated || key != 0) pendingUndo_ = true;
    if (steps != 0 || key != 0) {
        const bool fine = keys_.coarse && step < 1.0f && !wholeSteps;   // review of #59: whole-number cells (STEPS, FINE, GAIN, ROOT, SWING %) keep the normal step
        float nv = std::clamp(cur + steps * step + key * step * (fine ? interaction::kFineFactor : 1.0f), lo, hi);
        if (nv != cur) {
            if (pendingUndo_) { app.PushUndo(); pendingUndo_ = false; }
            apply(nv);
        }
    }
}

int ContextPanel::DiscreteCell(const char* id, const char* cap, const char* text, bool dim) {
    int idx = cellCounter_++;
    bool sel = (idx == KeyCell());
    ParamCellResult r = ParamCell(id, cap, text, -1.0f, sel, &accum_[std::min(idx, 95)], 9.0f, cellSize_, dim);
    int steps = r.steps;
    if (r.clicked) selCell_ = idx;
    if (r.hovered) hoverNow_ = idx;   // C3: Up / Down go to the cell under the mouse while it is there
    if (sel) {
        if (keys_.up) steps += 1;
        if (keys_.down) steps -= 1;
    }
    return steps;
}

void ContextPanel::PatchCell(AppState& app, int ti, int paramIndex) {
    const SynthPatch& patch = TrackPatch(app, ti);
    if (paramIndex >= NumPatchParams(patch.engineType)) return;
    std::string name = PatchParamName(patch.engineType, paramIndex);
    std::string cap = ShortName(name.c_str());
    std::string val = FormatPatchParam(patch, paramIndex);
    float norm = PatchNorm(patch, name);
    int idx = cellCounter_++;
    bool sel = (idx == KeyCell());
    char id[24];
    std::snprintf(id, sizeof(id), "p%d", paramIndex);
    midilearn::NextKey("c:p:" + name);   // MIDI LEARN: a patch cell by its name (its row differs between engines)
    ParamCellResult r = ParamCell(id, cap.c_str(), val.c_str(), norm, sel, &accum_[std::min(idx, 95)],
                                  norm < 0.0f ? 9.0f : 3.0f, cellSize_);
    int steps = r.steps;
    if (r.reset && paramIndex > 0) {   // C3 (UI-2): Option+click = what a new patch has (row 0, ENGINE, is not reset)
        SynthPatch d; d.engineType = patch.engineType;
        SynthPatch q = patch;
        int dir = 1, n = 0;
        if (norm >= 0.0f) {   // step towards the default until the next step would not get closer
            const float target = PatchNorm(d, name);
            dir = PatchNorm(q, name) < target ? 1 : -1;
            for (; n < 4000; ++n) {
                SynthPatch q2 = q; AdjustPatchParam(q2, paramIndex, dir);
                if (std::fabs(PatchNorm(q2, name) - target) >= std::fabs(PatchNorm(q, name) - target)) break;
                q = q2;
            }
        } else {              // a list: forward until it reads the same as the default
            const std::string want = FormatPatchParam(d, paramIndex);
            for (; n < 64 && FormatPatchParam(q, paramIndex) != want; ++n) AdjustPatchParam(q, paramIndex, 1);
            if (FormatPatchParam(q, paramIndex) != want) n = 0;
        }
        steps = dir * n;
    }
    if (r.clicked) selCell_ = idx;
    if (r.hovered) hoverNow_ = idx;   // C3: Up / Down go to the cell under the mouse while it is there
    if (sel) {
        if (keys_.up) steps += 1;     // one step of the patch value (the smallest there is; C3: no bigger step with Shift)
        if (keys_.down) steps -= 1;
    }
    int dir = steps > 0 ? 1 : -1;
    if (steps != 0) app.PushSoundUndo();
    for (int k = 0; k < std::abs(steps); ++k) AdjustTrackPatchParam(app, ti, paramIndex, dir, /*pushUndo=*/false);
}

int ContextPanel::ActiveTab(const Track& t) const { return t.type == TrackType::Chord && chords_ && !soundOnly_ ? static_cast<int>(kTabChords) : tab_; }

// One tab for all instruments: another instrument opens on the tab in use (CHORDS is only on the chord tracks and does not carry over).
void ContextPanel::SetTab(int tab) {
    chords_ = tab == kTabChords;
    if (!chords_) tab_ = std::clamp(tab, 0, static_cast<int>(kTabAuto));
    selCell_ = 0;
}

void ContextPanel::BlockBegin(const char* title) {
    ImGui::BeginGroup();
    ImGui::TextColored(vis::kHeadingV, "%s", title);
}

void ContextPanel::BlockEnd(bool separator) {
    ImGui::EndGroup();
    if (separator) {
        ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(mx.x + 9.0f, mn.y + 2.0f), ImVec2(mx.x + 9.0f, mx.y),
                                            vis::kLine, 1.0f);
    }
    ImGui::SameLine(0, 18.0f);
}

// ===========================================================================
// the body of a tab: [ picture ] [ four ][ four ]
//                                [ four ][ four ]
// The same on every tab, every instrument and both layouts (SoundBlock.h says why).
// ===========================================================================

void ContextPanel::BodyBegin(int fours) {
    const float w = ImGui::GetContentRegionAvail().x - 2.0f, availH = ImGui::GetContentRegionAvail().y - 8.0f;
    body_ = Body{};
    body_.at = ImGui::GetCursorScreenPos();
    body_.w = w;
    body_.h = std::clamp(availH, 126.0f, narrow_ ? 190.0f : 150.0f);
    body_.picW = std::clamp(w * 0.18f, 120.0f, 230.0f);
    body_.fourW = (w - body_.picW - 2.0f * kFourGap) * 0.5f;
    body_.fours = std::clamp(fours, 0, 4);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int f = 0; f < body_.fours; ++f) {
        ImVec2 a, b; FourRect(f, a, b);
        dl->AddRectFilled(a, b, vis::kInset, 5.0f);
        dl->AddRect(a, b, vis::kLine, 5.0f);
    }
}

void ContextPanel::FourRect(int f, ImVec2& a, ImVec2& b) const {
    const float rowH = (body_.h - kFourGap) * 0.5f;
    a = ImVec2(body_.at.x + body_.picW + kFourGap + (f % 2) * (body_.fourW + kFourGap), body_.at.y + (f / 2) * (rowH + kFourGap));
    b = ImVec2(a.x + body_.fourW, a.y + rowH);
}

// The next cell stands at place `i` of four `f`. `slot` = the Launchkey knob job of this cell (LaunchkeyDaw.h), -1 = none.
void ContextPanel::Place(int f, int i, int slot) {
    ImVec2 a, b; FourRect(f, a, b);
    const float cw = (body_.fourW - 8.0f) / 4.0f;
    ImGui::SetCursorScreenPos(ImVec2(a.x + 5.0f + i * cw, a.y + 3.0f));
    cellSize_ = ImVec2(cw - 4.0f, b.y - a.y - 6.0f);
    NextCellStyle().mark = i;
    NextCellStyle().beside = true;
    cellFour_[static_cast<size_t>(std::min(cellCounter_, kMaxCells - 1))] = static_cast<int8_t>(f);
    if (slot >= 0) for (int s : midimap::G().dawSlots) if (s == slot) body_.lit[static_cast<size_t>(f)] = true;
}

ImVec2 ContextPanel::PictureBegin() {   // the cursor goes to the picture; returns its size
    ImGui::SetCursorScreenPos(body_.at);
    return ImVec2(body_.picW, body_.h);
}

void ContextPanel::BodyEnd(int tab) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int f = 0; f < body_.fours; ++f) if (body_.lit[static_cast<size_t>(f)]) {   // the Launchkey's knobs are on this four now
        ImVec2 a, b; FourRect(f, a, b);
        dl->AddRect(a, b, vis::kKnobMark[tab], 5.0f, 0, 2.0f);
    }
    ImGui::SetCursorScreenPos(body_.at);
    ImGui::Dummy(ImVec2(body_.w, body_.h));
}

void ContextPanel::PatchAt(AppState& app, int ti, int f, int i, int slot, const char* name) {
    const SynthPatch& patch = TrackPatch(app, ti);
    for (int k = 0; k < NumPatchParams(patch.engineType); ++k)
        if (std::strcmp(PatchParamName(patch.engineType, k), name) == 0) { Place(f, i, slot); PatchCell(app, ti, k); return; }
}

void ContextPanel::TabRow(AppState& app, int ti) {
    const Track& t = app.CurrentPattern().tracks[ti];
    const bool synth = t.type == TrackType::Synth || t.type == TrackType::Chord;
    const SynthEngineType eng = synth ? TrackPatch(app, ti).engineType : SynthEngineType::Subtractive;
    const int n = t.type == TrackType::Chord && !soundOnly_ ? kNumSoundTabs : kNumSoundTabs - 1, cur = ActiveTab(t);
    const float gap = narrow_ ? 6.0f : 5.0f, w = (ImGui::GetContentRegionAvail().x - 2.0f - gap * (n - 1)) / n;
    const float h = ImGui::GetFrameHeight() + (narrow_ ? 14.0f : 2.0f);
    static const char* const kAbout[kNumSoundTabs] = {
        "VOICE: the tone itself.", "FX: how much REVERB, DELAY, DRIVE and CHORUS, and where it stands between left and right.",
        "What the sound is made of, and what moves by itself (LFO).", "ENV: how the sound starts, holds and dies away.",
        "EQ: the four bands of this instrument. Drag the dots.", "AUTO: draw how a knob moves while the scene goes round.",
        "CHORDS: how the chords are played (ARP, STRUM, RHYTHM) and the tools for the progression."};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int tb = 0; tb < n; ++tb) {
        if (tb > 0) ImGui::SameLine(0, gap);
        const char* label = SoundTabLabel(tb, t.type, eng);
        const bool on = cur == tb;
        ToggleColors tc = ToggleTab();
        tc.on = tc.off;   // the chosen tab is told by its frame, its colour and its bright name; amber stays for what is switched on
        tc.textOn = tc.textOff = ImVec4(0, 0, 0, 0);   // the name is drawn below, beside the mark
        if (ToggleButton((std::string(label) + "##snd" + std::to_string(tb)).c_str(), on, ImVec2(w, h), tc)) { SetTab(tb); }
        if (ImGui::IsItemHovered()) Hint("%s", kAbout[tb]);
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const ImU32 col = vis::kKnobMark[tb];
        dl->AddRect(a, b, on ? col : vis::kLine, 4.0f, 0, on ? 2.0f : 1.0f);
        const float my = (a.y + b.y) * 0.5f, tw = ImGui::CalcTextSize(label).x;
        DrawKnobMark(dl, tb, ImVec2(a.x + 14.0f, my), 5.0f, col);
        dl->AddText(ImVec2(a.x + 25.0f, my - ImGui::GetTextLineHeight() * 0.5f), on ? vis::kText : vis::kTextDim, label);
        const float pw = narrow_ ? 40.0f : 34.0f;
        if (25.0f + tw + pw + 16.0f < w)
            DrawTabPicture(dl, tb, t.type == TrackType::Drum, t.type == TrackType::Drum || t.type == TrackType::Sampler || eng == SynthEngineType::Sample,
                           synth && eng == SynthEngineType::FM, ImVec2(b.x - pw - 8.0f, a.y + h * 0.22f), ImVec2(b.x - 8.0f, b.y - h * 0.22f), on ? col : ColorAlpha(col, 140));
    }
    ImGui::Dummy(ImVec2(1, 1));
    midilearn::SetPanelTab(kSoundTabNames[cur]);   // MIDI LEARN: where a learned cell is brought up again
}

// ===========================================================================
// header strip
// ===========================================================================

void ContextPanel::DrawHeader(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    Track& t = pat.tracks[ti];
    const char* typeLabel = t.type == TrackType::Drum ? "DRUM" : t.type == TrackType::Chord ? "CHORD" : t.type == TrackType::Sampler ? "WAV" : "SYNTH";
    ImU32 dot = TrackColor(ti);
    ImVec2 p = ImGui::GetCursorScreenPos();
    {   // C5: the panel is one device: a band behind the title row
        const ImVec2 wp = ImGui::GetWindowPos();
        vis::DrawDeviceBand(ImGui::GetWindowDrawList(), wp.x + 1.0f, wp.x + ImGui::GetWindowWidth() - 1.0f, wp.y + 1.0f, p.y + ImGui::GetFrameHeight() + 4.0f);
    }
    DrawInstrumentGlyph(ImGui::GetWindowDrawList(), ti, ImVec2(p.x + 9.0f, p.y + ImGui::GetFrameHeight() * 0.5f), 16.0f, dot);   // v44.37: the pictogram instead of the dot
    ImGui::Dummy(ImVec2(22.0f, 1.0f));
    ImGui::SameLine(0, 0);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", TrackDisplayName(t).c_str());
    ImGui::SameLine(0, 8);
    ImGui::TextDisabled("%s", typeLabel);
    {   // C3 part 3: M / S of this instrument, the same switches as on its row in the sequencer
        ImGui::SameLine(0, 12);
        if (ToggleButton("M##ctxm", app.TrackIsMuted(ti), ImVec2(24, 0), ToggleRed())) ToggleTrackMute(app, ti);
        if (ImGui::IsItemHovered()) Hint("M: mute this instrument (the same switch as M on its row in the sequencer).");
        ImGui::SameLine(0, 4);
        if (ToggleButton("S##ctxs", app.TrackIsSolo(ti), ImVec2(24, 0))) ToggleTrackSolo(app, ti);
        if (ImGui::IsItemHovered()) Hint("S: only this instrument plays (the same switch as S on its row in the sequencer).");
        // C5: the level of this instrument, live (teal, amber near the top, red = clipping)
        ImGui::SameLine(0, 10);
        const ImVec2 m0 = ImGui::GetCursorScreenPos();
        const float fh = ImGui::GetFrameHeight();
        ImGui::Dummy(ImVec2(64.0f, fh));
        if (ImGui::IsItemHovered()) Hint("Level of this instrument now: teal is safe, amber is loud, red is too loud (it clips: turn LEVEL or GAIN down).");
        vis::DrawMeter(ImGui::GetWindowDrawList(), ImVec2(m0.x, m0.y + fh * 0.5f - 3.0f), ImVec2(m0.x + 64.0f, m0.y + fh * 0.5f + 3.0f),
                       app.engine.GetMixer().tracks[static_cast<size_t>(ti)].peak.load(std::memory_order_relaxed));
    }

    ImGui::SameLine(0, 14);
    if (ImGui::Button("COPY PARAMS")) {
        ImGui::SetClipboardText(DescribeInstrument(app.project, pat, ti).c_str());
        app.SetStatus("PARAMETERS OF " + TrackDisplayName(t) + " COPIED");
    }
    if (ImGui::IsItemHovered()) Hint("Copy every sound parameter of this instrument (and its steps and effects) as text,\nto paste into a question.");
    if (t.type != TrackType::Chord) {   // format 23: the own grid of this instrument (the same choice as the right-click menu of its name)
        ImGui::SameLine(0, 18);
        DrawTrackGridField(app, ti);
    }

    // C5: "LEFT / RIGHT select, UP / DOWN change, SHIFT finer" is said by every cell in the info line (ParamCell), not printed here
}

// ===========================================================================
// C3 part 3: OUTPUT -- the same block for every instrument (drum, sampler, synth, chord): LEVEL + PAN of the channel, and under
// them how long the instrument's loop is (STEPS: SCENE = the scene's length, a number = its own) and its own SWING.
// ===========================================================================

// A button that a Launchkey pad can learn. It was a cell once: a knob learned for it then (`oldKey`) still presses it, once per turn.
bool ContextPanel::ToolButton(const char* label, const char* oldKey, ImVec2 size) {
    const bool clicked = ImGui::Button(label, size);
    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    const bool pressed = midilearn::Button(label, clicked);
    midimap::G().Saw(oldKey, label, "");
    bool newTurn = false;
    midimap::G().TakeDetents(oldKey, &newTurn);
    return pressed || (newTurn && !disabled && !midilearn::On());
}

// PAN stands in OUTPUT and, where the performer's own layout has it, as the 4th knob of a four: one value.
void ContextPanel::PanCell(AppState& app, int ti, const char* id) {
    const float pan = app.EditMixer().tracks[ti].pan;
    char buf[24];
    if (std::fabs(pan) < 0.015f) std::snprintf(buf, sizeof(buf), "C");
    else std::snprintf(buf, sizeof(buf), "%c%d", pan < 0 ? 'L' : 'R', static_cast<int>(std::fabs(pan) * 100 + 0.5f));
    midilearn::NextKey("c:tpan");   // both places are one value: a knob learned on either turns it, whatever tab is open
    FloatCell(app, id, "PAN", pan, -1.0f, 1.0f, 1.0f / 32.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::pan, std::fabs(v) < 0.02f ? 0.0f : v); }, false, 0.0f);
}

void ContextPanel::DrawOutputBlock(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    Track& t = app.StepTrack(pat, ti);      // chord bank: the chord scene's own length
    auto& mt = app.EditMixer().tracks[ti];
    char buf[24];
    BlockBegin("OUTPUT");
    // beside the tabs: two rows of two; above them (touch, a narrow window): one row over the width that is left, so the tabs get the height
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float cw = narrow_ ? (ImGui::GetContentRegionAvail().x - 2.0f) * 0.25f : 68.0f;
    const ImVec2 cellWas = cellSize_;
    cellSize_ = narrow_ ? ImVec2(cw - 6.0f, 74.0f) : ImVec2(62.0f, cellSize_.y);
    auto place = [&](int i) {
        if (narrow_) { ImGui::SetCursorScreenPos(ImVec2(at.x + i * cw, at.y)); NextCellStyle().beside = true; }
        else if (i == 2) ImGui::Dummy(ImVec2(1, 1));
        else if (i > 0) ImGui::SameLine(0, 6);
    };
    place(0);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(mt.volume * 100 + 0.5f));
    FloatCell(app, "tvol", "LEVEL", mt.volume, 0.0f, 1.0f, 1.0f / 64.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::volume, v); }, false, TsDef().volume);
    if (ImGui::IsItemHovered()) Hint("LEVEL of this instrument: the same fader as its row in the MIXER and LEVEL in MIX LAB.");
    place(1);
    PanCell(app, ti, "tpan");
    place(2);
    // STEPS: the lowest position is SCENE (follow the scene's length, what POLY OFF was); the first step up from SCENE gives the
    // instrument its own length equal to the scene's (nothing changes in the sound), then it counts from there.
    const int trackLen = TrackLoopSteps(t, pat);   // format 23: in steps of the track's own grid
    if (t.useOwnLength) std::snprintf(buf, sizeof(buf), "%d", trackLen); else std::snprintf(buf, sizeof(buf), "SCENE");
    FloatCell(app, "len", "STEPS", t.useOwnLength ? static_cast<float>(trackLen) : 0.0f, 0.0f, static_cast<float>(kMaxSteps), 1.0f, buf,
              [&](float v) {
                  if (v < 0.5f) { t.useOwnLength = false; return; }
                  if (!t.useOwnLength) { const int sceneLen = TrackLoopSteps(t, pat); t.useOwnLength = true; t.length = sceneLen; return; }
                  t.length = std::clamp(static_cast<int>(v + 0.5f), 1, kMaxSteps);
              }, false, 0.0f, true);
    if (ImGui::IsItemHovered()) {
        const int tspb = TrackGrid(t, pat);
        Hint("STEPS: how long this instrument's loop is. SCENE = as long as the scene (%d %s steps). A number = its own length, so it can run against the others (polymeter). Option+click = SCENE.\nNow: %d steps of %s = %.4g bars.",
             GridStepsIn(pat.masterLength, ClampGrid(pat.stepsPerBeat), tspb), GridLabel(tspb), trackLen, GridLabel(tspb), trackLen / (4.0 * tspb));
    }
    place(3);
    // v39: this track's own swing; the lowest position means "follow the scene swing" (shown as SCENE)
    const bool tripletGrid = TrackGrid(t, pat) == 3 || TrackGrid(t, pat) == 6;   // format 23: a triplet grid takes no swing
    if (tripletGrid) std::snprintf(buf, sizeof(buf), "-");
    else if (t.swing < 0.0f) std::snprintf(buf, sizeof(buf), "SCENE");
    else std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(t.swing * 100.0f + 0.5f));
    FloatCell(app, "tsw", "SWING", t.swing < 0.0f ? -0.01f : t.swing, -0.01f, 0.75f, 0.01f, buf,
              [&](float v) { if (!tripletGrid) t.swing = v < 0.0f ? -1.0f : std::clamp(std::round(v * 100.0f) / 100.0f, 0.0f, 0.75f); }, tripletGrid, -0.01f, true);
    if (tripletGrid && ImGui::IsItemHovered()) Hint("SWING is not used on the %s grid of this instrument: triplets have their own shuffle. It comes back on a 1/16 or 1/32 grid.", GridLabel(TrackGrid(t, pat)));
    cellSize_ = cellWas;
    if (!narrow_) BlockEnd(true);
    else {   // the touch layout: the tabs go under PRESET + OUTPUT and get the whole width (no knob row runs off the screen)
        ImGui::EndGroup();   // the next item starts a new line under the taller of PRESET and OUTPUT
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 2.0f), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + 2.0f), vis::kLine, 1.0f);
        ImGui::Dummy(ImVec2(1, 6));
    }
}

// ===========================================================================
// What the "desk" does to this instrument (C3 part 3), the same for all twelve: FX (sends, inserts, stereo) and EQ.
// The EQ picture is the shared one (EqWidget.h), the same drawing and gestures as MIX LAB > CHANNEL.
// ===========================================================================

void ContextPanel::DrawFx(AppState& app, int ti) {
    auto& mt = app.EditMixer().tracks[ti];
    char buf[32];
    auto pct = [&](const char* id, const char* cap, float cur, float hi, float ChannelMix::*tf, float def) {
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(cur * 100 + 0.5f));
        FloatCell(app, id, cap, cur, 0.0f, hi, hi / 64.0f, buf, [&, tf](float v) { SetChannelValue(app, ti, tf, v); }, false, def);
    };

    BodyBegin(2);
    const ImVec2 sz = PictureBegin(), at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(sz);
    if (ImGui::IsItemHovered()) Hint("How much of each effect this instrument has: REVERB, DELAY, DRIVE, CHORUS. A dim one is off.");
    vis::DrawWell(ImGui::GetWindowDrawList(), at, ImVec2(at.x + sz.x, at.y + sz.y));
    DrawFxPicture(ImGui::GetWindowDrawList(), ImVec2(at.x + 8.0f, at.y + 8.0f), ImVec2(at.x + sz.x - 8.0f, at.y + sz.y - 8.0f), mt.reverbSend, mt.delaySend, mt.insertDrive, mt.insertChorus);

    Place(0, 0, 8);
    pct("rev", "REVERB", mt.reverbSend, 1.0f, &ChannelMix::reverbSend, TsDef().reverbSend);
    Place(0, 1, 9);
    pct("del", "DELAY", mt.delaySend, 1.0f, &ChannelMix::delaySend, TsDef().delaySend);
    Place(0, 2, 12);
    pct("drv", "DRIVE", mt.insertDrive, 1.0f, &ChannelMix::insertDrive, TsDef().insertDrive);
    Place(0, 3, 13);
    pct("cho", "CHORUS", mt.insertChorus, 1.0f, &ChannelMix::insertChorus, TsDef().insertChorus);

    Place(1, 0, 10);
    pct("wid", "WIDTH", mt.width, 2.0f, &ChannelMix::width, TsDef().width);
    Place(1, 1, 11);
    pct("spr", "SPREAD", mt.spread, 1.0f, &ChannelMix::spread, TsDef().spread);
    Place(1, 2, 14);
    std::snprintf(buf, sizeof(buf), "%.2f Hz", mt.autopanRate);
    FloatCell(app, "apr", "PAN RATE", mt.autopanRate, 0.05f, 8.0f, 0.1f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::autopanRate, v); }, false, TsDef().autopanRate);
    Place(1, 3, 15);
    pct("apd", "PAN DEP", mt.autopanDepth, 1.0f, &ChannelMix::autopanDepth, TsDef().autopanDepth);
    BodyEnd(kTabFx);
}

void ContextPanel::DrawEqTab(AppState& app, int ti) {
    using namespace t8;
    ti = std::clamp(ti, 0, kNumTracks - 1);   // Draw has clamped it; said here too, or GCC 14 warns of an index past the end
    auto& mt = app.EditMixer().tracks[ti];
    const TrackEqParams ep = TrackEqOf(mt);
    char buf[32];
    auto setF = [&](float ChannelMix::*field, float v) { SetChannelValue(app, ti, field, v); };
    auto fmtHz = [](char* b, size_t n, float f) {
        if (f >= 1000.0f) std::snprintf(b, n, "%.1fK", f / 1000.0f); else std::snprintf(b, n, "%.0f Hz", f);
    };
    BodyBegin(3);
    // ---- the EQ picture (drag a dot; wheel = mid Q; double-click a dot = that band off / flat) ----
    const EqGesture g = EqCurve("##eqcurve", PictureBegin(), ep, app.engine.SampleRate(), &eqDrag_, TrackDisplayName(app.CurrentPattern().tracks[ti]).c_str());
    if (g.begin) app.PushUndo();
    if (g.drag) {
        switch (g.node) {
            case 0: setF(&ChannelMix::eqHpfHz, g.hz); break;
            case 1: setF(&ChannelMix::eqLowHz, g.hz); setF(&ChannelMix::eqLowDb, g.db); break;
            case 2: setF(&ChannelMix::eqMidHz, g.hz); setF(&ChannelMix::eqMidDb, g.db); break;
            default: setF(&ChannelMix::eqHighHz, g.hz); setF(&ChannelMix::eqHighDb, g.db); break;
        }
    }
    if (g.flatten) {
        app.PushUndo();
        if (g.node == 0) setF(&ChannelMix::eqHpfHz, 20.0f);
        else if (g.node == 1) setF(&ChannelMix::eqLowDb, 0.0f);
        else if (g.node == 2) setF(&ChannelMix::eqMidDb, 0.0f);
        else setF(&ChannelMix::eqHighDb, 0.0f);
    }
    if (g.qMul != 1.0f) { app.PushUndo(); setF(&ChannelMix::eqMidQ, mt.eqMidQ * g.qMul); }

    auto freqCell = [&](const char* id, const char* cap, float cur, float lo, float hi, float ChannelMix::*tf, bool offAtMin, float defHz) {
        const float def = std::log2(defHz);
        if (offAtMin && cur <= 20.5f) std::snprintf(buf, sizeof(buf), "OFF"); else fmtHz(buf, sizeof(buf), cur);
        FloatCell(app, id, cap, std::log2(cur), std::log2(lo), std::log2(hi), 1.0f / 12.0f, buf,
                  [&, tf, offAtMin](float v) { float f = std::exp2(v); if (offAtMin && f < 22.0f) f = 20.0f; SetChannelValue(app, ti, tf, f); }, false, def);
    };
    auto gainCell = [&](const char* id, const char* cap, float cur, float ChannelMix::*tf) {
        std::snprintf(buf, sizeof(buf), "%+.1f dB", cur);
        FloatCell(app, id, cap, cur, -kEqMaxDb, kEqMaxDb, 0.5f, buf,
                  [&, tf](float v) { SetChannelValue(app, ti, tf, std::round(v * 2.0f) / 2.0f); }, false, 0.0f);
    };

    const int e0 = lk::kEqSlot0;   // the order of the Launchkey's EQ knobs
    Place(0, 0, e0);
    freqCell("hpf", "LOW CUT", mt.eqHpfHz, 20.0f, 500.0f, &ChannelMix::eqHpfHz, true, TsDef().eqHpfHz);
    Place(0, 1, e0 + 1);
    gainCell("lg", "LOW", mt.eqLowDb, &ChannelMix::eqLowDb);
    Place(0, 2, e0 + 2);
    freqCell("lf", "LOW FRQ", mt.eqLowHz, 30.0f, 500.0f, &ChannelMix::eqLowHz, false, TsDef().eqLowHz);
    Place(0, 3, e0 + 3);
    gainCell("mg", "MID", mt.eqMidDb, &ChannelMix::eqMidDb);

    Place(1, 0, e0 + 4);
    freqCell("mf", "MID FRQ", mt.eqMidHz, 80.0f, 10000.0f, &ChannelMix::eqMidHz, false, TsDef().eqMidHz);
    Place(1, 1, e0 + 5);
    std::snprintf(buf, sizeof(buf), "%.1f", mt.eqMidQ);
    FloatCell(app, "mq", "MID Q", std::log2(mt.eqMidQ), std::log2(0.3f), std::log2(6.0f), 1.0f / 12.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::eqMidQ, std::exp2(v)); }, false, std::log2(TsDef().eqMidQ));
    Place(1, 2, e0 + 6);
    gainCell("hg", "HIGH", mt.eqHighDb, &ChannelMix::eqHighDb);
    Place(1, 3, e0 + 7);
    freqCell("hf", "HI FRQ", mt.eqHighHz, 1500.0f, 16000.0f, &ChannelMix::eqHighHz, false, TsDef().eqHighHz);

    Place(2, 0);
    int sl = DiscreteCell("hps", "SLOPE", mt.eqHpfSlope >= 0.5f ? "24 dB" : "12 dB", !ep.HpfOn());
    if (sl != 0) { app.PushUndo(); setF(&ChannelMix::eqHpfSlope, mt.eqHpfSlope >= 0.5f ? 0.0f : 1.0f); }
    if (ImGui::IsItemHovered()) Hint("SLOPE of LOW CUT: 24 dB cuts the lows more steeply than 12 dB.");
    Place(2, 1);
    std::snprintf(buf, sizeof(buf), "%+d%%", static_cast<int>(std::lround(mt.insertEqTilt * 100)));
    FloatCell(app, "eq", "EQ TILT", mt.insertEqTilt, -1.0f, 1.0f, 2.0f / 64.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::insertEqTilt, v); }, false, TsDef().insertEqTilt);
    if (ImGui::IsItemHovered()) Hint("EQ TILT: one knob from darker (left) to brighter (right).");
    Place(2, 2);
    const bool flatNow = mt.eqHpfHz <= 20.0f && mt.eqLowDb == 0.0f && mt.eqMidDb == 0.0f && mt.eqHighDb == 0.0f;
    if (DiscreteCell("eqflat", "FLAT", "ALL 0") != 0 && !flatNow) {   // already flat: no empty undo steps
        app.PushUndo();
        setF(&ChannelMix::eqHpfHz, 20.0f);
        setF(&ChannelMix::eqLowDb, 0.0f);
        setF(&ChannelMix::eqMidDb, 0.0f);
        setF(&ChannelMix::eqHighDb, 0.0f);
    }
    if (ImGui::IsItemHovered()) Hint("FLAT: every band of this instrument's EQ off (the frequencies stay where they are). %s",
                                     ti >= kNumDrumTracks ? "Tip: a bass usually wants a 24 dB low cut at 30-40 Hz and a small dip around 200-300 Hz."
                                                          : "Tip: cut the lows of hats / claps / perc (100-300 Hz) so only the kick and the bass own the bottom.");
    BodyEnd(kTabEq);
}

// ===========================================================================
// DRUM
// ===========================================================================

// The left column of a drum track, built like the synth's PRESET block (same width): the KIT row (the arrows load the
// neighbour kit, the name opens the kit browser), then the SAMPLE row every instrument has (stage C4b): < > = the neighbour
// variant of this drum in the kit (kick, kick_2 ...), the name = the list of them, HEAR plays it; under it the waveform.
void ContextPanel::DrawKitBlock(AppState& app, int ti, float width) {
    Pattern& pat = app.CurrentPattern();
    Track& t = pat.tracks[ti];
    const int scene = app.project.currentPattern;
    {   // the block is named after the drum (KICK, SNARE ...): KIT and SAMPLE are the captions of its two rows
        std::string title = TrackDisplayName(t);
        for (char& c : title) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        BlockBegin(title.c_str());
    }
    constexpr float capW = 50.0f;
    const auto& kits = app.KitFolders();
    if (kits.empty()) {
        ImGui::TextDisabled("(no kit folders)");
    } else {
        const int n = static_cast<int>(kits.size());
        int cur = std::clamp(app.menuKitIndex, 0, n - 1);
        const std::string& playing = app.TrackKitFolder(scene, ti);
        const bool inProject = IsProjectKit(playing);   // C4b (e): the project's own copy of a kit (samples/kits/...); < > step from the kit it was copied from
        for (int i = 0; i < n; ++i) if (kits[static_cast<size_t>(i)] == playing || (inProject && KitShortName(kits[static_cast<size_t>(i)]) == KitShortName(playing))) cur = i;
        std::string name = inProject ? KitShortName(playing) + " (PROJECT)" : KitShortName(kits[static_cast<size_t>(cur)]);
        SampleRowSpec ks;
        ks.id = "##kitRow"; ks.caption = "KIT"; ks.captionW = capW; ks.width = width; ks.label = name; ks.dot = vis::kAccent;
        ks.canStep = n > 1; ks.showHear = false;
        ks.nameHint = "The kit: all six drums at once (like a synth's PRESET). Click = the kit browser (categories, search, favorites).";
        ks.stepHint = "< > = the neighbour kit, at once and silently (try kits while it plays)";
        const SampleRowHit kh = SampleRow(ks);
        if (kh.step != 0) app.LoadKitFolder(kits[static_cast<size_t>(((cur + kh.step) % n + n) % n)]);
        if (kh.open) app.kitBrowserRequest = true;
    }

    // SAMPLE row: the default sample of this track (steps set to AUTO follow it)
    const DrumSlot slot = static_cast<DrumSlot>(t.slotIndex);
    int nVar = 1; bool mixed = false;
    int cur = DrumVariantNow(app, ti, &nVar, &mixed);
    const std::shared_ptr<const SampleBuffer> buf = app.SceneKitVariantBuffer(scene, static_cast<int>(slot), cur);
    ImGui::Dummy(ImVec2(1, 2));
    SampleRowSpec ss;
    ss.id = "##drumSmpRow"; ss.caption = "SAMPLE"; ss.captionW = capW; ss.width = width;
    const bool kitLoading = !buf && app.KitPending(app.TrackKitFolder(scene, ti));   // N1: the kit is read on the loader thread
    ss.label = kitLoading ? std::string("(loading...)")
             : !buf ? std::string(slot == DrumSlot::Kick ? "(synth kick)" : "(none in this kit)")
             : mixed ? std::string("MIXED (steps choose)") : DrumVariantLabel(app, ti, cur, nVar);
    ss.dot = TrackColor(ti);
    ss.canStep = nVar > 1; ss.canHear = buf != nullptr;
    ss.nameHint = mixed ? "Some steps play their own sample (right-click on a step). < > or a pick from the list makes every step follow this track again."
                        : "The sample of this drum (steps set to AUTO follow it). Click = the SAMPLES browser: this kit, your library, the other kits.";
    ss.stepHint = "< > = the neighbour sample of this drum in the kit (kick, kick_2 ...), at once and silently";
    ss.hearHint = "Play this drum once, as it sounds here (TUNE, DECAY, START / LENGTH)";
    ss.noHearHint = slot == DrumSlot::Kick ? "This kit has no kick sample: the kick is the built-in KICK SYNTH." : "This kit has no sample for this drum.";
    const SampleRowHit sh = SampleRow(ss);
    if (sh.step != 0 && nVar > 1) { cur = ((cur + sh.step) % nVar + nVar) % nVar; PickDrumVariant(app, ti, cur, nVar); }
    if (sh.hear && buf) HearDrum(app, t, buf);
    if (sh.open) app.OpenLibrary(AppState::LibTarget::Drum);   // C4b: the SAMPLES browser, on the samples of this drum in its kit
    {   // v44.52: the waveform of that sample, with the START / LENGTH of the SAMPLE knobs (the same card the sampler has)
        ImGui::Dummy(ImVec2(1, 3));
        WaveGesture g; g.lines = buf != nullptr;
        DrawWaveCard(app, "##drumWave", buf ? buf->data.data() : nullptr, buf ? buf->frames() : 0, buf ? buf->channels : 1, buf ? buf->sampleRate : kSampleRate, t.edit,
                     width, 40.0f, TrackColor(ti), 0, slot == DrumSlot::Kick ? "NO SAMPLE (SYNTH KICK)" : "NO SAMPLE IN THIS KIT", nullptr, nullptr, 0, &g);
        if (g.begin) app.PushUndo();   // C4b (d): one Undo per drag of START / the end
        if (g.edit) { t.edit.start = g.start; t.edit.length = g.length; }
    }
    BlockEnd();
}

// The sample of a drum track that its steps play (`*mixed` = some steps choose their own), and how many the kit has.
int ContextPanel::DrumVariantNow(AppState& app, int ti, int* count, bool* mixed) {
    const Track& t = app.CurrentPattern().tracks[ti];
    *count = std::max(1, app.SceneKitVariantCount(app.project.currentPattern, t.slotIndex));
    int cur = -1; *mixed = false;
    for (const Step& st : t.steps) {
        if (!st.active) continue;
        const int ev = StepVariant(t, st);
        if (cur < 0) cur = ev; else if (cur != ev) *mixed = true;
    }
    return std::clamp(cur < 0 ? static_cast<int>(t.defaultVariant) : cur, 0, *count - 1);
}

void ContextPanel::PickDrumVariant(AppState& app, int ti, int v, int count) {
    Track& t = app.CurrentPattern().tracks[ti];
    app.PushUndo();
    for (Step& st : t.steps) st.variant = kAutoVariant;   // every step follows the track default again
    t.defaultVariant = static_cast<uint8_t>(v);
    app.SetStatus(TrackDisplayName(t) + " SAMPLE " + std::to_string(v + 1) + " / " + std::to_string(count) + ": " + DrumVariantLabel(app, ti, v, count));
}

// C4b: the file name of variant `v` of a drum in the kit of the edited scene (kick.wav, kick_2.wav ...). The names are filled
// by DrumKit::Build on the loader thread, so nothing here touches the disk (this runs under the scene lock).
std::string ContextPanel::DrumVariantLabel(AppState& app, int ti, int v, int nVar) {
    const int slot = std::clamp(ti, 0, kNumDrumTracks - 1);
    const DrumKit::BankPtr b = app.KitBank(app.TrackKitFolder(app.project.currentPattern, slot));
    if (b && v >= 0 && v < static_cast<int>(b->names[static_cast<size_t>(slot)].size())) return b->names[static_cast<size_t>(slot)][static_cast<size_t>(v)];
    return "SAMPLE " + std::to_string(v + 1) + " / " + std::to_string(nVar);
}

// C4b: HEAR on a drum. When the engine holds this very sample (the edited scene's kit is the sounding one), the hit goes through
// the drum voice, so TUNE, DECAY and START / LENGTH are heard; otherwise the sample is played as it is, quietly (like the library).
void ContextPanel::HearDrum(AppState& app, const Track& t, const std::shared_ptr<const SampleBuffer>& buf) {
    const int slot = std::clamp(t.slotIndex, 0, kNumDrumTracks - 1);
    const DrumKit::BankPtr bank = app.engine.GetKit()->CurrentBank();
    bool sounding = false;
    if (bank) for (const auto& b : bank->variants[static_cast<size_t>(slot)]) if (b == buf) sounding = true;
    if (sounding) {
        int vi = 0;
        for (size_t k = 0; k < bank->variants[static_cast<size_t>(slot)].size(); ++k) if (bank->variants[static_cast<size_t>(slot)][k] == buf) vi = static_cast<int>(k);
        DrumVoiceParams p;
        p.tune = t.drumTune; p.decay = t.drumDecay; p.edit = t.edit; p.level = 0.9f;
        p.keyRoot = app.project.randomizerKeyRoot;
        app.engine.TriggerDrum(static_cast<DrumSlot>(slot), 0.9f, vi, p);
        return;
    }
    auto sd = std::make_shared<SampleData>();
    sd->data = buf->data; sd->channels = std::clamp(buf->channels, 1, 2); sd->sampleRate = buf->sampleRate; sd->name = DrumSlotFileStem(static_cast<DrumSlot>(slot));
    SamplePtr smp = sd;
    hearKeep_.push_back(smp);   // the audio thread may still hold the one that plays: never let it drop the last reference there
    while (hearKeep_.size() > 16) hearKeep_.erase(hearKeep_.begin());
    app.engine.AuditionSample(smp, AppState::kAuditionGain);
}

void ContextPanel::DrawDrum(AppState& app, int ti) {
    // ---- left: KIT + SAMPLE, then OUTPUT (the same two blocks a synth has: PRESET + OUTPUT) ----
    cellSize_.x = 62.0f;
    DrawKitBlock(app, ti, 262.0f);
    DrawOutputBlock(app, ti);

    ImGui::BeginGroup();
    TabRow(app, ti);
    switch (ActiveTab(app.CurrentPattern().tracks[ti])) {
        case kTabFx: DrawFx(app, ti); break;
        case kTabEq: DrawEqTab(app, ti); break;
        case kTabAuto: DrawAuto(app, ti, ImGui::GetContentRegionAvail().x); break;
        case kTabOsc: DrawDrumSample(app, ti); break;
        case kTabEnv: DrawDrumEnv(app, ti); break;
        default: DrawDrumVoice(app, ti); break;
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 2));
}

// The kick of the edited scene plays the built-in kick alone: there is no sample to shift or cut.
static bool KickAlone(AppState& app, const Track& t) { return t.slotIndex == static_cast<int>(DrumSlot::Kick) && app.EditedKick().mode == 1; }

void ContextPanel::DrawDrumVoice(AppState& app, int ti) {
    Track& t = app.CurrentPattern().tracks[ti];
    const bool kick = t.slotIndex == static_cast<int>(DrumSlot::Kick);
    char buf[24];
    BodyBegin(2);
    const ImVec2 sz = PictureBegin(), at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(sz);
    if (ImGui::IsItemHovered()) Hint("Where the drum stands against its own pitch: TUNE, KEY and FINE together, two octaves down to two octaves up.");
    vis::DrawWell(ImGui::GetWindowDrawList(), at, ImVec2(at.x + sz.x, at.y + sz.y));
    DrawPitchPicture(ImGui::GetWindowDrawList(), ImVec2(at.x + 6.0f, at.y + 6.0f), ImVec2(at.x + sz.x - 6.0f, at.y + sz.y - 6.0f),
                     t.drumTune + (KickAlone(app, t) ? 0.0f : t.edit.keySemi + t.edit.fineCents * 0.01f));

    Place(0, 0, 0);
    std::snprintf(buf, sizeof(buf), "%+.1f st", t.drumTune);
    FloatCell(app, "tune", "TUNE", t.drumTune, -24.0f, 24.0f, 0.5f, buf, [&](float v) { t.drumTune = v; }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("TUNE: the drum higher or lower, and with it shorter or longer, like a record. KEY keeps the length.");
    const SampleKey key{&t.edit.keySemi, app.DrumShiftPendingFor(app.project.currentPattern, ti), KickAlone(app, t)};
    Place(0, 1, 7);
    SampleCell(app, kSmpKey, t.edit, [] {}, true, key);
    Place(0, 2);
    SampleCell(app, kSmpGain, t.edit, [] {}, true, key);
    Place(0, 3, 3);
    PanCell(app, ti, "vpan");
    Place(1, 0);
    SampleCell(app, kSmpFine, t.edit, [] {}, true, key);
    if (kick) {
        KickSynthSettings& ks = app.EditedKick();
        Place(1, 1);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.level * 100 + 0.5f));
        FloatCell(app, "klevel", "K.LEVEL", ks.level, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { ks.level = v; app.PushEditedKick(); }, ks.mode == 0, KickDef().level);
        if (ImGui::IsItemHovered()) Hint("K.LEVEL: how loud the built-in kick is (SAMPLE tab: SOURCE = SYNTH or LAYER).");
    }
    BodyEnd(kTabVoice);
}

void ContextPanel::DrawDrumEnv(AppState& app, int ti) {
    Track& t = app.CurrentPattern().tracks[ti];
    char buf[24];
    BodyBegin(1);
    {   // up over ATTACK, then away over DECAY: a SynthPatch that carries only these two draws it
        SynthPatch view;
        view.attack = t.edit.attackMs / 1000.0f; view.decay = t.drumDecay * 0.4f; view.sustain = 0.0f; view.release = 0.0f;
        DrawEnvelope(view, PictureBegin(), vis::kKnobMark[3]);
        if (ImGui::IsItemHovered()) Hint("How the hit starts (ATTACK) and how long it rings (DECAY).");
    }
    Place(0, 0, 6);
    SampleCell(app, kSmpAttack, t.edit, [] {}, true, SampleKey{});
    Place(0, 1, 1);
    std::snprintf(buf, sizeof(buf), "%.2fx", t.drumDecay);
    FloatCell(app, "decay", "DECAY", t.drumDecay, 0.25f, 2.0f, 0.05f, buf, [&](float v) { t.drumDecay = v; }, false, 1.0f);
    if (ImGui::IsItemHovered()) Hint("DECAY: how long the hit rings. 1.00x = as in the kit.");
    BodyEnd(kTabEnv);
}

void ContextPanel::DrawDrumSample(AppState& app, int ti) {
    Track& t = app.CurrentPattern().tracks[ti];
    const bool kick = t.slotIndex == static_cast<int>(DrumSlot::Kick);
    char buf[24];
    BodyBegin(kick ? 3 : 1);
    int nVar = 1; bool mixed = false;
    const int cur = DrumVariantNow(app, ti, &nVar, &mixed);
    const std::shared_ptr<const SampleBuffer> smp = app.SceneKitVariantBuffer(app.project.currentPattern, t.slotIndex, cur);
    const ImVec2 sz = PictureBegin();
    DrawWaveCard(app, "##drumPic", smp ? smp->data.data() : nullptr, smp ? smp->frames() : 0, smp ? smp->channels : 1, smp ? smp->sampleRate : kSampleRate, t.edit,
                 sz.x, sz.y, vis::kKnobMark[2], 0, kick ? "SYNTH KICK" : "NO SAMPLE", nullptr);

    Place(0, 0);
    if (!smp) std::snprintf(buf, sizeof(buf), "-"); else if (mixed) std::snprintf(buf, sizeof(buf), "MIXED"); else std::snprintf(buf, sizeof(buf), "%d / %d", cur + 1, nVar);
    const int dv = DiscreteCell("dvar", "SAMPLE", buf, nVar < 2);
    if (dv != 0 && nVar > 1) PickDrumVariant(app, ti, ((cur + (dv > 0 ? 1 : -1)) % nVar + nVar) % nVar, nVar);
    if (ImGui::IsItemHovered()) Hint("SAMPLE: the next sample of this drum in its kit, the same as < > beside its name.");
    const SampleKey none{};
    Place(0, 1, 4);
    SampleCell(app, kSmpStart, t.edit, [] {}, true, none);
    Place(0, 2, 5);
    SampleCell(app, kSmpLength, t.edit, [] {}, true, none);
    Place(0, 3, lk::kMoreSlot0 + lk::kMoreSmpDir);
    SampleCell(app, kSmpDirection, t.edit, [] {}, true, none);
    if (kick) {
        // built-in kick synth (v44.5.4: of the edited scene): sine + pitch sweep + click, tuned to the project key
        KickSynthSettings& ks = app.EditedKick();
        auto push = [&] { app.PushEditedKick(); };
        auto setF = [&](float& field, float v) { field = v; push(); };
        const bool off = ks.mode == 0;
        Place(1, 0);
        if (ks.keyLock) std::snprintf(buf, sizeof(buf), "%s %.0f Hz", kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)], KickKeyFrequency(app.project.randomizerKeyRoot));
        else std::snprintf(buf, sizeof(buf), "%.0f Hz", ks.pitchHz);
        FloatCell(app, "kpitch", "PITCH", ks.pitchHz, 30.0f, 100.0f, 1.0f, buf, [&](float v) { setF(ks.pitchHz, v); }, off || ks.keyLock, KickDef().pitchHz);
        if (ImGui::IsItemHovered()) Hint(off ? "PITCH of the built-in kick. SOURCE is SAMPLE now, so it is silent." : "PITCH of the built-in kick. K.LOCK takes it from the project key.");
        Place(1, 1);
        std::snprintf(buf, sizeof(buf), "%.1fx", ks.sweep);
        FloatCell(app, "ksweep", "SWEEP", ks.sweep, 1.0f, 10.0f, 0.1f, buf, [&](float v) { setF(ks.sweep, v); }, off, KickDef().sweep);
        Place(1, 2);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.click * 100 + 0.5f));
        FloatCell(app, "kclick", "CLICK", ks.click, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { setF(ks.click, v); }, off, KickDef().click);
        Place(1, 3);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.drive * 100 + 0.5f));
        FloatCell(app, "kdrive", "K.DRIVE", ks.drive, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { setF(ks.drive, v); }, off, KickDef().drive);

        static const char* kModes[3] = {"SAMPLE", "SYNTH", "LAYER"};
        Place(2, 0);
        int ms = DiscreteCell("kmode", "SOURCE", kModes[std::clamp(ks.mode, 0, 2)]);
        if (ms != 0) { app.PushUndo(); ks.mode = ((ks.mode + (ms > 0 ? 1 : -1)) % 3 + 3) % 3; push(); app.SetStatus(std::string("KICK SOURCE ") + kModes[ks.mode]); }
        if (ImGui::IsItemHovered()) Hint("SOURCE: SAMPLE = the kit's kick, SYNTH = the built-in kick, LAYER = both together.");
        Place(2, 1);
        int kl = DiscreteCell("klock", "K.LOCK", ks.keyLock ? "ON" : "OFF", off);   // C5: short name, 11 pt
        if (ImGui::IsItemHovered()) Hint("KEY LOCK: ON = the kick's PITCH follows the project key (its root note), OFF = PITCH is set by hand.");
        if (kl != 0 && !off) { app.PushUndo(); ks.keyLock = !ks.keyLock; push(); }
        Place(2, 2);
        std::snprintf(buf, sizeof(buf), "%.0f ms", ks.sweepMs);
        FloatCell(app, "ksweept", "SW TIME", ks.sweepMs, 5.0f, 150.0f, 1.0f, buf, [&](float v) { setF(ks.sweepMs, v); }, off, KickDef().sweepMs);   // C5: short name, 11 pt
        if (ImGui::IsItemHovered()) Hint("SWEEP TIME: how long the kick's pitch takes to fall from the start to its note.");
        Place(2, 3);
        std::snprintf(buf, sizeof(buf), "%.0f ms", ks.decayMs);
        FloatCell(app, "kdecay", "K.LEN", ks.decayMs, 80.0f, 1200.0f, 10.0f, buf, [&](float v) { setF(ks.decayMs, v); }, off, KickDef().decayMs);
        if (ImGui::IsItemHovered()) Hint("K.LEN: how long the built-in kick rings.");
    }
    BodyEnd(kTabOsc);
}

// ===========================================================================
// SAMPLER (v44.50)
// ===========================================================================

// The card on the left: the sample's name (click = the list of samples/), HEAR, the waveform with the START and END markers.
void ContextPanel::DrawSampleBlock(AppState& app, int ti, float width) {
    const int tgt = AppState::SampleTargetOfTrack(ti);   // v44.53: the sampler track, or the SAMPLE engine of a synth / the chord track
    if (tgt < -1) return;
    const SamplerPatch sp = app.GetSampleTarget(tgt);
    const bool synthTgt = tgt >= 0;
    BlockBegin("SAMPLE");
    const auto& names = app.SampleNames();
    const std::string label = sp.file.empty() ? std::string("(choose a sample)") : sp.file;
    int cur = -1;
    for (size_t i = 0; i < names.size(); ++i) if (names[i] == sp.file) cur = static_cast<int>(i);
    const int n = static_cast<int>(names.size());
    const SamplePtr smp = app.SampleFor(sp.file);
    // C4b: the same SAMPLE row as the drums and the transitions: [<] [name v] [>] [HEAR]
    SampleRowSpec ss;
    ss.id = "##smpRow"; ss.width = width; ss.label = label;
    ss.dot = app.SampleMissing(sp.file) ? IM_COL32(230, 90, 80, 255) : TrackColor(ti);
    ss.canStep = n >= 2; ss.canHear = smp != nullptr;
    std::string nameHint;
    if (app.SampleMissing(sp.file)) nameHint = sp.file + " is not in the samples folder next to the project any more. Put it back there, or pick another sample.";
    else nameHint = synthTgt ? "The sample this sound plays: a note plays it at its pitch (ROOT = unchanged). VOICE, FX, LFO, ENV, EQ and AUTO shape it like any synth sound. Click = the SAMPLES browser (this project, your library, Finder)."
                             : "The sample this scene plays. Click = the SAMPLES browser (this project, your library, Finder). Drop a .wav or .aif on the window to add one.";
    ss.nameHint = nameHint.c_str();
    ss.stepHint = "< > = the neighbour sample of this project (samples/ beside it), at once and silently";
    ss.hearHint = synthTgt ? "Play the note ROOT through this synth (its envelope, filter and LFO), once." : sp.mode == 2 ? "Play the loop once at the project tempo." : "Play the sample once at its ROOT note.";
    const SampleRowHit sh = SampleRow(ss);
    if (sh.step != 0 && n > 0) {
        const int base = cur >= 0 ? cur : (sh.step > 0 ? -1 : 0);   // no current one: > takes the first, < the last
        app.SetSamplerFile(names[static_cast<size_t>(((base + sh.step) % n + n) % n)], tgt);
    }
    if (sh.hear && smp) {
        const bool live = app.sequencer.IsPlaying() && app.EditIsPlaying();   // the engine holds the sound of the PLAYED scene; the edited one may not be playing
        const float hearBpm = app.HearTempo();
        if (!synthTgt) {
            const SamplePtr keyed = app.SampleForKey(sp.file, sp.keySemi);   // KEY: the shifted copy once it is ready
            if (!live) app.engine.SamplerSet(keyed ? keyed : smp, sp);
            app.engine.SamplerSetTempo(hearBpm);
            if (sp.mode == 2) app.engine.SamplerLoopPreview();   // a LOOP is heard once, at the project tempo
            else app.engine.SamplerNoteOn(sp.root, 0.9f);
        } else {   // v44.53: the note ROOT through the synth (envelope, filter, LFO ...), released after what the sample lasts
            const bool chord = tgt >= kNumSynthTracks;
            if (!live) { const SamplePtr keyed = app.SampleForKey(sp.file, sp.keySemi); app.engine.SynthSampleSet(tgt, keyed ? keyed : smp); app.engine.SynthPatchSet(tgt, app.EditedPatch(chord, tgt)); }   // KEY: the shifted copy once it is ready
            app.engine.SamplerSetTempo(hearBpm);
            SamplerVoice probe; probe.SetSample(smp); probe.SetPatch(sp);
            double ra, rb; probe.Region(ra, rb);
            const double rate = std::max(0.05, SamplerVoice::FitRate(*smp, sp, hearBpm, ra, rb));
            const double secs = (rb - ra) / std::max(1, smp->sampleRate) / rate;
            if (hearOffAt_ > 0.0) StopHear(app);
            const int8_t note = sp.root;
            if (chord) app.engine.ChordNoteOn(&note, 1, 0.9f, false, tgt - kNumSynthTracks); else app.engine.SynthNoteOn(tgt, sp.root, 0.9f, false);
            hearOffAt_ = ImGui::GetTime() + std::clamp(sp.mode == 1 ? secs / std::max(1, static_cast<int>(sp.slices ? sp.slices : std::max<int>(1, sp.markCount))) : secs, 0.2, 8.0);
            hearTgt_ = tgt;
        }
    }
    if (sh.open) app.OpenLibrary(AppState::LibTarget::Sampler, -1, tgt);   // C4b: the SAMPLES browser

    // waveform card (v44.52: the same card the drum tracks have)
    ImGui::Dummy(ImVec2(1, 3));
    {
        SampleEdit ed; ed.start = sp.start; ed.length = sp.decay;
        bool clicked = false;
        const bool marksMode = sp.mode == 1 && sp.slices == 0 && smp;   // v44.52.1: on HITS slices a click on the waveform edits the marks
        const char* msg = sp.file.empty() ? "CLICK TO CHOOSE A SAMPLE" : "FILE NOT FOUND - CLICK TO CHOOSE";
        WaveGesture g; g.lines = smp != nullptr; g.marks = marksMode;
        DrawWaveCard(app, "##smpWave", smp ? smp->data.data() : nullptr, smp ? smp->frames() : 0, smp ? smp->channels : 1, smp ? smp->sampleRate : kSampleRate, ed,
                     width, synthTgt ? std::clamp(ImGui::GetContentRegionAvail().y - 12.0f, 26.0f, 40.0f) : std::max(40.0f, cellSize_.y - 8.0f), TrackColor(ti), sp.mode == 1 ? sp.slices : 0, msg, &clicked,
                     marksMode ? sp.marks.data() : nullptr, marksMode ? sp.markCount : 0, &g);
        if (clicked) app.OpenLibrary(AppState::LibTarget::Sampler, -1, tgt);   // C4b: the same browser as the name (an empty card)
        if (g.begin) app.PushUndo();   // one Undo per drag
        if (g.edit) { SamplerPatch np = app.GetSampleTarget(tgt); np.start = g.start; np.decay = g.length; app.PutSampleTarget(tgt, np); }
        if (g.moveMark >= 0) waveDragMark_ = app.MoveSliceMark(g.moveMark, g.moveFrac, tgt);   // the mark may pass a neighbour: follow its new index
        if (g.addMark) app.AddSliceMark(g.frac, tgt);
        if (g.delMark) app.RemoveNearestSliceMark(g.frac, 10.0f / std::max(1.0f, width - 12.0f), tgt);
        if (g.menu) { waveMenuFrac_ = g.frac; waveMenuTgt_ = tgt; ImGui::OpenPopup("##waveMarks"); }
        if (ImGui::BeginPopup("##waveMarks")) {
            const float tol = 10.0f / std::max(1.0f, width - 12.0f);
            const SamplerPatch cp = app.GetSampleTarget(waveMenuTgt_);
            bool near = false; for (int i = 0; i < cp.markCount; ++i) if (std::fabs(cp.marks[static_cast<size_t>(i)] / 65535.0f - waveMenuFrac_) <= tol) near = true;
            if (ImGui::MenuItem("ADD A MARK HERE", nullptr, false, !near && cp.markCount < 32)) app.AddSliceMark(waveMenuFrac_, waveMenuTgt_);
            if (ImGui::MenuItem("DELETE THIS MARK", nullptr, false, near)) app.RemoveNearestSliceMark(waveMenuFrac_, tol, waveMenuTgt_);
            if (ImGui::MenuItem("CLEAR ALL MARKS", nullptr, false, cp.markCount > 0)) app.ClearSliceMarks(waveMenuTgt_);
            ImGui::EndPopup();
        }
    }
    BlockEnd();
}

// v44.52: the waveform card shared by the sampler and the drum tracks: the part that plays (START .. LENGTH) is lit, SLICES are
// marked, the white line is START and the coloured line the end. `data` null = nothing to show (emptyMsg is written instead).
void ContextPanel::DrawWaveCard(AppState& app, const char* id, const float* data, int frames, int channels, int sampleRate, const SampleEdit& ed,
                                float width, float bh, ImU32 tc, int slices, const char* emptyMsg, bool* clicked, const uint16_t* marks, int markCount, WaveGesture* gest) {
    (void)app;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(width, bh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hov = ImGui::IsItemHovered();
    const bool hasWave = data && frames >= 2;
    // C4b (d): with a sample the card is edited by hand; only an empty card opens the browser (the name always does)
    if (clicked && !hasWave && ImGui::IsItemClicked(ImGuiMouseButton_Left)) *clicked = true;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + width, p0.y + bh);
    dl->AddRectFilled(p0, p1, hov && clicked && !hasWave ? vis::kCellHover : vis::kCell, 5.0f);   // only an empty card is a button
    dl->AddRect(p0, p1, ColorAlpha(tc, 160), 5.0f);
    if (!data || frames < 2) {
        const char* msg = emptyMsg ? emptyMsg : "NO SAMPLE";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f), hov ? vis::kText : vis::kTextDim, msg);
        return;
    }
    const int ch = std::max(1, channels);
    const int cols = std::max(8, static_cast<int>(width) - 12);
    WavePeaks& wp = wave_[gest ? 0 : 1];   // the card at the left and the picture of the SAMPLE tab have their own widths
    std::vector<float>& wavePeaks = wp.peaks;
    if (wp.ptr != data || wp.frames != frames || static_cast<int>(wavePeaks.size()) != cols * 2) {   // once per sample (or per card width), not per frame
        wp.ptr = data; wp.frames = frames;
        wavePeaks.assign(static_cast<size_t>(cols) * 2, 0.0f);
        for (int c = 0; c < cols; ++c) {
            const int f0 = static_cast<int>(static_cast<int64_t>(frames) * c / cols), f1 = std::max(f0 + 1, static_cast<int>(static_cast<int64_t>(frames) * (c + 1) / cols));
            float lo = 0.0f, hi = 0.0f;
            for (int f = f0; f < f1 && f < frames; ++f) {
                float v = 0.0f;
                for (int k = 0; k < ch; ++k) v += data[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(k)];
                v /= static_cast<float>(ch);
                lo = std::min(lo, v); hi = std::max(hi, v);
            }
            wavePeaks[static_cast<size_t>(c) * 2] = lo; wavePeaks[static_cast<size_t>(c) * 2 + 1] = hi;
        }
    }
    const float x0 = p0.x + 6.0f, mid = (p0.y + p1.y) * 0.5f, amp = bh * 0.5f - 6.0f;
    const float st = std::clamp(ed.start, 0.0f, 0.95f);
    const float sx = x0 + st * (width - 12.0f);
    const float ex = x0 + std::min(1.0f, st + (1.0f - st) * std::clamp(ed.length, 0.02f, 1.0f)) * (width - 12.0f);
    dl->AddRectFilled(ImVec2(sx, p0.y + 2.0f), ImVec2(ex, p1.y - 2.0f), ColorAlpha(tc, 30));   // the part that plays
    for (int c = 0; c < cols; ++c) {
        const float x = x0 + static_cast<float>(c);
        const bool in = x >= sx && x <= ex;
        dl->AddLine(ImVec2(x, mid - wavePeaks[static_cast<size_t>(c) * 2 + 1] * amp), ImVec2(x, mid - wavePeaks[static_cast<size_t>(c) * 2] * amp - 1.0f), in ? tc : ColorAlpha(tc, 70));
    }
    if (slices > 1) {   // equal slices of the played part, numbered
        for (int i = 1; i < slices; ++i) {
            const float x = sx + (ex - sx) * static_cast<float>(i) / static_cast<float>(slices);
            dl->AddLine(ImVec2(x, p0.y + 3.0f), ImVec2(x, p1.y - 3.0f), IM_COL32(255, 255, 255, 90), 1.0f);
        }
        if (slices <= 16) for (int i = 0; i < slices; ++i) {
            char nb[8]; std::snprintf(nb, sizeof(nb), "%d", i + 1);
            const float x = sx + (ex - sx) * (static_cast<float>(i) + 0.5f) / static_cast<float>(slices);
            dl->AddText(ImVec2(x - ImGui::CalcTextSize(nb).x * 0.5f, p1.y - ImGui::GetTextLineHeight() - 2.0f), vis::kTextDim, nb);
        }
    }
    if (marks && markCount > 0) {   // v44.52.1: the marks of HITS slices (those outside the played part are dim)
        for (int i = 0; i < markCount; ++i) {
            const float x = x0 + marks[i] / 65535.0f * (width - 12.0f);
            const bool in = x >= sx - 0.5f && x < ex;
            dl->AddLine(ImVec2(x, p0.y + 3.0f), ImVec2(x, p1.y - 3.0f), in ? IM_COL32(255, 255, 255, 170) : IM_COL32(255, 255, 255, 50), 1.2f);
            if (in && markCount <= 24) { char nb[8]; std::snprintf(nb, sizeof(nb), "%d", i + 1); dl->AddText(ImVec2(x + 3.0f, p1.y - ImGui::GetTextLineHeight() - 2.0f), vis::kTextDim, nb); }
        }
    }
    // ---- C4b (d): gestures (the caller applies them) ----
    const float span = std::max(1.0f, width - 12.0f);
    const float mx = ImGui::GetIO().MousePos.x;
    const float mfrac = std::clamp((mx - x0) / span, 0.0f, 1.0f);
    auto nearMark = [&](float x) { int best = -1; float bd = 6.0f; for (int i = 0; i < markCount; ++i) { const float d = std::fabs(x0 + marks[i] / 65535.0f * span - x); if (d <= bd) { bd = d; best = i; } } return best; };
    int hoverWhat = 0;   // 1 START, 2 end, 3 a mark
    if (gest && hov && waveDrag_ == 0) {   // the nearest of START, the end and the marks within 5 px (review of PR 39: a mark by a line can be taken)
        float bd = 5.0f;
        if (gest->lines && std::fabs(mx - sx) <= bd) { bd = std::fabs(mx - sx); hoverWhat = 1; }
        if (gest->lines && std::fabs(mx - ex) < bd) { bd = std::fabs(mx - ex); hoverWhat = 2; }
        if (gest->marks && marks) { const int m = nearMark(mx); if (m >= 0 && std::fabs(x0 + marks[m] / 65535.0f * span - mx) < bd) hoverWhat = 3; }
    }
    if (gest && waveDrag_ != 0 && !ImGui::IsItemActive() && !ImGui::IsItemDeactivated() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) { waveDrag_ = 0; waveDragMark_ = -1; }   // the card went away mid-drag
    if (gest) {
        if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            waveDragMoved_ = false;
            waveDrag_ = hoverWhat ? hoverWhat : 4;
            waveDragMark_ = hoverWhat == 3 ? nearMark(mx) : -1;
        }
        if (ImGui::IsItemActive() && waveDrag_ != 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
            if (!waveDragMoved_ && waveDrag_ != 4) gest->begin = true;   // Undo only when something really moves
            waveDragMoved_ = true;
            const float endAbs = std::min(1.0f, st + (1.0f - st) * std::clamp(ed.length, 0.02f, 1.0f));
            if (waveDrag_ == 1) {   // START moves, the end stays where it is
                const float ns = std::clamp(mfrac, 0.0f, std::min(0.95f, endAbs - 0.01f));
                gest->edit = true; gest->start = ns; gest->length = std::clamp((endAbs - ns) / std::max(0.05f, 1.0f - ns), 0.02f, 1.0f);
            } else if (waveDrag_ == 2) {
                gest->edit = true; gest->start = ed.start; gest->length = std::clamp((mfrac - st) / std::max(0.05f, 1.0f - st), 0.02f, 1.0f);
            } else if (waveDrag_ == 3 && waveDragMark_ >= 0 && waveDragMark_ < markCount) {
                gest->moveMark = waveDragMark_; gest->moveFrac = mfrac;
            }
        }
        if (ImGui::IsItemDeactivated() && waveDrag_ != 0) {
            if (waveDrag_ == 4 && !waveDragMoved_ && gest->marks) { gest->addMark = true; gest->frac = mfrac; }   // a click on nothing
            waveDrag_ = 0; waveDragMark_ = -1;
        }
        if (gest->marks && hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && nearMark(mx) >= 0) { gest->delMark = true; gest->addMark = false; gest->frac = mfrac; }
        if (gest->marks && hov && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) { gest->menu = true; gest->frac = mfrac; }
        const int shown = waveDrag_ == 1 || waveDrag_ == 2 || waveDrag_ == 3 ? waveDrag_ : hoverWhat;
        if (shown) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    const bool hotStart = gest && (waveDrag_ == 1 || hoverWhat == 1), hotEnd = gest && (waveDrag_ == 2 || hoverWhat == 2);
    dl->AddLine(ImVec2(sx, p0.y + 3.0f), ImVec2(sx, p1.y - 3.0f), IM_COL32(255, 255, 255, 200), hotStart ? 3.0f : 1.5f);
    dl->AddLine(ImVec2(ex, p0.y + 3.0f), ImVec2(ex, p1.y - 3.0f), ColorAlpha(tc, 255), hotEnd ? 3.0f : 1.5f);
    const double secs = static_cast<double>(frames) / std::max(1, sampleRate);
    char info[48]; std::snprintf(info, sizeof(info), "%.2f s  %s%s", secs, ch == 2 ? "STEREO" : "MONO", ed.reverse ? "  REV" : "");
    dl->AddText(ImVec2(p1.x - ImGui::CalcTextSize(info).x - 8.0f, p0.y + 3.0f), vis::kTextDim, info);
    if (hov && waveDrag_ == 0) {
        if (gest && gest->marks) Hint("HITS slices: click = add a mark, drag a mark = move it, double-click a mark = delete it, right-click = menu.\nDrag the white line = START, the coloured line = the end. Each mark starts a slice; slice 1 is played by ROOT, slice 2 by ROOT + 1 ...");
        else if (gest && gest->lines) Hint("Drag the white line = START, the coloured line = the end (LENGTH): the same as the START and LENGTH knobs. Numbers mark SLICES.");
        else Hint("The sample of this track. The white line is START, the coloured line the end set by LENGTH. Numbers mark SLICES.");
    }
}

// v44.52: the knobs that edit a sample, identical on every instrument that plays one (drum tracks, the sampler, the SAMPLE engines).
void ContextPanel::SampleCell(AppState& app, SampleKnob which, SampleEdit& ed, const std::function<void()>& onChange, bool drum, const SampleKey& key) {
    char buf[24];
    switch (which) {
    case kSmpStart: {
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ed.start * 100 + 0.5f));
        FloatCell(app, "sstart", "START", ed.start, 0.0f, 0.95f, 0.01f, buf, [&](float v) { ed.start = v; onChange(); }, false, SampleEdit{}.start);
        if (ImGui::IsItemHovered()) Hint("Where in the sample the sound starts. Cut a silence or a pre-hit off the front.");
    } break;
    case kSmpLength: {
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ed.length * 100 + 0.5f));
        FloatCell(app, "sdecay", "LENGTH", ed.length, 0.02f, 1.0f, 0.02f, buf, [&](float v) { ed.length = v; onChange(); }, false, SampleEdit{}.length);
        if (ImGui::IsItemHovered()) Hint("How much of the sample, counted from START, plays before it fades out. 100% = to the end.");
    } break;
    case kSmpAttack: {
        std::snprintf(buf, sizeof(buf), "%.0f ms", ed.attackMs);
        FloatCell(app, "sattack", "ATTACK", ed.attackMs, 0.0f, 200.0f, 1.0f, buf, [&](float v) { ed.attackMs = v; onChange(); }, false, SampleEdit{}.attackMs);
        if (ImGui::IsItemHovered()) Hint("A fade-in. 0 = the sample's own start (a tiny click guard on drums). Longer = a softer, swelling start.");
    } break;
    case kSmpKey: {   // semitones that keep the speed
        if (!key.semi) return;
        if (*key.semi == 0) std::snprintf(buf, sizeof(buf), "0 st"); else std::snprintf(buf, sizeof(buf), "%+d st", static_cast<int>(*key.semi));
        FloatCell(app, "skey", "KEY", static_cast<float>(*key.semi), -12.0f, 12.0f, 1.0f, buf, [&](float v) { *key.semi = static_cast<int8_t>(std::lround(v)); onChange(); }, key.dim, 0.0f, true);
        if (ImGui::IsItemHovered()) {
            const char* what = drum ? "KEY: raises or lowers the drum sample in semitones while its length stays the same (TUNE changes both, like a record). Option+click = 0."
                                    : "KEY: raises or lowers the sample in semitones while it keeps its speed and length (the loop stays on the beat). Option+click = 0.";
            if (key.dim) Hint("%s\nNow: SOURCE is SYNTH, the built-in kick plays alone and has no sample to shift (LAYER shifts the sample part).", what);
            else if (key.pending) Hint("%s\nNow: preparing the shifted sample; the one you heard plays until it is ready.", what);
            else Hint("%s", what);
        }
    } break;
    case kSmpFine: {
        std::snprintf(buf, sizeof(buf), "%+d ct", static_cast<int>(ed.fineCents));
        FloatCell(app, "stune", "FINE", static_cast<float>(ed.fineCents), -100.0f, 100.0f, 1.0f, buf, [&](float v) { ed.fineCents = static_cast<int8_t>(std::lround(v)); onChange(); }, false, 0.0f);
        if (ImGui::IsItemHovered()) Hint("Fine tune in cents (100 = a semitone), on top of TUNE / ROOT.");
    } break;
    case kSmpGain: {
        std::snprintf(buf, sizeof(buf), "%+d dB", static_cast<int>(ed.gainDb));
        FloatCell(app, "sgain", "GAIN", static_cast<float>(ed.gainDb), -24.0f, 12.0f, 1.0f, buf, [&](float v) { ed.gainDb = static_cast<int8_t>(std::lround(v)); onChange(); }, false, 0.0f);
        if (ImGui::IsItemHovered()) Hint("Makes this sample quieter or louder before the track's VOLUME (a quiet recording, a hot one).");
    } break;
    case kSmpDirection: {
        int rv = DiscreteCell("srev", "DIRECT.", ed.reverse ? "REV" : "FWD");   // C5: short values, 11 pt
        if (rv != 0) { app.PushUndo(); ed.reverse = !ed.reverse; onChange(); }
        if (ImGui::IsItemHovered()) Hint("DIRECTION: FWD = the sample plays forward, REV = backwards.");
    } break;
    }
}

void ContextPanel::DrawSampler(AppState& app, int ti) {
    cellSize_.x = 62.0f;
    DrawSampleBlock(app, ti, 262.0f);
    DrawOutputBlock(app, ti);

    ImGui::BeginGroup();
    TabRow(app, ti);
    switch (ActiveTab(app.CurrentPattern().tracks[ti])) {
        case kTabFx: DrawFx(app, ti); break;
        case kTabEq: DrawEqTab(app, ti); break;
        case kTabAuto: DrawAuto(app, ti, ImGui::GetContentRegionAvail().x); break;
        case kTabOsc: DrawSampleTab(app, ti); break;
        case kTabEnv: DrawSamplerEnv(app, ti); break;
        default: DrawSamplerFilter(app, ti); break;
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 2));
}

// SAMPLE / LFO: what is played and how it is cut, the same for the SAMPLER and for the SAMPLE engine of a synth / the chord.
void ContextPanel::DrawSampleTab(AppState& app, int ti) {
    const int tgt = AppState::SampleTargetOfTrack(ti);   // v44.53: the same editor for the sampler track and for the SAMPLE engine of a synth / the chord
    if (tgt < -1) return;
    const bool synthTgt = tgt >= 0;
    SamplerPatch sp = app.GetSampleTarget(tgt);   // a copy: edited here, written back by push()
    char buf[24];
    auto push = [&] { app.PutSampleTarget(tgt, sp); };

    BodyBegin(4);
    const bool haveFile = app.SampleFor(sp.file) != nullptr;
    {   // the picture: the sample as it is cut; the LFO while a knob of its four is in hand
        const ImVec2 sz = PictureBegin();
        const float toolH = ImGui::GetFrameHeight() + (narrow_ ? 10.0f : 0.0f);   // the touch layout: under a finger
        const float btnH = sp.mode == 1 ? toolH + 4.0f : 0.0f;   // SLICES: FIND HITS and LAY OUT under it
        if (FourInHand() == 1) {
            if (synthTgt) DrawLfoPreview(TrackPatch(app, ti), ImVec2(sz.x, sz.y - btnH)); else DrawLfoPreview(SamplerView(sp), ImVec2(sz.x, sz.y - btnH));
        } else {
            const SamplePtr smp = app.SampleFor(sp.file);
            SampleEdit view; view.start = sp.start; view.length = sp.decay; view.reverse = sp.reverse;
            DrawWaveCard(app, "##smpPic", smp ? smp->data.data() : nullptr, smp ? smp->frames() : 0, smp ? smp->channels : 1, smp ? smp->sampleRate : kSampleRate, view,
                         sz.x, sz.y - btnH, vis::kKnobMark[2], sp.mode == 1 ? sp.slices : 0, "NO SAMPLE", nullptr,
                         sp.mode == 1 && sp.slices == 0 ? sp.marks.data() : nullptr, sp.markCount);
        }
        if (btnH > 0.0f) {
            const float bw = (sz.x - 6.0f) * 0.5f, by = body_.at.y + sz.y - toolH;
            ImGui::SetCursorScreenPos(ImVec2(body_.at.x, by));
            ImGui::BeginDisabled(!haveFile || sp.slices != 0);
            if (ToolButton("FIND HITS", "c:sfind", ImVec2(bw, toolH))) { app.SetStatus(app.FindSliceHits(hitSens_, tgt)); sp = app.GetSampleTarget(tgt); }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(sp.slices != 0 ? "FIND HITS works when SLICES is HITS (now the sample is cut into equal parts)."
                : "Finds the hits of the sample and puts a mark on each. It replaces the marks you have now (Undo brings them back). Then fine-tune on the waveform at the left: click = add a mark, right-click = remove the nearest one.");
            ImGui::SetCursorScreenPos(ImVec2(body_.at.x + bw + 6.0f, by));
            ImGui::BeginDisabled(!haveFile || tgt >= kNumSynthTracks);
            if (ToolButton("LAY OUT", "c:slay", ImVec2(bw, toolH))) { app.SetStatus(app.LayoutSamplerSlices(tgt)); sp = app.GetSampleTarget(tgt); }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Writes the slice notes on the steps so that the whole loop plays through in order at the project tempo (each slice lasts as many steps as it does at this tempo). The track gets the loop's length. Undo brings the old steps back.");
        }
    }
    SampleEdit ed;
    ed.start = sp.start; ed.length = sp.decay; ed.attackMs = sp.attackMs; ed.fineCents = sp.tuneCents; ed.gainDb = sp.gainDb; ed.reverse = sp.reverse;
    auto edited = [&] {
        sp.start = ed.start; sp.decay = ed.length; sp.attackMs = ed.attackMs; sp.tuneCents = ed.fineCents; sp.gainDb = ed.gainDb; sp.reverse = ed.reverse;
        push();
    };
    const SampleKey key{&sp.keySemi, app.ShiftPending(sp.file, sp.keySemi), false};   // KEY: the SAMPLER track and (format 21) the SAMPLE engines
    Place(0, 0, synthTgt ? lk::kMoreSlot0 + lk::kMoreSmpStart : 4);
    SampleCell(app, kSmpStart, ed, edited, false, key);
    Place(0, 1, synthTgt ? lk::kMoreSlot0 + lk::kMoreSmpLength : 5);
    SampleCell(app, kSmpLength, ed, edited, false, key);
    Place(0, 2, lk::kMoreSlot0 + lk::kMoreSmpRoot);
    static const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int rootMidi = sp.root;
    std::snprintf(buf, sizeof(buf), "%s%d", kNoteNames[((rootMidi % 12) + 12) % 12], rootMidi / 12 - 1);
    FloatCell(app, "sroot", "ROOT", static_cast<float>(sp.root), 24.0f, 96.0f, 1.0f, buf, [&](float v) { sp.root = static_cast<int8_t>(std::lround(v)); push(); }, sp.mode == 2, 60.0f);
    if (ImGui::IsItemHovered()) Hint(sp.mode == 1 ? "The note of the first slice; the next notes up play the next slices."
                                                  : "The note that plays the sample at its own pitch. A step on another note plays it higher or lower, like a keyboard.");
    Place(0, 3, synthTgt ? -1 : 7);
    SampleCell(app, kSmpKey, ed, edited, false, key);

    if (synthTgt) DrawPatchLfo(app, ti, 1); else DrawSamplerLfo(app, sp, push, 1);

    Place(2, 0, lk::kMoreSlot0 + lk::kMoreSmpMode);
    static const char* kModes[3] = {"ONE-SHOT", "SLICES", "LOOP"};
    int md = DiscreteCell("smode", "MODE", kModes[std::clamp<int>(sp.mode, 0, 2)]);
    if (md != 0) {
        app.PushUndo();
        sp.mode = static_cast<uint8_t>(((sp.mode + (md > 0 ? 1 : -1)) % 3 + 3) % 3);
        if (sp.mode == 2 && sp.fitBars < 0) sp.fitBars = 0;   // a loop is fitted to the tempo from the start (AUTO bars)
        push();
        app.SetStatus(sp.mode == 0 ? "SAMPLER: ONE-SHOT - EVERY STEP PLAYS THE SAMPLE FROM START"
                      : sp.mode == 1 ? "SAMPLER: SLICES - NOTE = SLICE NUMBER (ROOT = THE FIRST)" : "SAMPLER: LOOP - PLAYS WITH THE SCENE AT THE PROJECT TEMPO, STEPS ARE NOT USED");
    }
    if (ImGui::IsItemHovered()) Hint("ONE-SHOT: each step plays the sample, pitched by its note.\nSLICES: the sample is cut into equal parts, the step's note picks the part (ROOT = the first).\nLOOP: the sample plays by itself with the scene, fitted to whole bars of the project tempo. Steps are not used.");
    if (sp.mode == 1) {
        static const int kSl[5] = {4, 8, 16, 32, 0};   // 0 = HITS: the parts run between marks found in the sample
        int cur = 1; for (int i = 0; i < 5; ++i) if (kSl[i] == sp.slices) cur = i;
        if (kSl[cur] == 0) std::snprintf(buf, sizeof(buf), "HITS %d", static_cast<int>(sp.markCount)); else std::snprintf(buf, sizeof(buf), "%d", kSl[cur]);
        Place(2, 1);
        int sd = DiscreteCell("sslices", "SLICES", buf);
        if (sd != 0) { app.PushUndo(); sp.slices = static_cast<uint8_t>(kSl[((cur + (sd > 0 ? 1 : -1)) % 5 + 5) % 5]); push(); if (sp.slices == 0 && sp.markCount == 0) { app.SetStatus(app.FindSliceHits(hitSens_, tgt)); sp = app.GetSampleTarget(tgt); } }
        if (ImGui::IsItemHovered()) Hint("Cuts the part that plays (START / LENGTH) into this many equal slices, or HITS: slices that start where the sample has a hit (found by FIND HITS, corrected by hand on the waveform). Slice 1 is played by ROOT, slice 2 by ROOT + 1 ...");
        Place(2, 2);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(hitSens_ * 100 + 0.5f));
        FloatCell(app, "ssens", "SENS", hitSens_, 0.0f, 1.0f, 0.05f, buf, [&](float v) { hitSens_ = v; }, sp.slices != 0, 0.5f);
        if (ImGui::IsItemHovered()) Hint("How soft a hit may be and still get a mark (SLICES on HITS). Higher finds more (also ghost notes), lower only the loud hits. Press FIND HITS to search again.");
    }
    if (sp.mode != 0) {
        Place(2, 3);
        static const int kBars[6] = {-1, 0, 1, 2, 4, 8};   // -1 = off (native speed), 0 = auto
        int cur = 0; for (int i = 0; i < 6; ++i) if (kBars[i] == sp.fitBars) cur = i;
        if (sp.fitBars > 8) cur = 5;
        int autoBars = 0; double fileBpm = 0.0, rate = 1.0;
        const SamplePtr fitSmp = app.SampleFor(sp.file);
        if (fitSmp && sp.fitBars == 0) { double ra, rb; SamplerVoice probe; probe.SetSample(fitSmp); probe.SetPatch(sp); probe.Region(ra, rb); rate = SamplerVoice::FitRate(*fitSmp, sp, app.CurrentPattern().bpm, ra, rb, &autoBars, &fileBpm); }
        if (sp.fitBars < 0) std::snprintf(buf, sizeof(buf), "OFF");
        else if (sp.fitBars == 0) { if (autoBars > 0) std::snprintf(buf, sizeof(buf), "AUTO %dB", autoBars); else std::snprintf(buf, sizeof(buf), "AUTO"); }
        else std::snprintf(buf, sizeof(buf), "%d BAR%s", sp.fitBars, sp.fitBars > 1 ? "S" : "");
        int bd = DiscreteCell("sbars", sp.mode == 2 ? "BARS" : "FIT TO", buf);
        if (bd != 0) { app.PushUndo(); sp.fitBars = static_cast<int8_t>(kBars[((cur + (bd > 0 ? 1 : -1)) % 6 + 6) % 6]); push(); }
        if (ImGui::IsItemHovered()) {
            std::string now;
            if (sp.fitBars == 0 && fileBpm > 0.0) { char t[160]; std::snprintf(t, sizeof(t), "\nNow: the file name says %.0f BPM, so it plays at %.0f BPM (speed x%.2f), %d bar%s.", fileBpm, static_cast<double>(app.CurrentPattern().bpm), rate, autoBars, autoBars > 1 ? "s" : ""); now = t; }
            else if (sp.fitBars == 0 && autoBars > 0) { char t[160]; std::snprintf(t, sizeof(t), "\nNow: AUTO guessed %d bar%s (speed x%.2f). If that is wrong, pick the number of bars yourself.", autoBars, autoBars > 1 ? "s" : "", rate); now = t; }
            Hint("How many bars the played part lasts at the project tempo. The sample is sped up or slowed down (its pitch follows: no time-stretch) to fit.\nAUTO reads a tempo from the file name (\"170 bpm\"), otherwise picks the nearest of 1 / 2 / 4 / 8 / 16 bars. OFF = the sample's own speed.\nSLICES: each slice lasts (bars x 4 x steps per beat / slices) steps - put the notes that far apart.%s", now.c_str());
        }
    }
    Place(3, 0);
    SampleCell(app, kSmpFine, ed, edited, false, key);
    Place(3, 1);
    SampleCell(app, kSmpGain, ed, edited, false, key);
    Place(3, 2, lk::kMoreSlot0 + lk::kMoreSmpDir);
    SampleCell(app, kSmpDirection, ed, edited, false, key);
    if (synthTgt) { BodyEnd(kTabOsc); return; }   // a synth has its own voices
    Place(3, 3);
    int pv = DiscreteCell("spoly", "VOICES", sp.poly ? "POLY" : "MONO", sp.mode != 0);
    if (pv != 0 && sp.mode == 0) { app.PushUndo(); sp.poly = !sp.poly; push(); app.SetStatus(sp.poly ? "SAMPLER: HITS RING OVER EACH OTHER (4 VOICES)" : "SAMPLER: A NEW HIT CUTS THE PREVIOUS ONE"); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("MONO: a new hit cuts the previous one (a short, clean cut). POLY: up to four hits ring together. Only for ONE-SHOT.");
    BodyEnd(kTabOsc);
}


// ---- the sampler's VOICE tab (format 15): the filter cells of a synth, plus HIGH 12 ----
namespace {
float CutoffNorm(float hz) { return std::clamp(std::log(std::max(20.0f, hz) / 20.0f) / std::log(1000.0f), 0.0f, 1.0f); }   // 20 Hz .. 20 kHz, even per octave
float CutoffFromNorm(float n) { return n >= 0.999f ? kSamplerFilterOpenHz : std::clamp(20.0f * std::pow(1000.0f, n), 20.0f, kSamplerFilterOpenHz); }
void CutoffText(char* buf, size_t n, float hz, bool hp) {
    if (!hp && hz >= kSamplerFilterOpenHz) std::snprintf(buf, n, "OPEN");
    else if (hp && hz <= 20.0f) std::snprintf(buf, n, "OFF");
    else if (hz >= 1000.0f) std::snprintf(buf, n, "%.1f kHz", static_cast<double>(hz) / 1000.0);
    else std::snprintf(buf, n, "%d Hz", static_cast<int>(hz + 0.5f));
}
float TimeNorm(float sec, float top) { return std::sqrt(std::clamp(sec / top, 0.0f, 1.0f)); }   // time knobs: the same sqrt law as the synth cells
float TimeFromNorm(float n, float lo, float top) { return std::clamp(n * n * top, lo, top); }
void TimeText(char* buf, size_t n, float sec) {
    if (sec < 1.0f) std::snprintf(buf, n, "%d ms", static_cast<int>(sec * 1000.0f + 0.5f));
    else std::snprintf(buf, n, "%.2f s", static_cast<double>(sec));
}
// The response of the filter as it stands (no envelope): a 12 / 24 dB slope from CUTOFF with the resonance peak, on a log axis.
void DrawSamplerFilterCurve(const SamplerPatch& sp, ImVec2 size, ImU32 col, const viz::NoteClock& note) {
    const bool hp = sp.filterType == 3, open = hp ? sp.cutoffHz <= 20.0f : sp.cutoffHz >= kSamplerFilterOpenHz;
    viz::DrawFilterView("##sfcurve", size, sp.cutoffHz, sp.resonance, sp.filterType == 1 || sp.filterType == 2, hp, open, col, sp.filterEnv, sp.filterDecay, note);
}
}

void ContextPanel::DrawSamplerFilter(AppState& app, int ti) {
    SamplerPatch sp = app.GetSampleTarget(-1);
    auto push = [&] { app.PutSampleTarget(-1, sp); };
    const bool hp = sp.filterType == 3;
    char buf[24];
    BodyBegin(2);
    const viz::NoteClock note = sp.mode != 2 && app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                                    : viz::NoteClock{};   // a LOOP has no notes to follow
    DrawSamplerFilterCurve(sp, PictureBegin(), vis::kKnobMark[0], note);
    if (ImGui::IsItemHovered()) Hint("The sound after the filter: low frequencies on the left, high on the right. With ENV AMT the coloured curve and the dot show where it is now; grey = where the knobs stand.");
    Place(0, 0, 0);
    CutoffText(buf, sizeof(buf), sp.cutoffHz, hp);
    FloatCell(app, "sfcut", "CUTOFF", CutoffNorm(sp.cutoffHz), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.cutoffHz = CutoffFromNorm(v); push(); }, false, hp ? 0.0f : 1.0f);
    if (ImGui::IsItemHovered()) Hint(hp ? "Where the high-pass starts: everything below it is cut. All the way down = OFF (the sample passes untouched)."
                                       : "Where the filter starts to cut the highs. All the way up = OPEN (the sample passes untouched).");
    Place(0, 1, 1);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.resonance * 100.0f + 0.5f));
    FloatCell(app, "sfres", "RESO", sp.resonance, 0.0f, 0.99f, 0.02f, buf, [&](float v) { sp.resonance = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("A peak at the cutoff: the higher, the more it sings (at the top it whistles by itself).");
    Place(0, 2, lk::kLfoXSlot0 + 5);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.filterEnv * 100.0f + 0.5f));
    FloatCell(app, "sfenv", "ENV AMT", sp.filterEnv, 0.0f, 1.0f, 0.05f, buf, [&](float v) { sp.filterEnv = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("How far each hit opens the filter (100% = five times the cutoff) before it closes again over FLT DEC. On a LOOP every pass opens it.");
    Place(0, 3, lk::kMoreSlot0 + lk::kMoreFltDecay);
    TimeText(buf, sizeof(buf), sp.filterDecay);
    FloatCell(app, "sfdec", "FLT DEC", sp.filterDecay, 0.01f, 2.0f, 0.02f, buf, [&](float v) { sp.filterDecay = v; push(); }, false, 0.2f);
    if (ImGui::IsItemHovered()) Hint("How fast the filter closes again after a hit (with ENV AMT above 0).");
    Place(1, 0);
    int td = DiscreteCell("sftype", "FILTER", SamplerFilterTypeName(sp.filterType));
    if (td != 0) {
        app.PushUndo();
        const bool wasHp = hp;
        sp.filterType = static_cast<uint8_t>(((sp.filterType + (td > 0 ? 1 : -1)) % kNumSamplerFilterTypes + kNumSamplerFilterTypes) % kNumSamplerFilterTypes);
        const bool nowHp = sp.filterType == 3;
        // an OPEN low-pass becomes an OFF high-pass and back, so a change of type alone never silences the sample
        if (nowHp && !wasHp && sp.cutoffHz >= kSamplerFilterOpenHz) sp.cutoffHz = 20.0f;
        else if (!nowHp && wasHp && sp.cutoffHz <= 20.0f) sp.cutoffHz = kSamplerFilterOpenHz;
        push();
        app.SetStatus(std::string("SAMPLER FILTER: ") + SamplerFilterTypeName(sp.filterType));
    }
    if (ImGui::IsItemHovered()) Hint("LOW 12: a soft low-pass. LOW 24: steeper, darker. ACID: the 303-style filter. HIGH 12: a high-pass, takes the lows out (a loop, a vocal).");
    Place(1, 1);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.keytrack * 100.0f + 0.5f));
    FloatCell(app, "sfkey", "KEYTRK", sp.keytrack, 0.0f, 1.0f, 0.05f, buf, [&](float v) { sp.keytrack = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("Notes above ROOT open the filter further (100% = it follows the note exactly), notes below close it.");
    BodyEnd(kTabVoice);
    WindowHint("FILTER: CUTOFF / RESO shape the tone. ENV AMT + FLT DEC open the filter on every hit. KEYTRK: higher notes brighter. AUTO draws CUTOFF / RESO.");   // C5: info line
}

// The pictures of the ENV and the LFO are the synths' own: a SynthPatch that carries only the sampler's values.
SynthPatch ContextPanel::SamplerView(const SamplerPatch& sp) {
    SynthPatch view;
    view.attack = sp.attackMs / 1000.0f; view.decay = sp.envDecay; view.sustain = sp.sustain; view.release = sp.ReleaseIsEnd() ? 2.0f : sp.release;
    view.lfoTarget = sp.lfoTarget == 1 ? LfoTarget::Cutoff : sp.lfoTarget == 2 ? LfoTarget::Pitch : sp.lfoTarget == 3 ? LfoTarget::Volume : LfoTarget::Off;
    view.lfoRateHz = sp.lfoRate; view.lfoDepth = sp.lfoDepth; view.lfoShape = static_cast<Waveform>(std::clamp<int>(sp.lfoShape, 0, 3));
    return view;
}

void ContextPanel::DrawSamplerEnv(AppState& app, int ti) {
    SamplerPatch sp = app.GetSampleTarget(-1);
    auto push = [&] { app.PutSampleTarget(-1, sp); };
    const bool loop = sp.mode == 2;
    char buf[24];
    BodyBegin(1);
    const viz::NoteClock note = !loop && app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                             : viz::NoteClock{};
    DrawEnvelope(SamplerView(sp), PictureBegin(), loop ? vis::kLineHi : vis::kKnobMark[3], note.on, note.since, note.gate);
    if (ImGui::IsItemHovered()) Hint(loop ? "A LOOP keeps playing with the scene: only ATTACK fades it in, the rest of the ENV does not shape it (the LFO moves its CUTOFF and VOLUME)."
                                          : "The level of each hit: up over ATTACK, down to SUSTAIN over DECAY, held while the step lasts, then RELEASE.");
    Place(0, 0, 6);
    std::snprintf(buf, sizeof(buf), "%.0f ms", static_cast<double>(sp.attackMs));
    FloatCell(app, "seatk", "ATTACK", TimeNorm(sp.attackMs, 2000.0f), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.attackMs = std::round(TimeFromNorm(v, 0.0f, 2000.0f)); push(); }, false, TimeNorm(SamplerPatch{}.attackMs, 2000.0f));
    if (ImGui::IsItemHovered()) Hint("A fade-in at the start of each hit (a LOOP: when it starts). 0 = the sample's own start; longer = a softer, swelling start (up to 2 s).");
    Place(0, 1, lk::kLfoXSlot0 + 2);
    TimeText(buf, sizeof(buf), sp.envDecay);
    FloatCell(app, "sedec", "DECAY", TimeNorm(sp.envDecay, 4.0f), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.envDecay = TimeFromNorm(v, 0.005f, 4.0f); push(); }, loop || sp.sustain >= 1.0f, TimeNorm(0.3f, 4.0f));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the hit falls from the top to SUSTAIN. Nothing to fall with SUSTAIN at 100%.");
    Place(0, 2, lk::kLfoXSlot0 + 3);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.sustain * 100.0f + 0.5f));
    FloatCell(app, "sesus", "SUSTAIN", sp.sustain, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.sustain = v; push(); }, loop, 1.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The level the hit holds while the step lasts (draw a longer step = a longer note). 100% = the sample at full level.");
    Place(0, 3, lk::kLfoXSlot0 + 4);
    if (sp.ReleaseIsEnd()) std::snprintf(buf, sizeof(buf), "END"); else TimeText(buf, sizeof(buf), sp.release);
    FloatCell(app, "serel", "RELEASE", TimeNorm(sp.release, kSamplerReleaseEnd), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.release = v >= 0.999f ? kSamplerReleaseEnd : TimeFromNorm(v, 0.005f, kSamplerReleaseEnd * 0.98f); push(); }, loop, 1.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the hit fades out when its step ends. All the way up = END: the step's length is not used, the sample plays to its end (as before).");
    BodyEnd(kTabEnv);
    WindowHint(loop ? "LOOP: the sample plays by itself: ATTACK fades it in, DECAY / SUSTAIN / RELEASE are not used. The LFO moves its CUTOFF and VOLUME." : "The step's length is how long a hit holds (SUSTAIN), then RELEASE. RELEASE at END = the whole sample, whatever the step's length.");
}

void ContextPanel::DrawSamplerLfo(AppState& app, SamplerPatch& sp, const std::function<void()>& push, int four) {
    char buf[24];
    Place(four, 0, lk::kLfoXSlot0 + 1);
    int lt = DiscreteCell("sltgt", "LFO TO", SamplerLfoTargetName(sp.lfoTarget));
    if (lt != 0) { app.PushUndo(); sp.lfoTarget = static_cast<uint8_t>(((sp.lfoTarget + (lt > 0 ? 1 : -1)) % kNumSamplerLfoTargets + kNumSamplerLfoTargets) % kNumSamplerLfoTargets); push(); app.SetStatus(std::string("SAMPLER LFO: ") + SamplerLfoTargetName(sp.lfoTarget)); }
    if (ImGui::IsItemHovered()) Hint("What the LFO moves: OFF, CUTOFF (the filter, +-3 octaves at full depth), PITCH (+-1 octave), VOLUME.");
    const bool lfoOff = sp.lfoTarget == 0;
    Place(four, 1, lk::kLfoXSlot0);
    int ls = DiscreteCell("slshape", "SHAPE", SamplerLfoShapeName(sp.lfoShape), lfoOff);
    if (ls != 0) { app.PushUndo(); sp.lfoShape = static_cast<uint8_t>(((sp.lfoShape + (ls > 0 ? 1 : -1)) % kNumSamplerLfoShapes + kNumSamplerLfoShapes) % kNumSamplerLfoShapes); push(); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The shape of the wave: SINE, TRI(angle), SAW, SQUARE.");
    Place(four, 2, lk::kLfoSlot0);
    std::snprintf(buf, sizeof(buf), sp.lfoRate < 1.0f ? "%.2f Hz" : "%.1f Hz", static_cast<double>(sp.lfoRate));
    const float rateNorm = std::log(sp.lfoRate / 0.05f) / std::log(400.0f);
    FloatCell(app, "slrate", "RATE", rateNorm, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.lfoRate = std::clamp(0.05f * std::pow(400.0f, v), 0.05f, 20.0f); push(); }, lfoOff, std::log(2.0f / 0.05f) / std::log(400.0f));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the LFO moves: 0.05 Hz (one wave in 20 s) to 20 Hz.");
    Place(four, 3, lk::kLfoSlot0 + 1);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.lfoDepth * 100.0f + 0.5f));
    FloatCell(app, "sldep", "DEPTH", sp.lfoDepth, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.lfoDepth = v; push(); }, lfoOff, 0.3f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How far the LFO moves its target.");
}

// ===========================================================================
// SYNTH / CHORD SOUND
// ===========================================================================

void ContextPanel::ApplyPresetToTrack(AppState& app, int ti, int idx) {
    const int slot = PresetSlotForTrack(ti);
    const int total = static_cast<int>(AllSynthPresets().size() + app.CustomSynthPresetNamesCached().size());
    if (idx < 0 || idx >= total) return;
    bool oldChord = app.synthViewChordSlot;
    int oldSynth = app.prSynthIndex;
    const int oldLane = app.chordLane;
    app.synthViewChordSlot = IsChordTrack(ti);
    if (!IsChordTrack(ti)) app.prSynthIndex = SynthSlotForTrack(ti);
    else app.chordLane = ChordLaneOfTrack(ti);   // CHORD 2: the preset goes to this chord track
    app.ApplySynthPreset(idx);
    app.synthViewChordSlot = oldChord;
    app.prSynthIndex = oldSynth;
    app.chordLane = oldLane;
    lastPreset_[slot] = idx;
}

int ContextPanel::CurrentPreset(AppState& app, int ti) { return browser_.IndexOf(app, TrackPatch(app, ti), lastPreset_[PresetSlotForTrack(ti)]); }

void ContextPanel::DrawPresetBlock(AppState& app, int ti, float width) {
    const SynthPatch& patch = TrackPatch(app, ti);

    BlockBegin("PRESET");
    const float arrowW = 26.0f;
    const int cur = CurrentPreset(app, ti);
    // < > step through the category the browser was last left on; the wide button in the middle opens the browser
    if (ArrowKey("##<presetPrev", ImGuiDir_Left, ImVec2(arrowW, 0))) { int n = browser_.Step(app, cur, -1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
    ImGui::SameLine(0, 4);
    {
        const float bw = width - arrowW * 2 - 8.0f - 48.0f;
        const PresetBrowser::Item* it = cur >= 0 ? browser_.Find(app, cur) : nullptr;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float bh = ImGui::GetFrameHeight();
        if (ImGui::InvisibleButton("##presetOpen", ImVec2(bw, bh))) browser_.Open(app, ti, cur);
        const bool hov = ImGui::IsItemHovered();
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        const ImVec2 p1(p0.x + bw, p0.y + bh);
        bdl->AddRectFilled(p0, p1, hov ? vis::kCellHover : vis::kCell, 4.0f);
        bdl->AddRect(p0, p1, hov ? vis::kAccent : vis::kLineHi, 4.0f);
        bdl->AddCircleFilled(ImVec2(p0.x + 10, p0.y + bh * 0.5f), 3.5f, it ? PresetBrowser::CategoryColor(it->category) : vis::kTextDim);
        ImGui::PushClipRect(ImVec2(p0.x + 20, p0.y), ImVec2(p1.x - 16, p1.y), true);
        bdl->AddText(ImVec2(p0.x + 20, p0.y + (bh - ImGui::GetTextLineHeight()) * 0.5f), it ? vis::kText : vis::kTextDim, it ? it->name.c_str() : "- custom -");
        ImGui::PopClipRect();
        bdl->AddTriangleFilled(ImVec2(p1.x - 14, p0.y + bh * 0.5f - 2), ImVec2(p1.x - 6, p0.y + bh * 0.5f - 2), ImVec2(p1.x - 10, p0.y + bh * 0.5f + 3), vis::kTextDim);
        if (hov) Hint("Open the preset browser (categories, search, favorites)");
    }
    ImGui::SameLine(0, 4);
    if (ArrowKey("##>presetNext", ImGuiDir_Right, ImVec2(arrowW, 0))) { int n = browser_.Step(app, cur, +1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
    ImGui::SameLine(0, 4);
    if (ImGui::Button("SAVE##presetSave", ImVec2(44, 0))) { presetName_[0] = '\0'; ImGui::OpenPopup("PresetSaveName"); }
    if (ImGui::IsItemHovered()) Hint("Save the current sound as a named preset (appears under MY PRESETS)");
    if (NamePrompt("PresetSaveName", presetName_, sizeof(presetName_), "PRESET NAME")) {
        bool oldChord = app.synthViewChordSlot;
        int oldSynth = app.prSynthIndex;
        const int oldLane = app.chordLane;
        app.synthViewChordSlot = IsChordTrack(ti);
        if (!IsChordTrack(ti)) app.prSynthIndex = SynthSlotForTrack(ti);
        else app.chordLane = ChordLaneOfTrack(ti);
        app.SaveCurrentSynthAsPreset(presetName_);
        browser_.Forget();
        const auto& mine = app.CustomSynthPresetNamesCached();   // an unchanged preset saved under a new name: show the new one
        const auto at = std::find(mine.begin(), mine.end(), SanitizePresetFileName(presetName_));
        if (at != mine.end()) lastPreset_[PresetSlotForTrack(ti)] = static_cast<int>(AllSynthPresets().size()) + static_cast<int>(at - mine.begin());
        app.synthViewChordSlot = oldChord;
        app.prSynthIndex = oldSynth;
        app.chordLane = oldLane;
    }

    // ENGINE button: waveform icon + engine name; click cycles the engine type
    ImGui::Dummy(ImVec2(1, 3));
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool sampleEng = patch.engineType == SynthEngineType::Sample;
    float bh = sampleEng ? 26.0f : cellSize_.y - 8.0f;   // v44.53: on SAMPLE the engine bar is one line, the room goes to the sample card below
    ImGui::InvisibleButton("##engine", ImVec2(width, bh));
    bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { app.PushSoundUndo(); AdjustTrackPatchParam(app, ti, 0, 1, false); }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { app.PushSoundUndo(); AdjustTrackPatchParam(app, ti, 0, -1, false); }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p1(p0.x + width, p0.y + bh);
    dl->AddRectFilled(p0, p1, hov ? vis::kCellHover : vis::kCell, 5.0f);
    dl->AddRect(p0, p1, IM_COL32(242, 163, 61, 160), 5.0f);
    DrawWaveIcon(dl, ImVec2(p0.x + 8, p0.y + 6), ImVec2(p0.x + 62, p1.y - 6), patch, vis::kAccent);
    dl->AddText(ImVec2(p0.x + 70, sampleEng ? p0.y + (bh - ImGui::GetTextLineHeight()) * 0.5f : p0.y + 7), vis::kText, SynthEngineTypeName(patch.engineType));
    const char* sub = patch.engineType == SynthEngineType::Subtractive ? WaveformName(patch.waveform)
                    : patch.engineType == SynthEngineType::Wavetable ? kWavetableBankNames[std::clamp(patch.wavetableBank, 0, kNumWavetableBanks - 1)]
                    : patch.engineType == SynthEngineType::Sample ? (patch.sample.HasFile() ? "your own file" : "no sample yet")
                    : "4-OP";
    if (sampleEng) dl->AddText(ImVec2(p0.x + 70 + ImGui::CalcTextSize("SAMPLE").x + 10.0f, p0.y + (bh - ImGui::GetTextLineHeight()) * 0.5f), vis::kTextDim, sub);
    else dl->AddText(ImVec2(p0.x + 70, p0.y + 7 + ImGui::GetTextLineHeight() + 1), vis::kTextDim, sub);
    if (hov) Hint("Engine: click = next, right-click = previous\n(Subtractive / FM / Wavetable / Sample: plays a file of your own at the pitch of the note)");
    if (sampleEng && narrow_) { BlockEnd(); DrawSampleBlock(app, ti, width); return; }   // the tabs are under this row: the sample goes beside the preset, not under it
    if (sampleEng) { ImGui::Dummy(ImVec2(1, 3)); DrawSampleBlock(app, ti, width); }   // v44.53: the sample of this sound (file, HEAR, MINE, waveform)
    BlockEnd();
}

void ContextPanel::DrawPatchLfo(AppState& app, int ti, int four) {
    PatchAt(app, ti, four, 0, lk::kLfoXSlot0 + 1, "LFO TARGET");
    PatchAt(app, ti, four, 1, lk::kLfoXSlot0, "LFO SHAPE");
    PatchAt(app, ti, four, 2, lk::kLfoSlot0, "LFO RATE");
    PatchAt(app, ti, four, 3, lk::kLfoSlot0 + 1, "LFO DEPTH");
}

void ContextPanel::DrawSound(AppState& app, int ti) {
    // ---- left: PRESET (+ engine button) and the two values you always want in reach ----
    cellSize_.x = 62.0f;
    DrawPresetBlock(app, ti, 262.0f);
    DrawOutputBlock(app, ti);   // C3 part 3: LEVEL + PAN of the channel

    ImGui::BeginGroup();
    TabRow(app, ti);
    const SynthPatch& patch = TrackPatch(app, ti);
    const bool sampleEngine = patch.engineType == SynthEngineType::Sample, fm = patch.engineType == SynthEngineType::FM, wt = patch.engineType == SynthEngineType::Wavetable;
    // sound views: where this track's newest note is while its scene plays on LIVE (no dot otherwise)
    const viz::NoteClock note = app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                    : viz::NoteClock{};
    const int more = lk::kMoreSlot0;
    switch (ActiveTab(app.CurrentPattern().tracks[ti])) {
        case kTabFx: DrawFx(app, ti); break;
        case kTabEq: DrawEqTab(app, ti); break;
        case kTabAuto: DrawAuto(app, ti, ImGui::GetContentRegionAvail().x); break;
        case kTabChords: DrawChords(app, ti); break;
        case kTabOsc: {
            if (sampleEngine) { DrawSampleTab(app, ti); break; }
            BodyBegin(4);
            {
                const ImVec2 sz = PictureBegin(), at = ImGui::GetCursorScreenPos();
                const float half = sz.x * 0.5f - 2.0f;
                ImGui::Dummy(ImVec2(half, sz.y));
                if (ImGui::IsItemHovered()) Hint("The wave of the engine: %s.", SynthEngineTypeName(patch.engineType));
                ImDrawList* dl = ImGui::GetWindowDrawList();
                vis::DrawWell(dl, at, ImVec2(at.x + half, at.y + sz.y));
                DrawWaveIcon(dl, ImVec2(at.x + 8.0f, at.y + sz.y * 0.18f), ImVec2(at.x + half - 8.0f, at.y + sz.y * 0.82f), patch, vis::kKnobMark[2]);
                ImGui::SetCursorScreenPos(ImVec2(at.x + half + 4.0f, at.y));
                DrawLfoPreview(patch, ImVec2(half, sz.y));
                if (ImGui::IsItemHovered()) Hint("The LFO: a slow wave that moves what LFO TO says. The dot is where it is now.");
            }
            if (wt) {
                PatchAt(app, ti, 0, 0, more + lk::kMoreOscWave, "WAVETABLE");
                PatchAt(app, ti, 0, 1, more + lk::kMoreWtPos, "POSITION");
            } else {
                PatchAt(app, ti, 0, 0, more + lk::kMoreOsc2Wave, "OSC2 WAVE");
                PatchAt(app, ti, 0, 1, more + lk::kMoreOsc2Level, "OSC2 LEVEL");
            }
            PatchAt(app, ti, 0, 2, more + lk::kMoreUnison, "UNISON");
            PatchAt(app, ti, 0, 3, more + lk::kMoreNoise, "NOISE");
            DrawPatchLfo(app, ti, 1);
            PatchAt(app, ti, 2, 0, more + lk::kMoreEngine, "ENGINE");
            PatchAt(app, ti, 2, 1, more + lk::kMoreOscWave, "WAVEFORM");
            PatchAt(app, ti, 2, 2, -1, "OSC2 SEMI");
            PatchAt(app, ti, 2, 3, -1, "OSC2 DETUNE");
            PatchAt(app, ti, 3, 0, -1, "UNI SPREAD");
            PatchAt(app, ti, 3, 1, -1, "SUB OCT");
            PatchAt(app, ti, 3, 2, -1, "PHASE SYNC");
            PatchAt(app, ti, 3, 3, -1, "DRIFT");
            BodyEnd(kTabOsc);
            char uni[160];   // C5: the explanation is in the info line while the mouse is over the panel
            std::snprintf(uni, sizeof uni, "UNISON: detuned copies of the voice (up to %d, chords %d per note). SUB / NOISE / OSC DRV work on every engine.",
                          kMaxUnisonVoices, ChordVoice::kMaxChordUnison);
            WindowHint(uni);
            break;
        }
        case kTabEnv:
            BodyBegin(sampleEngine ? 3 : 2);
            DrawEnvelope(patch, PictureBegin(), vis::kKnobMark[3], note.on, note.since, note.gate);
            if (ImGui::IsItemHovered()) Hint("The level of each note: up over ATTACK, down to SUSTAIN over DECAY, held while the step lasts, then RELEASE. The dot = the note that plays now.");
            PatchAt(app, ti, 0, 0, 4, "ATTACK");
            PatchAt(app, ti, 0, 1, 5, "DECAY");
            PatchAt(app, ti, 0, 2, 6, "SUSTAIN");
            PatchAt(app, ti, 0, 3, 7, "RELEASE");
            PatchAt(app, ti, 1, 0, lk::kLfoXSlot0 + 4, "UNI DETUNE");
            PatchAt(app, ti, 1, 1, lk::kLfoXSlot0 + 5, "SUB LEVEL");
            PatchAt(app, ti, 1, 2, lk::kLfoXSlot0 + 3, "GLIDE");
            Place(1, 3, 3);
            PanCell(app, ti, "vpan");
            if (sampleEngine) {   // its OSC tab is full of the sample: the layers stand beside DETUNE and SUB
                PatchAt(app, ti, 2, 0, more + lk::kMoreUnison, "UNISON");
                PatchAt(app, ti, 2, 1, more + lk::kMoreNoise, "NOISE");
                PatchAt(app, ti, 2, 2, -1, "UNI SPREAD");
                PatchAt(app, ti, 2, 3, -1, "SUB OCT");
            }
            BodyEnd(kTabEnv);
            break;
        default:
            BodyBegin(fm ? 4 : 2);
            if (fm) {   // no filter on this engine: the operators make the tone
                const ImVec2 sz = PictureBegin(), at = ImGui::GetCursorScreenPos();
                ImGui::Dummy(sz);
                if (ImGui::IsItemHovered()) Hint("The four operators and how ALGO wires them: a filled one is heard, an outlined one shapes the one it leads to.");
                vis::DrawWell(ImGui::GetWindowDrawList(), at, ImVec2(at.x + sz.x, at.y + sz.y));
                DrawFmPicture(ImGui::GetWindowDrawList(), at, ImVec2(at.x + sz.x, at.y + sz.y), patch.fmAlgorithm, vis::kKnobMark[0]);
                static const char* const kLevel[4] = {"OP1 LEVEL", "OP2 LEVEL", "OP3 LEVEL", "OP4 LEVEL"};
                static const char* const kRatio[4] = {"OP1 RATIO", "OP2 RATIO", "OP3 RATIO", "OP4 RATIO"};
                PatchAt(app, ti, 0, 0, more + lk::kMoreFmRange, "MOD RANGE");
                PatchAt(app, ti, 0, 1, -1, "MOD ENV");
                PatchAt(app, ti, 0, 2, -1, "ALGORITHM");
                PatchAt(app, ti, 0, 3, -1, "DRIVE");
                for (int i = 0; i < 4; ++i) PatchAt(app, ti, 1, i, -1, kLevel[i]);
                for (int i = 0; i < 4; ++i) PatchAt(app, ti, 2, i, -1, kRatio[i]);
                PatchAt(app, ti, 3, 0, -1, "VOLUME");
            } else {
                viz::DrawFilterView("##vizfilt", PictureBegin(), patch.cutoffHz, patch.resonance, patch.filter24 || patch.acid, false, false,
                                    vis::kKnobMark[0], patch.envAmount, patch.filterDecay, note);
                if (ImGui::IsItemHovered()) Hint("The sound after the filter: lows on the left, highs on the right. Grey = where the knobs stand; the coloured curve and the dot = where the filter is now (ENV AMT opens it on every note, FLT DEC closes it).");
                PatchAt(app, ti, 0, 0, 0, "CUTOFF");
                PatchAt(app, ti, 0, 1, 1, "RESONANCE");
                PatchAt(app, ti, 0, 2, lk::kLfoXSlot0 + 2, "ENV AMT");
                PatchAt(app, ti, 0, 3, more + lk::kMoreFltDecay, "FILT DECAY");
                PatchAt(app, ti, 1, 0, -1, "FILTER");
                PatchAt(app, ti, 1, 1, -1, "KEYTRACK");
                PatchAt(app, ti, 1, 2, -1, "DRIVE");
                PatchAt(app, ti, 1, 3, -1, "VOLUME");
                WindowHint("CUTOFF / RESO shape the tone, ENV AMT + FLT DEC make it open and close on every note, FILTER 24 dB is steeper, ACID is the 303-style filter where accented steps open it further, KEYTRK makes high notes brighter.");
            }
            BodyEnd(kTabVoice);
            break;
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 2));
}

// ===========================================================================
// AUTO (v44.39): curves of this instrument's knobs over the SCENE's loop -- the same parameter rows a brick has on its PARAM page.
// THROW ONTO THE TRACK moves them into the brick.
// ===========================================================================

void ContextPanel::DrawAuto(AppState& app, int ti, float availW) {
    Pattern& pat = app.CurrentPattern();
    if (!AutoParamValid(ti, autoParam_)) { autoParam_ = 0; for (int p = 0; p < kNumAutoParams; ++p) if (AutoParamValid(ti, p)) { autoParam_ = p; break; } }
    const ImU32 col = colors::kParam;
    const float fh = ImGui::GetFrameHeight();

    // the knobs of this instrument; a star = the scene already moves it
    for (int p = 0, shown = 0; p < kNumAutoParams; ++p) {
        if (!AutoParamValid(ti, p)) continue;
        const int k = pat.params.Find(ti, p);
        const bool moves = k >= 0 && pat.params.row[k].lane.Any();
        std::string lb = std::string(AutoParamName(p)) + (moves ? " *" : "");
        if (shown++ > 0) ImGui::SameLine(0, 4);
        if (ToggleButton(lb.c_str(), autoParam_ == p, ImVec2(0, 0), ToggleTab())) autoParam_ = p;
        if (ImGui::IsItemHovered()) Hint("%s of %s: pick the knob to draw.  A star = the scene already moves it.", AutoParamName(p), TrackDisplayName(pat.tracks[ti]).c_str());
    }
    ImGui::Dummy(ImVec2(1, 3));

    const float sideW = 196.0f;
    const float canvasW = std::max(200.0f, availW - sideW - 12.0f);
    const bool here = app.sequencer.IsPlaying() && app.sequencer.PlayPatternIndex() == app.project.currentPattern;
    const double prog = here ? app.sequencer.SceneProgress() : -1.0;
    ImGui::BeginGroup();
    LaneEditor(app, "##autolane", pat.params, ti, autoParam_, ImVec2(canvasW, 92.0f), col, prog);
    ImGui::EndGroup();
    ImGui::SameLine(0, 12);

    const int rowK = pat.params.Find(ti, autoParam_);
    const Lane* cl = rowK >= 0 ? &pat.params.row[rowK].lane : nullptr;
    const int s0 = cl ? cl->Start() : 0, e0 = cl ? cl->End() : 0;
    ImGui::BeginGroup();
    {
        auto setLane = [&](const Lane& shape) {
            app.PushSoundUndo();
            const int k = pat.params.Add(ti, autoParam_);
            if (k < 0) { app.DropLastUndo(); app.SetStatus("A SCENE HAS ROOM FOR " + std::to_string(kMaxParamRows) + " PARAMETER ROWS - REMOVE ONE FIRST"); return; }
            pat.params.row[k].lane = shape; pat.params.row[k].lane.Normalize(-100, 100);
        };
        if (GlyphTile("##aflat", Glyph::Flat, nullptr, s0 == e0, col, true, fh + 6, fh)) setLane(Lane{});
        if (ImGui::IsItemHovered()) Hint("FLAT: the knob does not move over the scene (the row stays, ready to be drawn).");
        ImGui::SameLine(0, 3);
        if (GlyphTile("##aup", Glyph::FadeIn, nullptr, s0 == 0 && e0 > 0, col, true, fh + 6, fh)) setLane(Lane::Line(0, 100, -100, 100));
        if (ImGui::IsItemHovered()) Hint("UP: from the sound's own value to the most the knob can add, once round the scene's loop.");
        ImGui::SameLine(0, 3);
        if (GlyphTile("##adown", Glyph::FadeOut, nullptr, s0 == 0 && e0 < 0, col, true, fh + 6, fh)) setLane(Lane::Line(0, -100, -100, 100));
        if (ImGui::IsItemHovered()) Hint("DOWN: from the sound's own value to the most the knob can take away, once round the scene's loop.");
        ImGui::SameLine(0, 10);
        if (GlyphTile("##arem", Glyph::Remove, nullptr, false, colors::kTrans, rowK >= 0, fh + 6, fh)) { app.PushSoundUndo(); pat.params.Remove(rowK); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(rowK >= 0 ? "Remove this curve from the scene (the sound goes back to its own value)." : "This scene has no curve for this knob.");
    }
    ImGui::Dummy(ImVec2(1, 2));
    ImGui::TextDisabled("START  %s", ParamValueText(autoParam_, s0).c_str());
    ImGui::TextDisabled("END    %s", ParamValueText(autoParam_, e0).c_str());
    ImGui::TextDisabled("%d of %d curves in this scene", pat.params.n, kMaxParamRows);
    ImGui::EndGroup();
    if (ImGui::IsItemHovered()) Hint("The curves go round with the scene's loop. THROW ONTO THE TRACK moves them into the brick (its PARAM page). 0 = the sound as it is.");
    ImGui::Dummy(ImVec2(1, 2));
}

// ===========================================================================
// CHORDS
// ===========================================================================

// How the chords are played (the scene's ChordPlay, the same values as PLAY in CHORD LAB and the Launchkey's ARP knobs) and what CHORD LAB
// does not do: follow the key, a random progression, clear.
void ContextPanel::DrawChords(AppState& app, int ti) {
    ChordPlay& cp = ChordPlayOf(app.CurrentPattern(), ChordLaneOfTrack(ti));
    const bool stack = cp.mode == static_cast<uint8_t>(ChordPlayMode::Stack), arp = cp.mode == static_cast<uint8_t>(ChordPlayMode::Arp);
    const bool strum = cp.mode == static_cast<uint8_t>(ChordPlayMode::Strum), figure = arp || cp.mode == static_cast<uint8_t>(ChordPlayMode::Rhythm);
    char buf[24];
    BodyBegin(2);
    {   // the picture: the notes as MODE and ORDER play them, and the key under it
        const ImVec2 sz = PictureBegin(), at = ImGui::GetCursorScreenPos();
        ImGui::Dummy(sz);
        if (ImGui::IsItemHovered()) Hint("How the notes of a chord come: MODE and ORDER. A rest of STEPS is dim.");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        vis::DrawWell(dl, at, ImVec2(at.x + sz.x, at.y + sz.y));
        const Pattern& cpat = app.CurrentPattern();
        const bool outOfKey = app.SceneChordsOutOfKey(cpat);   // written chords never change by themselves when the key / scale changes
        const int kr = outOfKey ? std::clamp<int>(app.ChordsSrcKey(cpat), 0, kNumKeys - 1) : std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1);
        const int sc = outOfKey ? std::clamp<int>(app.ChordsSrcScale(cpat), 0, kNumScales - 1) : std::clamp(app.project.randomizerScale, 0, kNumScales - 1);
        std::string words = std::string(outOfKey ? "written in " : "in ") + kKeyNames[kr] + " " + kScaleNames[sc];
        const float ty = at.y + sz.y - ImGui::GetTextLineHeight() - 5.0f;
        ParamCellCenteredText(dl, ImVec2(at.x + 4.0f, ty), ImVec2(at.x + sz.x - 4.0f, ty + ImGui::GetTextLineHeight()), words.c_str(), outOfKey ? vis::kOn : vis::kTextDim);
        const float x0 = at.x + 10.0f, w = sz.x - 20.0f, y0 = at.y + 10.0f, h = ty - 8.0f - y0;
        const ImU32 col = vis::kKnobMark[kTabChords];
        static const int kUp[8] = {0, 1, 2, 3, 0, 1, 2, 3}, kDown[8] = {3, 2, 1, 0, 3, 2, 1, 0}, kUpDown[8] = {0, 1, 2, 3, 2, 1, 0, 1}, kRnd[8] = {2, 0, 3, 1, 3, 0, 1, 2}, kPedal[8] = {0, 1, 0, 2, 0, 3, 0, 1};
        static const int* const kOrder[5] = {kUp, kDown, kUpDown, kRnd, kPedal};
        const int* ord = kOrder[std::clamp<int>(cp.order, 0, 4)];
        auto bar = [&](float x, int row, float len, bool on) { const float y = y0 + h * (0.78f - 0.24f * row); dl->AddRectFilled(ImVec2(x0 + w * x, y), ImVec2(x0 + w * (x + len), y + h * 0.14f), on ? col : ColorAlpha(col, 60), 2.0f); };
        for (int i = 0; i < 8; ++i) {
            const bool on = cp.stepLen < 2 || cp.StepPlays(i - cp.rotate);
            if (arp) bar(i * 0.125f, ord[i], 0.1f, on);
            else if (figure) for (int k = 0; k < 4; ++k) bar(i * 0.125f, k, 0.1f, on);
        }
        if (!figure) for (int k = 0; k < 4; ++k) { const float x = strum ? 0.06f * (cp.order == 1 ? 3 - k : k) : 0.0f; bar(x, k, 1.0f - x, true); }
    }
    auto arpSlot = [](int i) { return i == lk::kArpKnobs ? lk::kArpStepsSlot : i == lk::kArpKnobs + 1 ? lk::kArpRotateSlot : lk::kArpSlot0 + i; };
    auto wrap = [](int v, int by, int n) { return ((v + (by > 0 ? 1 : -1)) % n + n) % n; };
    Place(0, 0, arpSlot(0));
    if (const int d = DiscreteCell("arpmode", "MODE", ChordPlayModeName(cp.mode))) { app.PushUndo(); cp.mode = static_cast<uint8_t>(wrap(cp.mode, d, kNumChordPlayModes)); cp.Clamp(); }
    if (ImGui::IsItemHovered()) Hint("STACK: the notes together.  ARP: one note after another.  STRUM: the notes rolled in quickly, like a guitar.  RHYTHM: the chord struck again at the RATE.");
    Place(0, 1, arpSlot(1));
    FloatCell(app, "arprate", strum ? "SPREAD" : "RATE", static_cast<float>(ChordPlayRateRank(cp.rate)), 0.0f, static_cast<float>(kNumChordPlayRates - 1), 1.0f, ChordPlayRateName(cp.rate),
              [&](float v) { cp.rate = static_cast<uint8_t>(ChordPlayRateAt(static_cast<int>(std::lround(v)))); cp.Clamp(); }, stack, static_cast<float>(ChordPlayRateRank(1)), true);
    if (ImGui::IsItemHovered()) Hint("%s", stack ? "RATE is for ARP, STRUM and RHYTHM." : "ARP / RHYTHM: how often a hit comes (T = triplet).  STRUM: the time from the first note to the last.");
    Place(0, 2, arpSlot(2));
    std::snprintf(buf, sizeof(buf), "%d%%", cp.gate);
    FloatCell(app, "arpgate", "GATE", cp.gate, 10.0f, 100.0f, 1.0f, buf, [&](float v) { cp.gate = static_cast<uint8_t>(std::lround(v)); cp.Clamp(); }, false, 100.0f, true);
    if (ImGui::IsItemHovered()) Hint("How long a note holds: 100 %% = until the next hit (STACK / STRUM: the whole chord), less = shorter, more air.");
    Place(0, 3, arpSlot(3));
    std::snprintf(buf, sizeof(buf), "%d", cp.octaves);
    FloatCell(app, "arpoct", "OCTAVES", cp.octaves, 1.0f, 3.0f, 1.0f, buf, [&](float v) { cp.octaves = static_cast<uint8_t>(std::lround(v)); cp.Clamp(); }, false, 1.0f, true);
    if (ImGui::IsItemHovered()) Hint("%s", arp ? "ARP climbs this many octaves." : "The chord doubled this many octaves up (6 voices at most).");
    Place(1, 0, arpSlot(4));
    if (const int d = DiscreteCell("arporder", "ORDER", ChordPlayOrderName(cp.order), !(arp || strum))) { app.PushUndo(); cp.order = static_cast<uint8_t>(wrap(cp.order, d, kNumChordPlayOrders)); cp.Clamp(); }
    if (ImGui::IsItemHovered()) Hint("ARP and STRUM: which note comes first. PEDAL returns to the lowest note between the others.");
    Place(1, 1, arpSlot(5));
    if (DiscreteCell("arpsmooth", "SMOOTH", cp.smooth ? "ON" : "OFF") != 0) { app.PushUndo(); cp.smooth = !cp.smooth; }
    if (ImGui::IsItemHovered()) Hint("SMOOTH VOICES: each chord takes the inversion nearest the chord before it, so the voices move as little as they can.");
    Place(1, 2, arpSlot(6));
    if (cp.stepLen < 2) std::snprintf(buf, sizeof(buf), "OFF"); else std::snprintf(buf, sizeof(buf), "%d", cp.stepLen);
    FloatCell(app, "arpsteps", "STEPS", cp.stepLen < 2 ? 1.0f : cp.stepLen, 1.0f, 16.0f, 1.0f, buf,
              [&](float v) { const int n = static_cast<int>(std::lround(v)); cp.stepLen = static_cast<uint8_t>(n < 2 ? 0 : n); cp.Clamp(); }, !figure, 1.0f, true);
    if (ImGui::IsItemHovered()) Hint("STEPS: the ARP / RHYTHM figure repeats every so many hits. Which of them rest is drawn in CHORD LAB. OFF = every hit plays.");
    Place(1, 3, arpSlot(7));
    const int loop = cp.stepLen >= 2 ? cp.stepLen : 16;
    std::snprintf(buf, sizeof(buf), "%d", cp.rotate % loop);
    FloatCell(app, "arprot", "ROTATE", static_cast<float>(cp.rotate % loop), 0.0f, static_cast<float>(loop - 1), 1.0f, buf, [&](float v) { cp.rotate = static_cast<uint8_t>(std::lround(v)); cp.Clamp(); }, !figure, 0.0f, true);
    if (ImGui::IsItemHovered()) Hint("ROTATE: the ARP / RHYTHM figure starts later around its loop, like EUCLID's ROTATE. 0 = as written.");

    // ---- the tools of the progression: two rows of three, in the place of the fours 3 and 4 ----
    ImVec2 a, b; FourRect(2, a, b);
    const float gap = 6.0f, right = body_.at.x + body_.w, bw = (right - a.x - 2.0f * gap) / 3.0f, bh = (b.y - a.y - gap) * 0.5f;
    auto at = [&](int i) { ImGui::SetCursorScreenPos(ImVec2(a.x + (i % 3) * (bw + gap), a.y + (i / 3) * (bh + gap))); return ImVec2(bw, bh); };
    if (ImGui::Button("OPEN CHORD LAB", at(0))) app.OpenTool(AppState::Tool::ChordLab);
    if (ImGui::IsItemHovered()) Hint("Build a progression: the palette of the key, START FROM a typical progression, a loop of blocks. Esc closes it.");
    if (ImGui::Button("ADJUST CHORDS TO SCALE", at(1))) app.AdjustChordsToScale(false);
    if (ImGui::IsItemHovered()) Hint("Move the chords of this scene to the project key / scale\n(transpose by the key change, then snap to the scale). Undo restores them.");
    if (ImGui::Button("ADJUST MELODY TOO", at(2))) app.AdjustChordsToScale(true);
    if (ImGui::IsItemHovered()) Hint("Moves the chords and also the three synth tracks of this scene to the project key / scale.");
    {
        const bool follow = app.project.chordsFollowKey;
        const ImVec2 sz = at(3);
        if (ToggleButton("FOLLOW KEY", follow, sz)) app.project.chordsFollowKey = !follow;
        if (ImGui::IsItemHovered()) Hint("OFF (default): changing KEY / SCALE leaves written chords as they are.\nON: every scene's chords are re-tuned automatically when KEY / SCALE changes.");
    }
    if (ImGui::Button("RANDOM", at(4))) app.RandomizeChordProgression();
    if (ImGui::IsItemHovered()) Hint("A random progression in the key: held chords, one per even part of the scene. How they are played is MODE above.");
    if (ImGui::Button("CLEAR", at(5))) { app.ClearChordTrack(); app.SetStatus("CHORD TRACK CLEARED"); }
    if (ImGui::IsItemHovered()) Hint("Takes every chord out of this scene. Undo brings them back.");
    BodyEnd(kTabChords);
}

// C2 part 3: the 0..1 positions of the SOUND column's CUTOFF (log, 100 Hz..18 kHz) and ATTACK / RELEASE (square root, 0..2000 ms)
namespace {
float ChordCutoffPos(float hz) { return std::log(std::clamp(hz, 100.0f, 18000.0f) / 100.0f) / std::log(180.0f); }
float ChordCutoffHz(float pos) { return 100.0f * std::pow(180.0f, std::clamp(pos, 0.0f, 1.0f)); }
float ChordEnvPos(float ms) { return std::sqrt(std::clamp(ms / 2000.0f, 0.0f, 1.0f)); }
float ChordEnvMs(float pos) { pos = std::clamp(pos, 0.0f, 1.0f); return 2000.0f * pos * pos; }
} // namespace

// C2 part 3: CHORD LAB's SOUND column. Drawn by CHORD LAB in place of nothing else of this panel, so the browser is drawn here too.
bool ContextPanel::DrawChordSoundColumn(AppState& app, ImVec2 a, float w, float h) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB SOUND");
    const int ti = app.ChordTi(), cur = CurrentPreset(app, ti);   // CHORD 2: the chord track CHORD LAB works on
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool all = false;
    ImGui::PushID("##labsound");
    ImGui::SetCursorScreenPos(a);
    {   // the preset: the same button as in the instrument block (opens the browser), between its arrows, and ALL KNOBS...
        const float arrowW = 28.0f, allW = 104.0f;
        const float bw = std::max(60.0f, w - 2.0f * arrowW - allW - 12.0f);
        const PresetBrowser::Item* it = cur >= 0 ? browser_.Find(app, cur) : nullptr;
        if (ArrowKey("##<lprev", ImGuiDir_Left, ImVec2(arrowW, 0))) { const int n = browser_.Step(app, cur, -1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
        if (ImGui::IsItemHovered()) Hint("The preset before (in the category the browser was left on).");
        ImGui::SameLine(0, 4);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float bh = ImGui::GetFrameHeight();
        if (ImGui::InvisibleButton("##lpreset", ImVec2(bw, bh))) browser_.Open(app, ti, cur);
        const bool hov = ImGui::IsItemHovered();
        const ImVec2 p1(p0.x + bw, p0.y + bh);
        dl->AddRectFilled(p0, p1, hov ? vis::kCellHover : vis::kCell, 4.0f);
        dl->AddRect(p0, p1, hov ? vis::kAccent : vis::kLineHi, 4.0f);
        dl->AddCircleFilled(ImVec2(p0.x + 10, p0.y + bh * 0.5f), 3.5f, it ? PresetBrowser::CategoryColor(it->category) : vis::kTextDim);
        ImGui::PushClipRect(ImVec2(p0.x + 20, p0.y), ImVec2(p1.x - 16, p1.y), true);
        dl->AddText(ImVec2(p0.x + 20, p0.y + (bh - ImGui::GetTextLineHeight()) * 0.5f), it ? vis::kText : vis::kTextDim, it ? it->name.c_str() : "- own sound -");
        ImGui::PopClipRect();
        dl->AddTriangleFilled(ImVec2(p1.x - 14, p0.y + bh * 0.5f - 2), ImVec2(p1.x - 6, p0.y + bh * 0.5f - 2), ImVec2(p1.x - 10, p0.y + bh * 0.5f + 3), vis::kTextDim);
        if (hov) Hint("The sound of the chords: open the preset browser (categories, search, favorites). The loop keeps playing.");
        ImGui::SameLine(0, 4);
        if (ArrowKey("##>lnext", ImGuiDir_Right, ImVec2(arrowW, 0))) { const int n = browser_.Step(app, cur, +1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
        if (ImGui::IsItemHovered()) Hint("The next preset (in the category the browser was left on).");
        ImGui::SameLine(0, 4);
        if (ImGui::Button("ALL KNOBS...", ImVec2(allW, 0))) all = true;
        if (ImGui::IsItemHovered()) Hint("The whole instrument of the chords: oscillators, filter, envelope, EQ, FX. The loop keeps playing.");
    }

    // six knobs: the drag edits a 0..1 position (CUTOFF on a log scale, ATTACK / RELEASE on a square-root one, as the instrument block shows them)
    SynthPatch& patch = app.EditedPatch(true, PatchIdxForTrack(ti));
    Mixer::TrackState& mt = app.EditMixer().tracks[ti];
    const bool fm = patch.engineType == SynthEngineType::FM;
    const float ky = a.y + ImGui::GetFrameHeight() + 10.0f;
    const bool oneRow = h - (ky - a.y) < 94.0f;   // touch: the four and the last two side by side
    const float cellH = std::clamp(oneRow ? h - (ky - a.y) : (h - (ky - a.y) - 6.0f) * 0.5f, 44.0f, 58.0f);
    const float cw = oneRow ? (w - 22.0f) / 6.0f : (w - 8.0f) / 4.0f;
    const ImVec2 f2(oneRow ? a.x + cw * 4.0f + 14.0f : a.x, oneRow ? ky : ky + cellH + 6.0f);   // the second frame
    DrawFourFrame(dl, ImVec2(a.x, ky), ImVec2(oneRow ? f2.x - 6.0f : a.x + w, ky + cellH));
    DrawFourFrame(dl, f2, ImVec2(a.x + w, f2.y + cellH));
    static const char* const kCap[6] = {"CUTOFF", "ATTACK", "RELEASE", "WIDTH", "REVERB", "LEVEL"};
    char txt[6][24];
    float v[6];
    v[0] = ChordCutoffPos(patch.cutoffHz);
    v[1] = ChordEnvPos(patch.attack * 1000.0f);
    v[2] = ChordEnvPos(patch.release * 1000.0f);
    v[3] = mt.width; v[4] = mt.reverbSend; v[5] = mt.volume;
    if (patch.cutoffHz >= 1000.0f) std::snprintf(txt[0], sizeof txt[0], "%.1fk", patch.cutoffHz / 1000.0f);
    else std::snprintf(txt[0], sizeof txt[0], oneRow ? "%d" : "%d Hz", static_cast<int>(patch.cutoffHz + 0.5f));
    for (int k = 1; k < 3; ++k) {
        const float sec = k == 1 ? patch.attack : patch.release;
        if (sec < 0.9995f) std::snprintf(txt[k], sizeof txt[k], "%d ms", static_cast<int>(sec * 1000.0f + 0.5f)); else std::snprintf(txt[k], sizeof txt[k], "%.1f s", sec);
    }
    for (int k = 3; k < 6; ++k) std::snprintf(txt[k], sizeof txt[k], "%d%%", static_cast<int>(v[k] * 100.0f + 0.5f));
    static const char* const kHint[6] = {
        "CUTOFF: how bright the chords are (the filter of the chord instrument). Lower = darker, softer.",
        "ATTACK: how fast a chord comes in. Longer = it swells in, like a pad.",
        "RELEASE: how long a chord rings after it lets go.",
        "WIDTH: how wide the chords sit in stereo. 0 % = mono, 100 % = as is, 200 % = extra wide.",
        "REVERB: how much of the chords goes to the reverb of the project.",
        "LEVEL: how loud the chord track is (its fader in the mixer).",
    };
    for (int k = 0; k < 6; ++k) {
        const bool on = !(k == 0 && fm);
        ImGui::SetCursorScreenPos(ImVec2((k < 4 ? a.x : f2.x) + 5.0f + (k % 4) * cw, (k < 4 ? ky : f2.y) + 3.0f));
        ValueSpec sp;
        if (k < 3) {   // typed in Hz / ms (the review of #50 found 800 typed into CUTOFF giving 18 kHz)
            sp.lo = 0.0f; sp.hi = 1.0f; sp.step = 0.004f; sp.wheel = 0.02f; sp.text = on ? txt[k] : "-"; sp.unit = k == 0 ? " Hz" : " ms";
            if (k == 0) { sp.toTyped = ChordCutoffHz; sp.fromTyped = ChordCutoffPos; }
            else { sp.toTyped = ChordEnvMs; sp.fromTyped = ChordEnvPos; }
        }
        else { sp.lo = 0.0f; sp.hi = k == 3 ? 2.0f : 1.0f; sp.step = 0.005f; sp.wheel = 0.01f; sp.scale = 100.0f; sp.unit = " %"; sp.text = txt[k]; }
        sp.def = k == 0 ? std::log(9.0f) / std::log(180.0f) : k == 1 ? std::sqrt(0.0025f) : k == 2 ? 0.2f : k == 3 ? 1.0f : k == 4 ? 0.0f : 0.8f;
        sp.box = true; sp.caption = kCap[k]; sp.height = cellH - 6.0f;
        float nv = v[k];
        char id[16]; std::snprintf(id, sizeof id, "##lk%d", k);
        const ValueResult r = ValueField(id, &nv, sp, cw - 4.0f, on);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) { if (on) Hint("%s", kHint[k]); else Hint("This FM sound has no filter: CUTOFF does nothing here."); }
        if (r.started) app.PushUndo();
        if (r.changed) {
            switch (k) {
                case 0: patch.cutoffHz = std::clamp(ChordCutoffHz(nv), 100.0f, 18000.0f); break;
                case 1: patch.attack = std::clamp(ChordEnvMs(nv) / 1000.0f, 0.001f, 2.0f); break;
                case 2: patch.release = std::clamp(ChordEnvMs(nv) / 1000.0f, 0.01f, 2.0f); break;
                case 3: SetChannelValue(app, ti, &ChannelMix::width, nv); break;
                case 4: SetChannelValue(app, ti, &ChannelMix::reverbSend, nv); break;
                default: SetChannelValue(app, ti, &ChannelMix::volume, nv); break;
            }
            if (k < 3) { app.PushEditedPatchToEngine(true, PatchIdxForTrack(ti)); }
        }
        if (r.cancelled) app.DropLastUndo();
    }
    ImGui::PopID();
    {   // the preset browser (the instrument block is not drawn while CHORD LAB shows its columns)
        const int bt = browser_.TrackIndex();
        browser_.Draw(app, bt >= 0 && browser_.IsOpen() ? CurrentPreset(app, bt) : -1, [&](int idx) { if (bt >= 0) ApplyPresetToTrack(app, bt, idx); });
    }
    return all;
}

// ===========================================================================
// entry point
// ===========================================================================

void ContextPanel::Draw(AppState& app, const DpadKeys& keys) {
    SceneLock lock(app.sequencer.PatternMutex(), "INSTRUMENT PANEL");
    int ti = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
    Track& t = app.CurrentPattern().tracks[ti];

    if (hearOffAt_ > 0.0 && ImGui::GetTime() >= hearOffAt_) StopHear(app);   // v44.53: HEAR of a SAMPLE synth lets go of its note
    keys_ = keys;
    hoverPrev_ = hoverNow_; hoverNow_ = -1;   // C3: the cell the mouse was on last frame takes Up / Down this frame
    cellCounter_ = 0;
    fourInHand_ = cellFour_[static_cast<size_t>(std::clamp(KeyCell(), 0, kMaxCells - 1))];
    cellFour_.fill(-1);
    cellSize_ = ImVec2(60.0f, 66.0f);   // C5: taller cells so the knob is big enough to read (the panel has the room)
    // LEFT / RIGHT move the selection through last frame's cell list.
    if (lastCellCount_ > 0) {
        if (keys_.left) selCell_ = std::max(0, selCell_ - 1);
        if (keys_.right) selCell_ = std::min(lastCellCount_ - 1, selCell_ + 1);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !keys_.up && !keys_.down) pendingUndo_ = false;

    narrow_ = stacked_ || ImGui::GetContentRegionAvail().x < 1180.0f;   // too narrow for four fours beside PRESET + OUTPUT: the tabs go under them
    if (app.openChannelTab) { app.openChannelTab = false; SetTab(kTabEq); }   // C3 part 3: a click on the EQ shape of a MIXER row
    {   // a turned Launchkey knob whose cell is on another tab brings that tab up: a learned one by its cell, the Launchkey's own by the tab's name
        midimap::State& mg = midimap::G();
        if (!mg.wantPanelTab.empty() || !mg.wantPanelKey.empty()) {
            const SynthEngineType eng = t.type == TrackType::Synth || t.type == TrackType::Chord ? TrackPatch(app, ti).engineType : SynthEngineType::Subtractive;
            int tab = SoundTabOfCell(mg.wantPanelKey, t.type, eng);
            if (tab < 0) tab = SoundTabByName(mg.wantPanelTab, eng);
            mg.wantPanelTab.clear(); mg.wantPanelKey.clear();
            if (tab >= 0 && tab != ActiveTab(t) && (tab != kTabChords || (t.type == TrackType::Chord && !soundOnly_))) SetTab(tab);
        }
    }
    midilearn::SetPanelTab("");   // OUTPUT and the header have no tab
    ImGui::PushID("ContextPanel");
    DrawHeader(app, ti);
    ImGui::Dummy(ImVec2(1, 2));

    if (t.type == TrackType::Drum) {
        DrawDrum(app, ti);
    } else if (t.type == TrackType::Sampler) {
        DrawSampler(app, ti);
    } else {
        DrawSound(app, ti);
    }

    lastCellCount_ = cellCounter_;
    soundOnly_ = false;
    selCell_ = std::clamp(selCell_, 0, std::max(0, cellCounter_ - 1));
    midilearn::SetPanelTab("");
    ImGui::PopID();

    // the preset browser belongs to the track it was opened for, not to the one selected now
    {
        const int bt = browser_.TrackIndex();
        browser_.Draw(app, bt >= 0 && browser_.IsOpen() ? CurrentPreset(app, bt) : -1, [&](int idx) { if (bt >= 0) ApplyPresetToTrack(app, bt, idx); });
    }
}

} // namespace t8::desktop
