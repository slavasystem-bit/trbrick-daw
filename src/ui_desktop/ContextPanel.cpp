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
        {"FILT DECAY", "F.DECAY"}, {"RESONANCE", "RESO"}, {"WAVEFORM", "WAVE"}, {"WAVETABLE", "TABLE"},
        {"POSITION", "POS"}, {"ALGORITHM", "ALGO"}, {"LFO TARGET", "TARGET"}, {"LFO RATE", "RATE"},
        {"LFO DEPTH", "DEPTH"}, {"LFO SHAPE", "SHAPE"}, {"OP1 RATIO", "1 RATIO"}, {"OP1 LEVEL", "1 LEVEL"},
        {"OP2 RATIO", "2 RATIO"}, {"OP2 LEVEL", "2 LEVEL"}, {"OP3 RATIO", "3 RATIO"}, {"OP3 LEVEL", "3 LEVEL"},
        {"OP4 RATIO", "4 RATIO"}, {"OP4 LEVEL", "4 LEVEL"},
        {"OSC2 WAVE", "WAVE 2"}, {"OSC2 SEMI", "SEMI 2"}, {"OSC2 DETUNE", "FINE 2"}, {"OSC2 LEVEL", "LEVEL 2"},
        {"KEYTRACK", "KEYTRK"}, {"FILTER", "FILTER"}, {"UNI DETUNE", "DETUNE"}, {"UNI SPREAD", "SPREAD"}, {"SUB LEVEL", "SUB"}, {"SUB OCT", "SUB OCT"}, {"PHASE SYNC", "PH.SYNC"},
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
    if (steps != 0) presetIdx_[PresetSlotForTrack(ti)] = -1;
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

    if (t.type == TrackType::Chord) {
        ImGui::SameLine(0, 20);
        for (int tab = 0; tab < 2; ++tab) {
            if (tab > 0) ImGui::SameLine(0, 4);
            bool on = (chordTab_ == tab);
            if (ToggleButton(tab == 0 ? "CHORDS" : "SOUND", on, ImVec2(76, 0), ToggleTab())) { chordTab_ = tab; selCell_ = 0; }
        }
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

void ContextPanel::DrawOutputBlock(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    Track& t = app.StepTrack(pat, ti);      // chord bank: the chord scene's own length
    auto& mt = app.EditMixer().tracks[ti];
    char buf[24];
    cellSize_.x = 62.0f;
    BlockBegin("OUTPUT");
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(mt.volume * 100 + 0.5f));
    FloatCell(app, "tvol", "LEVEL", mt.volume, 0.0f, 1.0f, 1.0f / 64.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::volume, v); }, false, TsDef().volume);
    if (ImGui::IsItemHovered()) Hint("LEVEL of this instrument: the same fader as its row in the MIXER and LEVEL in MIX LAB.");
    ImGui::SameLine(0, 6);
    if (std::fabs(mt.pan) < 0.015f) std::snprintf(buf, sizeof(buf), "C");
    else std::snprintf(buf, sizeof(buf), "%c%d", mt.pan < 0 ? 'L' : 'R', static_cast<int>(std::fabs(mt.pan) * 100 + 0.5f));
    FloatCell(app, "tpan", "PAN", mt.pan, -1.0f, 1.0f, 1.0f / 32.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::pan, std::fabs(v) < 0.02f ? 0.0f : v); }, false, 0.0f);
    ImGui::Dummy(ImVec2(1, 1));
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
    ImGui::SameLine(0, 6);
    // v39: this track's own swing; the lowest position means "follow the scene swing" (shown as SCENE)
    const bool tripletGrid = TrackGrid(t, pat) == 3 || TrackGrid(t, pat) == 6;   // format 23: a triplet grid takes no swing
    if (tripletGrid) std::snprintf(buf, sizeof(buf), "-");
    else if (t.swing < 0.0f) std::snprintf(buf, sizeof(buf), "SCENE");
    else std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(t.swing * 100.0f + 0.5f));
    FloatCell(app, "tsw", "SWING", t.swing < 0.0f ? -0.01f : t.swing, -0.01f, 0.75f, 0.01f, buf,
              [&](float v) { if (!tripletGrid) t.swing = v < 0.0f ? -1.0f : std::clamp(std::round(v * 100.0f) / 100.0f, 0.0f, 0.75f); }, tripletGrid, -0.01f, true);
    if (tripletGrid && ImGui::IsItemHovered()) Hint("SWING is not used on the %s grid of this instrument: triplets have their own shuffle. It comes back on a 1/16 or 1/32 grid.", GridLabel(TrackGrid(t, pat)));
    BlockEnd(!stacked_);
    if (stacked_) {   // the touch layout: the tabs go under PRESET + OUTPUT and get the whole width (no knob row runs off the screen)
        ImGui::NewLine();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 2.0f), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + 2.0f), vis::kLine, 1.0f);
        ImGui::Dummy(ImVec2(1, 6));
    }
}

// ===========================================================================
// C3 part 3: the CHANNEL tab -- everything the "desk" does to this instrument, in one place and one order:
//   [ EQ picture ] | LOW CUT | LOW SHELF | MID BELL | HIGH SHELF | FLAT
//                  | SENDS   | STEREO    | INSERT FX
// The EQ picture is the shared one (EqWidget.h), the same drawing and gestures as MIX LAB > CHANNEL.
// ===========================================================================

void ContextPanel::DrawChannel(AppState& app, int ti, float availW) {
    using namespace t8;
    auto& mt = app.EditMixer().tracks[ti];
    const TrackEqParams ep = TrackEqOf(mt);
    char buf[32];
    auto setF = [&](float ChannelMix::*field, float v) { SetChannelValue(app, ti, field, v); };
    auto fmtHz = [](char* b, size_t n, float f) {
        if (f >= 1000.0f) std::snprintf(b, n, "%.1fK", f / 1000.0f); else std::snprintf(b, n, "%.0f Hz", f);
    };

    const float keepH = cellSize_.y;
    cellSize_.y = 46.0f;                                   // two rows fit the block's height (no scrollbar at 1440 x 900)
    const float rowH = ImGui::GetTextLineHeightWithSpacing() + cellSize_.y + ImGui::GetStyle().ItemSpacing.y;
    const float curveW = std::clamp(availW * 0.19f, 160.0f, 210.0f);   // C5: a bit narrower, the cells beside it got wider
    const float curveH = rowH * 2.0f - ImGui::GetTextLineHeightWithSpacing() - 6.0f;

    // ---- the EQ picture (drag a dot; wheel = mid Q; double-click a dot = that band off / flat) ----
    BlockBegin("EQ");
    const ImVec2 eqAt = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemAllowOverlap();   // FLAT is drawn in its corner (below)
    const EqGesture g = EqCurve("##eqcurve", ImVec2(curveW, curveH), ep, app.engine.SampleRate(), &eqDrag_, TrackDisplayName(app.CurrentPattern().tracks[ti]).c_str());
    {   // C5 (approved mockup c5_channel): FLAT sits in the corner of the picture it resets. It
        // is drawn over it; the curve allows the overlap so FLAT gets the mouse there.
        const ImVec2 back = ImGui::GetCursorScreenPos();
        const float fw = ImGui::CalcTextSize("FLAT").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(eqAt.x + curveW - fw - 4.0f, eqAt.y + 4.0f));
        if (MiniButton("FLAT##eqflat", fw)) {
            app.PushUndo();
            setF(&ChannelMix::eqHpfHz, 20.0f);
            setF(&ChannelMix::eqLowDb, 0.0f);
            setF(&ChannelMix::eqMidDb, 0.0f);
            setF(&ChannelMix::eqHighDb, 0.0f);
        }
        if (ImGui::IsItemHovered()) Hint("FLAT: every band of this instrument's EQ off (the frequencies stay where they are). %s",
                                         ti >= kNumDrumTracks ? "Tip: a bass usually wants a 24 dB low cut at 30-40 Hz and a small dip around 200-300 Hz."
                                                              : "Tip: cut the lows of hats / claps / perc (100-300 Hz) so only the kick and the bass own the bottom.");
        ImGui::SetCursorScreenPos(ImVec2(back.x, back.y - ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));   // ImGui wants an item after a cursor move; this lands exactly where the cursor was
    }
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
    BlockEnd(true);

    // ---- cells: row 1 = the EQ bands, row 2 = sends, stereo, insert FX ----
    const float rightW = ImGui::GetContentRegionAvail().x - 2.0f;
    cellSize_.x = std::clamp((rightW - 5 * 6.0f - 4 * 18.0f) / 9.0f, 40.0f, 86.0f);   // C5: wide cells (knob beside its value)
    ImGui::BeginGroup();
    auto freqCell = [&](const char* id, const char* cap, float cur, float lo, float hi, float ChannelMix::*tf, bool offAtMin, float defHz) {
        const float def = std::log2(defHz);
        if (offAtMin && cur <= 20.5f) std::snprintf(buf, sizeof(buf), "OFF"); else fmtHz(buf, sizeof(buf), cur);
        FloatCell(app, id, cap, std::log2(cur), std::log2(lo), std::log2(hi), 1.0f / 12.0f, buf,
                  [&, tf, offAtMin](float v) { float f = std::exp2(v); if (offAtMin && f < 22.0f) f = 20.0f; SetChannelValue(app, ti, tf, f); }, false, def);
    };
    auto gainCell = [&](const char* id, float cur, float ChannelMix::*tf) {
        std::snprintf(buf, sizeof(buf), "%+.1f dB", cur);
        FloatCell(app, id, "GAIN", cur, -kEqMaxDb, kEqMaxDb, 0.5f, buf,
                  [&, tf](float v) { SetChannelValue(app, ti, tf, std::round(v * 2.0f) / 2.0f); }, false, 0.0f);
    };
    auto pct = [&](const char* id, const char* cap, float cur, float hi, float ChannelMix::*tf, float def) {
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(cur * 100 + 0.5f));
        FloatCell(app, id, cap, cur, 0.0f, hi, hi / 64.0f, buf, [&, tf](float v) { SetChannelValue(app, ti, tf, v); }, false, def);
    };

    BlockBegin("LOW CUT");
    freqCell("hpf", "FREQ", mt.eqHpfHz, 20.0f, 500.0f, &ChannelMix::eqHpfHz, true, TsDef().eqHpfHz);
    ImGui::SameLine(0, 6);
    int sl = DiscreteCell("hps", "SLOPE", mt.eqHpfSlope >= 0.5f ? "24 dB" : "12 dB", !ep.HpfOn());
    if (sl != 0) { app.PushUndo(); setF(&ChannelMix::eqHpfSlope, mt.eqHpfSlope >= 0.5f ? 0.0f : 1.0f); }
    BlockEnd(true);

    BlockBegin("LOW SHELF");
    gainCell("lg", mt.eqLowDb, &ChannelMix::eqLowDb);
    ImGui::SameLine(0, 6);
    freqCell("lf", "FREQ", mt.eqLowHz, 30.0f, 500.0f, &ChannelMix::eqLowHz, false, TsDef().eqLowHz);
    BlockEnd(true);

    BlockBegin("MID BELL");
    gainCell("mg", mt.eqMidDb, &ChannelMix::eqMidDb);
    ImGui::SameLine(0, 6);
    freqCell("mf", "FREQ", mt.eqMidHz, 80.0f, 10000.0f, &ChannelMix::eqMidHz, false, TsDef().eqMidHz);
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%.1f", mt.eqMidQ);
    FloatCell(app, "mq", "Q", std::log2(mt.eqMidQ), std::log2(0.3f), std::log2(6.0f), 1.0f / 12.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::eqMidQ, std::exp2(v)); }, false, std::log2(TsDef().eqMidQ));
    BlockEnd(true);

    BlockBegin("HIGH SHELF");
    gainCell("hg", mt.eqHighDb, &ChannelMix::eqHighDb);
    ImGui::SameLine(0, 6);
    freqCell("hf", "FREQ", mt.eqHighHz, 1500.0f, 16000.0f, &ChannelMix::eqHighHz, false, TsDef().eqHighHz);
    BlockEnd(false);
    ImGui::NewLine();

    BlockBegin("SENDS");
    pct("rev", "REVERB", mt.reverbSend, 1.0f, &ChannelMix::reverbSend, TsDef().reverbSend);
    ImGui::SameLine(0, 6);
    pct("del", "DELAY", mt.delaySend, 1.0f, &ChannelMix::delaySend, TsDef().delaySend);
    BlockEnd();

    BlockBegin("STEREO");
    pct("wid", "WIDTH", mt.width, 2.0f, &ChannelMix::width, TsDef().width);
    ImGui::SameLine(0, 6);
    pct("spr", "SPREAD", mt.spread, 1.0f, &ChannelMix::spread, TsDef().spread);
    BlockEnd();

    BlockBegin("INSERT FX");
    pct("drv", "DRIVE", mt.insertDrive, 1.0f, &ChannelMix::insertDrive, TsDef().insertDrive);
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%+d%%", static_cast<int>(std::lround(mt.insertEqTilt * 100)));
    FloatCell(app, "eq", "EQ TILT", mt.insertEqTilt, -1.0f, 1.0f, 2.0f / 64.0f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::insertEqTilt, v); }, false, TsDef().insertEqTilt);
    ImGui::SameLine(0, 6);
    pct("cho", "CHORUS", mt.insertChorus, 1.0f, &ChannelMix::insertChorus, TsDef().insertChorus);
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%.2f Hz", mt.autopanRate);
    FloatCell(app, "apr", "PAN RATE", mt.autopanRate, 0.05f, 8.0f, 0.1f, buf,
              [&](float v) { SetChannelValue(app, ti, &ChannelMix::autopanRate, v); }, false, TsDef().autopanRate);
    ImGui::SameLine(0, 6);
    pct("apd", "PAN DEPTH", mt.autopanDepth, 1.0f, &ChannelMix::autopanDepth, TsDef().autopanDepth);
    BlockEnd(false);
    ImGui::NewLine();
    ImGui::EndGroup();
    cellSize_.y = keepH;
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
    const int nVar = std::max(1, app.SceneKitVariantCount(scene, static_cast<int>(slot)));
    int cur = -1; bool mixed = false;
    for (const Step& st : t.steps) {
        if (!st.active) continue;
        const int ev = StepVariant(t, st);
        if (cur < 0) cur = ev; else if (cur != ev) mixed = true;
    }
    if (cur < 0) cur = t.defaultVariant;
    cur = std::clamp(cur, 0, nVar - 1);
    auto pickVariant = [&](int nv) {
        app.PushUndo();
        for (Step& st : t.steps) st.variant = kAutoVariant;   // every step follows the track default again
        t.defaultVariant = static_cast<uint8_t>(nv);
        cur = nv; mixed = false;
        app.SetStatus(TrackDisplayName(t) + " SAMPLE " + std::to_string(nv + 1) + " / " + std::to_string(nVar) + ": " + DrumVariantLabel(app, ti, nv, nVar));
    };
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
    if (sh.step != 0 && nVar > 1) pickVariant(((cur + sh.step) % nVar + nVar) % nVar);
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

    // ---- right: tabs (same place, same size as the synth's) ----
    static const char* kTabs[3] = {"VOICE", "CHANNEL", "AUTO"};   // C3 part 3: EQ + FX are one CHANNEL tab
    const float availW = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    for (int tb = 0; tb < 3; ++tb) {
        if (tb > 0) ImGui::SameLine(0, 4);
        if (ToggleButton(kTabs[tb], drumTab_ == tb, ImVec2(78.0f, 0), ToggleTab())) { drumTab_ = tb; selCell_ = 0; }
    }
    ImGui::Dummy(ImVec2(1, 2));
    midilearn::SetPanelTab(kTabs[drumTab_]);   // MIDI LEARN: where a learned cell is brought up again
    if (drumTab_ == 0) DrawDrumVoice(app, ti);
    else if (drumTab_ == 1) DrawChannel(app, ti, availW);
    else DrawAuto(app, ti, availW);
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 4));
}

void ContextPanel::DrawDrumVoice(AppState& app, int ti) {
    Pattern& pat = app.CurrentPattern();
    Track& t = pat.tracks[ti];
    char buf[24];
    if (t.slotIndex == static_cast<int>(DrumSlot::Kick)) {   // v44.52: VOICE + SAMPLE + TUNE / LEVEL + KICK SYNTH in one row: the cells give a little width
        const float avail = ImGui::GetContentRegionAvail().x;
        cellSize_.x = std::clamp((avail - 4.0f * 27.0f - 6.0f * 13.0f) / 18.0f, 42.0f, 62.0f);   // 18 cells in 4 blocks (with KEY, format 21; KICK SYNTH has 9): all fit at 1440
    }

    BlockBegin("VOICE");
    std::snprintf(buf, sizeof(buf), "%+.1f st", t.drumTune);
    FloatCell(app, "tune", "TUNE", t.drumTune, -24.0f, 24.0f, 0.5f, buf, [&](float v) { t.drumTune = v; }, false, 0.0f);
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%.2fx", t.drumDecay);
    FloatCell(app, "decay", "DECAY", t.drumDecay, 0.25f, 2.0f, 0.05f, buf, [&](float v) { t.drumDecay = v; }, false, 1.0f);
    BlockEnd(true);

    DrawSampleEditBlocks(app, t.edit, [] {}, true, t.slotIndex == static_cast<int>(DrumSlot::Kick), false,   // v44.52: the same SAMPLE knobs as the sampler
                         &t.edit.keySemi, app.DrumShiftPendingFor(app.project.currentPattern, ti),            // format 21: KEY, as on the sampler
                         t.slotIndex == static_cast<int>(DrumSlot::Kick) && app.EditedKick().mode == 1);      // the built-in kick alone: no sample to shift
    if (t.slotIndex == static_cast<int>(DrumSlot::Kick)) {
        // built-in kick synth (v44.5.4: of the edited scene): sine + pitch sweep + click, tuned to the project key
        KickSynthSettings& ks = app.EditedKick();
        auto push = [&] { app.PushEditedKick(); };
        auto setF = [&](float& field, float v) { field = v; push(); };
        static const char* kModes[3] = {"SAMPLE", "SYNTH", "LAYER"};
        BlockBegin("KICK SYNTH");
        int ms = DiscreteCell("kmode", "SOURCE", kModes[std::clamp(ks.mode, 0, 2)]);
        if (ms != 0) { app.PushUndo(); ks.mode = ((ks.mode + (ms > 0 ? 1 : -1)) % 3 + 3) % 3; push(); app.SetStatus(std::string("KICK SOURCE ") + kModes[ks.mode]); }
        const bool off = ks.mode == 0;
        ImGui::SameLine(0, 6);
        int kl = DiscreteCell("klock", "K.LOCK", ks.keyLock ? "ON" : "OFF", off);   // C5: short name, 11 pt
        if (ImGui::IsItemHovered()) Hint("KEY LOCK: ON = the kick's PITCH follows the project key (its root note), OFF = PITCH is set by hand.");
        if (kl != 0 && !off) { app.PushUndo(); ks.keyLock = !ks.keyLock; push(); }
        ImGui::SameLine(0, 6);
        if (ks.keyLock) std::snprintf(buf, sizeof(buf), "%s %.0f Hz", kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)], KickKeyFrequency(app.project.randomizerKeyRoot));
        else std::snprintf(buf, sizeof(buf), "%.0f Hz", ks.pitchHz);
        FloatCell(app, "kpitch", "PITCH", ks.pitchHz, 30.0f, 100.0f, 1.0f, buf, [&](float v) { setF(ks.pitchHz, v); }, off || ks.keyLock, KickDef().pitchHz);
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%.1fx", ks.sweep);
        FloatCell(app, "ksweep", "SWEEP", ks.sweep, 1.0f, 10.0f, 0.1f, buf, [&](float v) { setF(ks.sweep, v); }, off, KickDef().sweep);
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%.0f ms", ks.sweepMs);
        FloatCell(app, "ksweept", "SW TIME", ks.sweepMs, 5.0f, 150.0f, 1.0f, buf, [&](float v) { setF(ks.sweepMs, v); }, off, KickDef().sweepMs);   // C5: short name, 11 pt
        if (ImGui::IsItemHovered()) Hint("SWEEP TIME: how long the kick's pitch takes to fall from the start to its note.");
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%.0f ms", ks.decayMs);
        FloatCell(app, "kdecay", "LENGTH", ks.decayMs, 80.0f, 1200.0f, 10.0f, buf, [&](float v) { setF(ks.decayMs, v); }, off, KickDef().decayMs);
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.click * 100 + 0.5f));
        FloatCell(app, "kclick", "CLICK", ks.click, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { setF(ks.click, v); }, off, KickDef().click);
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.drive * 100 + 0.5f));
        FloatCell(app, "kdrive", "DRIVE", ks.drive, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { setF(ks.drive, v); }, off, KickDef().drive);
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ks.level * 100 + 0.5f));
        FloatCell(app, "klevel", "LEVEL", ks.level, 0.0f, 1.0f, 1.0f / 32.0f, buf, [&](float v) { setF(ks.level, v); }, off, KickDef().level);
        BlockEnd(false);
    }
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
    else nameHint = synthTgt ? "The sample this sound plays: a note plays it at its pitch (ROOT = unchanged). ENV + LFO, FILTER, EQ, FX and AUTO shape it like any synth sound. Click = the SAMPLES browser (this project, your library, Finder)."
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
                     width, synthTgt ? 40.0f : std::max(40.0f, cellSize_.y - 8.0f), TrackColor(ti), sp.mode == 1 ? sp.slices : 0, msg, &clicked,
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
    if (wavePtr_ != data || waveFrames_ != frames || static_cast<int>(wavePeaks_.size()) != cols * 2) {   // once per sample (or per card width), not per frame
        wavePtr_ = data; waveFrames_ = frames;
        wavePeaks_.assign(static_cast<size_t>(cols) * 2, 0.0f);
        for (int c = 0; c < cols; ++c) {
            const int f0 = static_cast<int>(static_cast<int64_t>(frames) * c / cols), f1 = std::max(f0 + 1, static_cast<int>(static_cast<int64_t>(frames) * (c + 1) / cols));
            float lo = 0.0f, hi = 0.0f;
            for (int f = f0; f < f1 && f < frames; ++f) {
                float v = 0.0f;
                for (int k = 0; k < ch; ++k) v += data[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(k)];
                v /= static_cast<float>(ch);
                lo = std::min(lo, v); hi = std::max(hi, v);
            }
            wavePeaks_[static_cast<size_t>(c) * 2] = lo; wavePeaks_[static_cast<size_t>(c) * 2 + 1] = hi;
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
        dl->AddLine(ImVec2(x, mid - wavePeaks_[static_cast<size_t>(c) * 2 + 1] * amp), ImVec2(x, mid - wavePeaks_[static_cast<size_t>(c) * 2] * amp - 1.0f), in ? tc : ColorAlpha(tc, 70));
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

// v44.52: the knobs that edit a sample, identical on every instrument that plays one (drum tracks and the sampler).
void ContextPanel::DrawSampleEditBlocks(AppState& app, SampleEdit& ed, const std::function<void()>& onChange, bool drum, bool lastSeparator, bool hideAttack,
                                        int8_t* keySemi, bool keyPending, bool keyDim) {
    char buf[24];
    (void)drum;
    BlockBegin("SAMPLE");
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ed.start * 100 + 0.5f));
    FloatCell(app, "sstart", "START", ed.start, 0.0f, 0.95f, 0.01f, buf, [&](float v) { ed.start = v; onChange(); }, false, SampleEdit{}.start);
    if (ImGui::IsItemHovered()) Hint("Where in the sample the sound starts. Cut a silence or a pre-hit off the front.");
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(ed.length * 100 + 0.5f));
    FloatCell(app, "sdecay", "LENGTH", ed.length, 0.02f, 1.0f, 0.02f, buf, [&](float v) { ed.length = v; onChange(); }, false, SampleEdit{}.length);
    if (ImGui::IsItemHovered()) Hint("How much of the sample, counted from START, plays before it fades out. 100% = to the end.");
    if (!hideAttack) {
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%.0f ms", ed.attackMs);
        FloatCell(app, "sattack", "ATTACK", ed.attackMs, 0.0f, 200.0f, 1.0f, buf, [&](float v) { ed.attackMs = v; onChange(); }, false, SampleEdit{}.attackMs);
        if (ImGui::IsItemHovered()) Hint("A fade-in. 0 = the sample's own start (a tiny click guard on drums). Longer = a softer, swelling start.");
    }
    BlockEnd(true);

    BlockBegin("TUNE / LEVEL");
    if (keySemi) {   // Sample KEY: semitones that keep the speed (the SAMPLER, the SAMPLE engines and, format 21, the drum tracks)
        if (*keySemi == 0) std::snprintf(buf, sizeof(buf), "0 st"); else std::snprintf(buf, sizeof(buf), "%+d st", static_cast<int>(*keySemi));
        FloatCell(app, "skey", "KEY", static_cast<float>(*keySemi), -12.0f, 12.0f, 1.0f, buf, [&](float v) { *keySemi = static_cast<int8_t>(std::lround(v)); onChange(); }, keyDim, 0.0f, true);
        if (ImGui::IsItemHovered()) {
            const char* what = drum ? "KEY: raises or lowers the drum sample in semitones while its length stays the same (TUNE in VOICE changes both, like a record). Option+click = 0."
                                    : "KEY: raises or lowers the sample in semitones while it keeps its speed and length (the loop stays on the beat). Option+click = 0.";
            if (keyDim) Hint("%s\nNow: SOURCE is SYNTH, the built-in kick plays alone and has no sample to shift (LAYER shifts the sample part).", what);
            else if (keyPending) Hint("%s\nNow: preparing the shifted sample; the one you heard plays until it is ready.", what);
            else Hint("%s", what);
        }
        ImGui::SameLine(0, 6);
    }
    std::snprintf(buf, sizeof(buf), "%+d ct", static_cast<int>(ed.fineCents));
    FloatCell(app, "stune", "FINE", static_cast<float>(ed.fineCents), -100.0f, 100.0f, 1.0f, buf, [&](float v) { ed.fineCents = static_cast<int8_t>(std::lround(v)); onChange(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("Fine tune in cents (100 = a semitone), on top of TUNE / ROOT.");
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%+d dB", static_cast<int>(ed.gainDb));
    FloatCell(app, "sgain", "GAIN", static_cast<float>(ed.gainDb), -24.0f, 12.0f, 1.0f, buf, [&](float v) { ed.gainDb = static_cast<int8_t>(std::lround(v)); onChange(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("Makes this sample quieter or louder before the track's VOLUME (a quiet recording, a hot one).");
    ImGui::SameLine(0, 6);
    int rv = DiscreteCell("srev", "DIRECT.", ed.reverse ? "REV" : "FWD");   // C5: short values, 11 pt
    if (rv != 0) { app.PushUndo(); ed.reverse = !ed.reverse; onChange(); }
    if (ImGui::IsItemHovered()) Hint("DIRECTION: FWD = the sample plays forward, REV = backwards.");
    BlockEnd(lastSeparator);
}

void ContextPanel::DrawSampler(AppState& app, int ti) {
    cellSize_.x = 62.0f;
    DrawSampleBlock(app, ti, 262.0f);
    DrawOutputBlock(app, ti);

    static const char* kTabs[5] = {"VOICE", "FILTER", "ENV + LFO", "CHANNEL", "AUTO"};   // the same tabs, in the same order, as a synth (OSC -> VOICE)
    const float availW = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    samplerTab_ = std::clamp(samplerTab_, 0, 4);
    for (int tb = 0; tb < 5; ++tb) {
        if (tb > 0) ImGui::SameLine(0, 4);
        if (ToggleButton(kTabs[tb], samplerTab_ == tb, ImVec2(tb == 2 ? 96.0f : 78.0f, 0), ToggleTab())) { samplerTab_ = tb; selCell_ = 0; }
    }
    ImGui::Dummy(ImVec2(1, 2));
    midilearn::SetPanelTab(kTabs[samplerTab_]);
    if (samplerTab_ == 0) DrawSamplerVoice(app, ti);
    else if (samplerTab_ == 1) DrawSamplerFilter(app, ti);
    else if (samplerTab_ == 2) DrawSamplerEnvLfo(app, ti);
    else if (samplerTab_ == 3) DrawChannel(app, ti, availW);
    else DrawAuto(app, ti, availW);
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 4));
}

void ContextPanel::DrawSamplerVoice(AppState& app, int ti) {
    const int tgt = AppState::SampleTargetOfTrack(ti);   // v44.53: the same editor for the sampler track and for the SAMPLE engine of a synth / the chord
    if (tgt < -1) return;
    const bool synthTgt = tgt >= 0;
    SamplerPatch sp = app.GetSampleTarget(tgt);   // a copy: edited here, written back by push()
    char buf[24];
    auto push = [&] { app.PutSampleTarget(tgt, sp); };

    BlockBegin("PLAY");
    static const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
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
    ImGui::SameLine(0, 6);
    const int rootMidi = sp.root;
    std::snprintf(buf, sizeof(buf), "%s%d", kNoteNames[((rootMidi % 12) + 12) % 12], rootMidi / 12 - 1);
    FloatCell(app, "sroot", "ROOT", static_cast<float>(sp.root), 24.0f, 96.0f, 1.0f, buf, [&](float v) { sp.root = static_cast<int8_t>(std::lround(v)); push(); }, sp.mode == 2, 60.0f);
    if (ImGui::IsItemHovered()) Hint(sp.mode == 1 ? "The note of the first slice; the next notes up play the next slices."
                                                  : "The note that plays the sample at its own pitch. A step on another note plays it higher or lower, like a keyboard.");
    if (sp.mode == 1) {
        ImGui::SameLine(0, 6);
        static const int kSl[5] = {4, 8, 16, 32, 0};   // 0 = HITS: the parts run between marks found in the sample
        int cur = 1; for (int i = 0; i < 5; ++i) if (kSl[i] == sp.slices) cur = i;
        if (kSl[cur] == 0) std::snprintf(buf, sizeof(buf), "HITS %d", static_cast<int>(sp.markCount)); else std::snprintf(buf, sizeof(buf), "%d", kSl[cur]);
        int sd = DiscreteCell("sslices", "SLICES", buf);
        if (sd != 0) { app.PushUndo(); sp.slices = static_cast<uint8_t>(kSl[((cur + (sd > 0 ? 1 : -1)) % 5 + 5) % 5]); push(); if (sp.slices == 0 && sp.markCount == 0) { app.SetStatus(app.FindSliceHits(hitSens_, tgt)); sp = app.GetSampleTarget(tgt); } }
        if (ImGui::IsItemHovered()) Hint("Cuts the part that plays (START / LENGTH) into this many equal slices, or HITS: slices that start where the sample has a hit (found by FIND, corrected by hand on the waveform). Slice 1 is played by ROOT, slice 2 by ROOT + 1 ...");
        if (sp.slices == 0) {
            ImGui::SameLine(0, 6);
            int fd = DiscreteCell("sfind", "FIND", "> HITS", !app.SampleFor(sp.file));
            if (fd != 0) { app.SetStatus(app.FindSliceHits(hitSens_, tgt)); sp = app.GetSampleTarget(tgt); }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Finds the hits of the sample and puts a mark on each. It replaces the marks you have now (Undo brings them back). Then fine-tune on the waveform: click = add a mark, right-click = remove the nearest one.");
            ImGui::SameLine(0, 6);
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(hitSens_ * 100 + 0.5f));
            FloatCell(app, "ssens", "SENS", hitSens_, 0.0f, 1.0f, 0.05f, buf, [&](float v) { hitSens_ = v; }, false, 0.5f);
            if (ImGui::IsItemHovered()) Hint("How soft a hit may be and still get a mark. Higher finds more (also ghost notes), lower only the loud hits. Press FIND to search again.");
        }
    }
    if (sp.mode == 1) {
        ImGui::SameLine(0, 6);
        int lay = DiscreteCell("slay", "LAY OUT", "> STEPS", !app.SampleFor(sp.file) || tgt >= kNumSynthTracks);
        if (lay != 0) { app.SetStatus(app.LayoutSamplerSlices(tgt)); sp = app.GetSampleTarget(tgt); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Writes the slice notes on the steps so that the whole loop plays through in order at the project tempo (each slice lasts as many steps as it does at this tempo). The track gets the loop's length. Undo brings the old steps back.");
    }
    if (sp.mode != 0) {
        ImGui::SameLine(0, 6);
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
    BlockEnd(true);

    SampleEdit ed;
    ed.start = sp.start; ed.length = sp.decay; ed.attackMs = sp.attackMs; ed.fineCents = sp.tuneCents; ed.gainDb = sp.gainDb; ed.reverse = sp.reverse;
    DrawSampleEditBlocks(app, ed, [&] {
        sp.start = ed.start; sp.decay = ed.length; sp.attackMs = ed.attackMs; sp.tuneCents = ed.fineCents; sp.gainDb = ed.gainDb; sp.reverse = ed.reverse;
        push();
    }, false, !synthTgt, true,   // ATTACK is on the ENV + LFO tab (the sampler's own, or a synth's envelope)
       &sp.keySemi, app.ShiftPending(sp.file, sp.keySemi));   // KEY: the SAMPLER track and (format 21) the SAMPLE engines
    if (synthTgt) return;

    BlockBegin("VOICES");
    int pv = DiscreteCell("spoly", "VOICES", sp.poly ? "POLY" : "MONO", sp.mode != 0);
    if (pv != 0 && sp.mode == 0) { app.PushUndo(); sp.poly = !sp.poly; push(); app.SetStatus(sp.poly ? "SAMPLER: HITS RING OVER EACH OTHER (4 VOICES)" : "SAMPLER: A NEW HIT CUTS THE PREVIOUS ONE"); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("MONO: a new hit cuts the previous one (a short, clean cut). POLY: up to four hits ring together. Only for ONE-SHOT.");
    BlockEnd(false);
}


// ---- the sampler's FILTER tab (format 15): the cells of a synth's FILTER, plus HIGH 12 ----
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
    cellSize_.x = 62.0f;
    BlockBegin("FILTER");
    CutoffText(buf, sizeof(buf), sp.cutoffHz, hp);
    FloatCell(app, "sfcut", "CUTOFF", CutoffNorm(sp.cutoffHz), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.cutoffHz = CutoffFromNorm(v); push(); }, false, hp ? 0.0f : 1.0f);
    if (ImGui::IsItemHovered()) Hint(hp ? "Where the high-pass starts: everything below it is cut. All the way down = OFF (the sample passes untouched)."
                                       : "Where the filter starts to cut the highs. All the way up = OPEN (the sample passes untouched).");
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.resonance * 100.0f + 0.5f));
    FloatCell(app, "sfres", "RESO", sp.resonance, 0.0f, 0.99f, 0.02f, buf, [&](float v) { sp.resonance = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("A peak at the cutoff: the higher, the more it sings (at the top it whistles by itself).");
    ImGui::SameLine(0, 6);
    int td = DiscreteCell("sftype", "TYPE", SamplerFilterTypeName(sp.filterType));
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
    ImGui::SameLine(0, 6);
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.keytrack * 100.0f + 0.5f));
    FloatCell(app, "sfkey", "KEYTRK", sp.keytrack, 0.0f, 1.0f, 0.05f, buf, [&](float v) { sp.keytrack = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("Notes above ROOT open the filter further (100% = it follows the note exactly), notes below close it.");
    BlockEnd(true);

    BlockBegin("ON EVERY HIT");
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.filterEnv * 100.0f + 0.5f));
    FloatCell(app, "sfenv", "ENV AMT", sp.filterEnv, 0.0f, 1.0f, 0.05f, buf, [&](float v) { sp.filterEnv = v; push(); }, false, 0.0f);
    if (ImGui::IsItemHovered()) Hint("How far each hit opens the filter (100% = five times the cutoff) before it closes again over F.DECAY. On a LOOP every pass opens it.");
    ImGui::SameLine(0, 6);
    TimeText(buf, sizeof(buf), sp.filterDecay);
    FloatCell(app, "sfdec", "F.DECAY", sp.filterDecay, 0.01f, 2.0f, 0.02f, buf, [&](float v) { sp.filterDecay = v; push(); }, false, 0.2f);
    if (ImGui::IsItemHovered()) Hint("How fast the filter closes again after a hit (with ENV AMT above 0).");
    ImGui::SameLine(0, 8);
    const viz::NoteClock note = sp.mode != 2 && app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                                    : viz::NoteClock{};   // a LOOP has no notes to follow
    DrawSamplerFilterCurve(sp, ImVec2(150.0f, cellSize_.y > 10.0f ? cellSize_.y : 44.0f), TrackColor(kSamplerTrackIndex), note);
    if (ImGui::IsItemHovered()) Hint("The sound after the filter: low frequencies on the left, high on the right. With ENV AMT the coloured curve and the dot show where it is now; grey = where the knobs stand.");
    BlockEnd(false);
    WindowHint("FILTER: CUTOFF / RESO shape the tone. ENV AMT + F.DECAY open the filter on every hit. KEYTRK: higher notes brighter. AUTO draws CUTOFF / RESO.");   // C5: info line
}

void ContextPanel::DrawSamplerEnvLfo(AppState& app, int ti) {
    SamplerPatch sp = app.GetSampleTarget(-1);
    auto push = [&] { app.PutSampleTarget(-1, sp); };
    const bool loop = sp.mode == 2;
    char buf[24];
    cellSize_.x = 62.0f;
    const float previewH = cellSize_.y > 10.0f ? cellSize_.y : 44.0f;
    {   // the pictures are the synths' own: a SynthPatch that carries only these values
        SynthPatch view;
        view.attack = sp.attackMs / 1000.0f; view.decay = sp.envDecay; view.sustain = sp.sustain; view.release = sp.ReleaseIsEnd() ? 2.0f : sp.release;
        view.lfoTarget = sp.lfoTarget == 1 ? LfoTarget::Cutoff : sp.lfoTarget == 2 ? LfoTarget::Pitch : sp.lfoTarget == 3 ? LfoTarget::Volume : LfoTarget::Off;
        view.lfoRateHz = sp.lfoRate; view.lfoDepth = sp.lfoDepth; view.lfoShape = static_cast<Waveform>(std::clamp<int>(sp.lfoShape, 0, 3));
        BlockBegin("ENVELOPE");
        const viz::NoteClock note = !loop && app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                                 : viz::NoteClock{};
        DrawEnvelope(view, ImVec2(96.0f, previewH), loop ? vis::kLineHi : vis::kAccent, note.on, note.since, note.gate);
        if (ImGui::IsItemHovered()) Hint(loop ? "A LOOP keeps playing with the scene: only ATTACK fades it in, the rest of the ENV does not shape it (the LFO moves its CUTOFF and VOLUME)."
                                              : "The level of each hit: up over ATTACK, down to SUSTAIN over DECAY, held while the step lasts, then RELEASE.");
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%.0f ms", static_cast<double>(sp.attackMs));
        FloatCell(app, "seatk", "ATTACK", TimeNorm(sp.attackMs, 2000.0f), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.attackMs = std::round(TimeFromNorm(v, 0.0f, 2000.0f)); push(); }, false, TimeNorm(SamplerPatch{}.attackMs, 2000.0f));
        if (ImGui::IsItemHovered()) Hint("A fade-in at the start of each hit (a LOOP: when it starts). 0 = the sample's own start; longer = a softer, swelling start (up to 2 s).");
        ImGui::SameLine(0, 6);
        TimeText(buf, sizeof(buf), sp.envDecay);
        FloatCell(app, "sedec", "DECAY", TimeNorm(sp.envDecay, 4.0f), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.envDecay = TimeFromNorm(v, 0.005f, 4.0f); push(); }, loop || sp.sustain >= 1.0f, TimeNorm(0.3f, 4.0f));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the hit falls from the top to SUSTAIN. Nothing to fall with SUSTAIN at 100%.");
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.sustain * 100.0f + 0.5f));
        FloatCell(app, "sesus", "SUSTAIN", sp.sustain, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.sustain = v; push(); }, loop, 1.0f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The level the hit holds while the step lasts (draw a longer step = a longer note). 100% = the sample at full level.");
        ImGui::SameLine(0, 6);
        if (sp.ReleaseIsEnd()) std::snprintf(buf, sizeof(buf), "END"); else TimeText(buf, sizeof(buf), sp.release);
        FloatCell(app, "serel", "RELEASE", TimeNorm(sp.release, kSamplerReleaseEnd), 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.release = v >= 0.999f ? kSamplerReleaseEnd : TimeFromNorm(v, 0.005f, kSamplerReleaseEnd * 0.98f); push(); }, loop, 1.0f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the hit fades out when its step ends. All the way up = END: the step's length is not used, the sample plays to its end (as before).");
        BlockEnd(true);

        BlockBegin("LFO");
        DrawLfoPreview(view, ImVec2(80.0f, previewH));
        if (ImGui::IsItemHovered()) Hint("The LFO: a slow wave that moves the CUTOFF, the PITCH or the VOLUME of the sampler (a LOOP: CUTOFF and VOLUME, its pitch stays on the beat).");
        ImGui::SameLine(0, 6);
        int lt = DiscreteCell("sltgt", "TARGET", SamplerLfoTargetName(sp.lfoTarget));
        if (lt != 0) { app.PushUndo(); sp.lfoTarget = static_cast<uint8_t>(((sp.lfoTarget + (lt > 0 ? 1 : -1)) % kNumSamplerLfoTargets + kNumSamplerLfoTargets) % kNumSamplerLfoTargets); push(); app.SetStatus(std::string("SAMPLER LFO: ") + SamplerLfoTargetName(sp.lfoTarget)); }
        if (ImGui::IsItemHovered()) Hint("What the LFO moves: OFF, CUTOFF (the filter, +-3 octaves at full depth), PITCH (+-1 octave), VOLUME.");
        const bool lfoOff = sp.lfoTarget == 0;
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), sp.lfoRate < 1.0f ? "%.2f Hz" : "%.1f Hz", static_cast<double>(sp.lfoRate));
        const float rateNorm = std::log(sp.lfoRate / 0.05f) / std::log(400.0f);
        FloatCell(app, "slrate", "RATE", rateNorm, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.lfoRate = std::clamp(0.05f * std::pow(400.0f, v), 0.05f, 20.0f); push(); }, lfoOff, std::log(2.0f / 0.05f) / std::log(400.0f));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How fast the LFO moves: 0.05 Hz (one wave in 20 s) to 20 Hz.");
        ImGui::SameLine(0, 6);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(sp.lfoDepth * 100.0f + 0.5f));
        FloatCell(app, "sldep", "DEPTH", sp.lfoDepth, 0.0f, 1.0f, 0.01f, buf, [&](float v) { sp.lfoDepth = v; push(); }, lfoOff, 0.3f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("How far the LFO moves its target.");
        ImGui::SameLine(0, 6);
        int ls = DiscreteCell("slshape", "SHAPE", SamplerLfoShapeName(sp.lfoShape), lfoOff);
        if (ls != 0) { app.PushUndo(); sp.lfoShape = static_cast<uint8_t>(((sp.lfoShape + (ls > 0 ? 1 : -1)) % kNumSamplerLfoShapes + kNumSamplerLfoShapes) % kNumSamplerLfoShapes); push(); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The shape of the wave: SINE, TRI(angle), SAW, SQUARE.");
        BlockEnd(false);
    }
    WindowHint(loop ? "LOOP: the sample plays by itself: ATTACK fades it in, DECAY / SUSTAIN / RELEASE are not used. The LFO moves its CUTOFF and VOLUME." : "The step's length is how long a hit holds (SUSTAIN), then RELEASE. RELEASE at END = the whole sample, whatever the step's length.");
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
    presetIdx_[slot] = idx;
}

void ContextPanel::DrawPresetBlock(AppState& app, int ti, float width) {
    int slot = PresetSlotForTrack(ti);
    const SynthPatch& patch = TrackPatch(app, ti);
    const int total = static_cast<int>(AllSynthPresets().size() + app.CustomSynthPresetNamesCached().size());

    BlockBegin("PRESET");
    const float arrowW = 26.0f;
    int cur = presetIdx_[slot] < total ? presetIdx_[slot] : -1;
    // < > step through the category the browser was last left on; the wide button in the middle opens the browser
    if (ImGui::Button("<##presetPrev", ImVec2(arrowW, 0))) { int n = browser_.Step(app, cur, -1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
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
    if (ImGui::Button(">##presetNext", ImVec2(arrowW, 0))) { int n = browser_.Step(app, cur, +1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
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
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { app.PushSoundUndo(); AdjustTrackPatchParam(app, ti, 0, 1, false); presetIdx_[slot] = -1; }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { app.PushSoundUndo(); AdjustTrackPatchParam(app, ti, 0, -1, false); presetIdx_[slot] = -1; }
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
    if (patch.engineType == SynthEngineType::Sample) { ImGui::Dummy(ImVec2(1, 3)); DrawSampleBlock(app, ti, width); }   // v44.53: the sample of this sound (file, HEAR, MINE, waveform)
    BlockEnd();
}

void ContextPanel::DrawSound(AppState& app, int ti) {
    const SynthPatch& patch = TrackPatch(app, ti);
    int total = NumPatchParams(patch.engineType);

    // Split the patch rows into the four tab groups by name (row 0 = ENGINE
    // type, handled by the engine button in the PRESET block).
    std::vector<int> src, osc2, thick, filt, env, lfo, voice;
    for (int idx = 1; idx < total; ++idx) {
        std::string n = PatchParamName(patch.engineType, idx);
        if (n == "ATTACK" || n == "DECAY" || n == "SUSTAIN" || n == "RELEASE") env.push_back(idx);
        else if (StartsWith(n, "LFO")) lfo.push_back(idx);
        else if (n == "GLIDE" || n == "VOLUME") voice.push_back(idx);
        else if (StartsWith(n, "OSC2")) osc2.push_back(idx);
        else if (n == "CUTOFF" || n == "RESONANCE" || n == "ENV AMT" || n == "FILT DECAY" || n == "FILTER" || n == "KEYTRACK") filt.push_back(idx);
        else if (patch.engineType == SynthEngineType::Sample && (n == "PHASE SYNC" || n == "DRIFT")) continue;   // v44.53: nothing to align or wander in a recording
        else if (n == "UNISON" || StartsWith(n, "UNI ") || StartsWith(n, "SUB ") || n == "NOISE" || n == "DRIVE" || n == "PHASE SYNC" || n == "DRIFT") thick.push_back(idx);
        else src.push_back(idx);
    }

    // ---- left: PRESET (+ engine button) and the two values you always want in reach ----
    const float presetW = 262.0f;
    cellSize_.x = 62.0f;
    DrawPresetBlock(app, ti, presetW);
    DrawOutputBlock(app, ti);   // C3 part 3: LEVEL + PAN of the channel (the patch's GLIDE and VOLUME are on the OSC tab, VOICE)

    // ---- right: tabs ----
    static const char* kTabs[5] = {"OSC", "FILTER", "ENV + LFO", "CHANNEL", "AUTO"};   // C3 part 3: EQ + FX are one CHANNEL tab
    const bool sampleEngine = patch.engineType == SynthEngineType::Sample;   // v44.53: the OSC tab becomes the SAMPLE tab
    float availW = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    for (int tb = 0; tb < 5; ++tb) {
        if (tb > 0) ImGui::SameLine(0, 4);
        bool on = (synthTab_ == tb);
        if (ToggleButton(tb == 0 && sampleEngine ? "SAMPLE" : kTabs[tb], on, ImVec2(tb == 2 ? 96.0f : 78.0f, 0), ToggleTab())) { synthTab_ = tb; selCell_ = 0; }
    }
    ImGui::Dummy(ImVec2(1, 2));
    midilearn::SetPanelTab(kTabs[std::clamp(synthTab_, 0, 4)]);   // the SAMPLE tab is the OSC tab of a SAMPLE engine

    // cell width adapts to what the tab holds, so even an FM patch fits one row
    auto fit = [&](int nCells, int nGroups, float extra) {
        float cw = (availW - extra - nGroups * 19.0f - 6.0f * std::max(0, nCells - nGroups)) / std::max(1, nCells);
        cellSize_.x = std::clamp(cw, 40.0f, 70.0f);
    };
    // sound views: where this track's newest note is while its scene plays on LIVE (no dot otherwise)
    const viz::NoteClock note = app.EditIsPlaying() ? viz::LastNote(app.CurrentPattern().tracks[ti], app.CurrentPattern(), viz::MakeBeatClock(app.sequencer, app.project))
                                                    : viz::NoteClock{};
    auto group = [&](const char* title, const std::vector<int>& list, bool sep, float previewW = 0.0f) {
        if (list.empty()) return;
        BlockBegin(title);
        const float previewH = cellSize_.y > 10.0f ? cellSize_.y : 44.0f;
        if (std::string(title) == "ENVELOPE") {
            DrawEnvelope(patch, ImVec2(previewW, previewH), vis::kAccent, note.on, note.since, note.gate);
            if (ImGui::IsItemHovered()) Hint("The level of each note: up over ATTACK, down to SUSTAIN over DECAY, held while the step lasts, then RELEASE. The dot = the note that plays now.");
        } else if (std::string(title) == "LFO") DrawLfoPreview(patch, ImVec2(previewW, previewH));
        else if (std::string(title) == "FILTER" && previewW > 0.0f) {
            viz::DrawFilterView("##vizfilt", ImVec2(previewW, previewH), patch.cutoffHz, patch.resonance, patch.filter24 || patch.acid, false, false,
                                TrackColor(ti), patch.envAmount, patch.filterDecay, note);
            if (ImGui::IsItemHovered()) Hint("The sound after the filter: lows on the left, highs on the right. Grey = where the knobs stand; the coloured curve and the dot = where the filter is now (ENV AMT opens it on every note, F.DECAY closes it).");
        }
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0 || previewW > 0.0f) ImGui::SameLine(0, 6);
            PatchCell(app, ti, list[i]);
        }
        BlockEnd(sep);
    };

    if (synthTab_ == 0 && sampleEngine) {
        cellSize_.x = 62.0f;
        DrawSamplerVoice(app, ti);
        ImGui::Dummy(ImVec2(1, 2));
        fit(static_cast<int>(thick.size() + voice.size()), voice.empty() ? 1 : 2, 0.0f);
        const float keepH = cellSize_.y; cellSize_.y = std::min(cellSize_.y, 34.0f);   // one panel height holds both rows
        group("UNISON / LAYERS", thick, !voice.empty());
        group("VOICE", voice, false);
        cellSize_.y = keepH;
    } else if (synthTab_ == 0) {
        int groups = (src.empty() ? 0 : 1) + (osc2.empty() ? 0 : 1) + (thick.empty() ? 0 : 1) + (voice.empty() ? 0 : 1);
        fit(static_cast<int>(src.size() + osc2.size() + thick.size() + voice.size()), groups, 0.0f);
        group("SOURCE", src, true);
        group("OSC 2", osc2, true);
        group("UNISON / LAYERS", thick, !voice.empty());
        group("VOICE", voice, false);   // C3 part 3: GLIDE + the patch's own VOLUME (was the OUTPUT block)
        char uni[160];   // C5: the explanation is in the info line while the mouse is over the panel
        std::snprintf(uni, sizeof uni, "UNISON: detuned copies of the voice (up to %d, chords %d per note). SUB / NOISE / DRIVE work on every engine.",
                      kMaxUnisonVoices, ChordVoice::kMaxChordUnison);
        WindowHint(uni);
    } else if (synthTab_ == 1) {
        if (filt.empty()) {
            ImGui::Dummy(ImVec2(1, 8));
            ImGui::TextDisabled("The FM engine has no filter - shape the tone with the operator levels on the OSC tab.");
        } else {
            fit(static_cast<int>(filt.size()), 1, 156.0f);
            cellSize_.x = std::max(cellSize_.x, 62.0f);
            group("FILTER", filt, false, 150.0f);
            WindowHint("CUTOFF / RESO shape the tone, ENV AMT + F.DECAY make it open and close on every note, FILTER 24 dB is steeper, ACID is the 303-style filter where accented steps open it further, KEYTRK makes high notes brighter.");
        }
    } else if (synthTab_ == 2) {
        fit(static_cast<int>(env.size() + lfo.size()), 2, 96.0f + 80.0f);
        group("ENVELOPE", env, true, 96.0f);
        group("LFO", lfo, false, 80.0f);
        ImGui::NewLine();
    } else if (synthTab_ == 3) {
        DrawChannel(app, ti, availW);
    } else {
        DrawAuto(app, ti, availW);
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 4));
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

void ContextPanel::DrawChords(AppState& app, int ti) {
    (void)ti;
    cellSize_.x = 68.0f;

    // ---- CHORDS: v44.46 the progression picker (PROGRESSION, CUSTOM, APPLY) is gone: START FROM in CHORD LAB does the same, with the
    // chords in front of you. What stays here is what CHORD LAB does not do: follow the key, a random progression, clear.
    BlockBegin("CHORDS");
    const float blockW = 330.0f;
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.40f, 0.34f, 1.0f));
    if (ImGui::Button("OPEN CHORD LAB", ImVec2(blockW, 0))) app.OpenTool(AppState::Tool::ChordLab);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) Hint("Build a progression: the palette of the key, START FROM a typical progression, a loop of blocks. Esc closes it.");
    ImGui::TextDisabled("in %s %s  (change in the header)", kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)],
                        kScaleNames[std::clamp(app.project.randomizerScale, 0, kNumScales - 1)]);
    {
        // Written chords never change by themselves when the key / scale changes.
        const Pattern& cpat = app.CurrentPattern();
        if (app.SceneChordsOutOfKey(cpat)) {
            ImGui::PushStyleColor(ImGuiCol_Text, vis::kOnV);
            ImGui::TextUnformatted("chords here were written in");
            ImGui::SameLine(0, 4);
            ImGui::Text("%s %s", kKeyNames[std::clamp<int>(app.ChordsSrcKey(cpat), 0, kNumKeys - 1)], kScaleNames[std::clamp<int>(app.ChordsSrcScale(cpat), 0, kNumScales - 1)]);
            ImGui::PopStyleColor();
        }
        bool follow = app.project.chordsFollowKey;
        if (ImGui::Button("ADJUST CHORDS TO SCALE", ImVec2(blockW * 0.58f, 0))) app.AdjustChordsToScale(false);
        if (ImGui::IsItemHovered()) Hint("Move the chords of this scene to the project key / scale\n(transpose by the key change, then snap to the scale). Undo restores them.");
        ImGui::SameLine(0, 4);
        if (ToggleButton("FOLLOW KEY", follow, ImVec2(blockW * 0.38f, 0))) app.project.chordsFollowKey = !follow;
        if (ImGui::IsItemHovered()) Hint("OFF (default): changing KEY / SCALE leaves written chords as they are.\nON: every scene's chords are re-tuned automatically when KEY / SCALE changes.");
        if (MiniButton("ADJUST MELODY TOO")) app.AdjustChordsToScale(true);
        if (ImGui::IsItemHovered()) Hint("Same, but also the three synth tracks of this scene");
    }
    if (ImGui::Button("RANDOM", ImVec2(88, 0))) app.RandomizeChordProgression();
    if (ImGui::IsItemHovered()) Hint("A random progression in the key: held chords, one per even part of the scene. How they are played (ARP, STRUM...) is PLAY in CHORD LAB.");
    ImGui::SameLine(0, 4);
    if (ImGui::Button("CLEAR", ImVec2(70, 0))) { app.ClearChordTrack(); app.SetStatus("CHORD TRACK CLEARED"); }
    BlockEnd(false);

    // C2 part 3b: VOICING (triad / 7th, STACK / ARP, arp style and rate, chord length) and the chord editor window are gone: how the
    // chords are played is PLAY in CHORD LAB (it plays them, it does not write them into the steps), single chords are built there.
    ImGui::Dummy(ImVec2(1, 4));
    // (the chord track's sends / insert FX / length live in the SOUND view)
}

// C2 part 3: the 0..1 positions of the SOUND column's CUTOFF (log, 100 Hz..18 kHz) and ATTACK / RELEASE (square root, 0..2000 ms)
namespace {
float ChordCutoffPos(float hz) { return std::log(std::clamp(hz, 100.0f, 18000.0f) / 100.0f) / std::log(180.0f); }
float ChordCutoffHz(float pos) { return 100.0f * std::pow(180.0f, std::clamp(pos, 0.0f, 1.0f)); }
float ChordEnvPos(float ms) { return std::sqrt(std::clamp(ms / 2000.0f, 0.0f, 1.0f)); }
float ChordEnvMs(float pos) { pos = std::clamp(pos, 0.0f, 1.0f); return 2000.0f * pos * pos; }
} // namespace

// C2 part 3: CHORD LAB's SOUND column. Drawn by CHORD LAB in place of nothing else of this panel, so the browser is drawn here too.
bool ContextPanel::DrawChordSoundColumn(AppState& app, ImVec2 a, float w) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB SOUND");
    const int ti = app.ChordTi(), slot = PresetSlotForTrack(ti);   // CHORD 2: the chord track CHORD LAB works on
    const int total = static_cast<int>(AllSynthPresets().size() + app.CustomSynthPresetNamesCached().size());
    const int cur = presetIdx_[slot] < total ? presetIdx_[slot] : -1;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool all = false;
    ImGui::PushID("##labsound");
    ImGui::SetCursorScreenPos(a);
    {   // the preset: the same button as in the instrument block (opens the browser), then < > and ALL KNOBS...
        const float arrowW = 30.0f, allW = 104.0f;
        const float bw = std::max(60.0f, w - 2.0f * arrowW - allW - 12.0f);
        const PresetBrowser::Item* it = cur >= 0 ? browser_.Find(app, cur) : nullptr;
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
        if (ImGui::Button("<##lprev", ImVec2(arrowW, 0))) { const int n = browser_.Step(app, cur, -1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
        if (ImGui::IsItemHovered()) Hint("The preset before (in the category the browser was left on).");
        ImGui::SameLine(0, 4);
        if (ImGui::Button(">##lnext", ImVec2(arrowW, 0))) { const int n = browser_.Step(app, cur, +1); if (n >= 0) ApplyPresetToTrack(app, ti, n); }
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
    const float cw = (w - 5.0f * 5.0f) / 6.0f;
    static const char* const kCap[6] = {"CUTOFF", "ATTACK", "RELEASE", "WIDTH", "REVERB", "LEVEL"};
    char txt[6][24];
    float v[6];
    v[0] = ChordCutoffPos(patch.cutoffHz);
    v[1] = ChordEnvPos(patch.attack * 1000.0f);
    v[2] = ChordEnvPos(patch.release * 1000.0f);
    v[3] = mt.width; v[4] = mt.reverbSend; v[5] = mt.volume;
    if (patch.cutoffHz >= 1000.0f) std::snprintf(txt[0], sizeof txt[0], "%.1f k", patch.cutoffHz / 1000.0f);
    else std::snprintf(txt[0], sizeof txt[0], "%d Hz", static_cast<int>(patch.cutoffHz + 0.5f));
    std::snprintf(txt[1], sizeof txt[1], "%d ms", static_cast<int>(patch.attack * 1000.0f + 0.5f));
    std::snprintf(txt[2], sizeof txt[2], "%d ms", static_cast<int>(patch.release * 1000.0f + 0.5f));
    for (int k = 3; k < 6; ++k) std::snprintf(txt[k], sizeof txt[k], "%d %%", static_cast<int>(v[k] * 100.0f + 0.5f));
    static const char* const kHint[6] = {
        "CUTOFF: how bright the chords are (the filter of the chord instrument). Lower = darker, softer.",
        "ATTACK: how fast a chord comes in. Longer = it swells in, like a pad.",
        "RELEASE: how long a chord rings after it lets go.",
        "WIDTH: how wide the chords sit in stereo. 0 % = mono, 100 % = as is, 200 % = extra wide.",
        "REVERB: how much of the chords goes to the reverb of the project.",
        "LEVEL: how loud the chord track is (its fader in the mixer).",
    };
    // one size for the six captions: 11 px, smaller only when RELEASE (the longest) would not fit
    const float relW = ImGui::GetFont()->CalcTextSizeA(11.0f, FLT_MAX, 0.0f, "RELEASE").x;
    const float capSize = std::clamp(11.0f * cw / std::max(1.0f, relW), 8.0f, 11.0f);
    for (int k = 0; k < 6; ++k) {
        const float x = a.x + k * (cw + 5.0f);
        const bool on = !(k == 0 && fm);
        dl->AddText(nullptr, capSize, ImVec2(x, ky), vis::kTextDim, kCap[k]);
        ImGui::SetCursorScreenPos(ImVec2(x, ky + 16.0f));
        ValueSpec sp;
        if (k < 3) {   // typed in Hz / ms (the review of #50 found 800 typed into CUTOFF giving 18 kHz)
            sp.lo = 0.0f; sp.hi = 1.0f; sp.step = 0.004f; sp.wheel = 0.02f; sp.text = on ? txt[k] : "-"; sp.unit = k == 0 ? " Hz" : " ms";
            if (k == 0) { sp.toTyped = ChordCutoffHz; sp.fromTyped = ChordCutoffPos; }
            else { sp.toTyped = ChordEnvMs; sp.fromTyped = ChordEnvPos; }
        }
        else { sp.lo = 0.0f; sp.hi = k == 3 ? 2.0f : 1.0f; sp.step = 0.005f; sp.wheel = 0.01f; sp.scale = 100.0f; sp.unit = " %"; sp.text = txt[k]; }
        sp.def = k == 0 ? std::log(9.0f) / std::log(180.0f) : k == 1 ? std::sqrt(0.0025f) : k == 2 ? 0.2f : k == 3 ? 1.0f : k == 4 ? 0.0f : 0.8f;
        float nv = v[k];
        char id[16]; std::snprintf(id, sizeof id, "##lk%d", k);
        const ValueResult r = ValueField(id, &nv, sp, cw, on);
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
            if (k < 3) { app.PushEditedPatchToEngine(true, PatchIdxForTrack(ti)); presetIdx_[slot] = -1; }
        }
        if (r.cancelled) app.DropLastUndo();
    }
    ImGui::PopID();
    {   // the preset browser (the instrument block is not drawn while CHORD LAB shows its columns)
        const int bt = browser_.TrackIndex();
        const int bslot = bt >= 0 ? (PresetSlotForTrack(bt)) : 0;
        browser_.Draw(app, bt >= 0 ? presetIdx_[bslot] : -1, [&](int idx) { if (bt >= 0) ApplyPresetToTrack(app, bt, idx); });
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
    cellSize_ = ImVec2(60.0f, 66.0f);   // C5: taller cells so the knob is big enough to read (the panel has the room)
    // LEFT / RIGHT move the selection through last frame's cell list.
    if (lastCellCount_ > 0) {
        if (keys_.left) selCell_ = std::max(0, selCell_ - 1);
        if (keys_.right) selCell_ = std::min(lastCellCount_ - 1, selCell_ + 1);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !keys_.up && !keys_.down) pendingUndo_ = false;

    if (app.openChannelTab) {   // C3 part 3: a click on the EQ shape of a MIXER row
        app.openChannelTab = false;
        if (t.type == TrackType::Drum) drumTab_ = 1; else if (t.type == TrackType::Sampler) samplerTab_ = 3; else synthTab_ = 3;
        if (t.type == TrackType::Chord) chordTab_ = 1;
        selCell_ = 0;
    }
    {   // MIDI LEARN: a turned Launchkey knob whose cell is on another tab brings that tab up (its name, as it was learned)
        midimap::State& mg = midimap::G();
        if (!mg.wantPanelTab.empty()) {
            const std::string w = mg.wantPanelTab;
            mg.wantPanelTab.clear();
            static const char* kSynth[5] = {"OSC", "FILTER", "ENV + LFO", "CHANNEL", "AUTO"};
            static const char* kSampler[5] = {"VOICE", "FILTER", "ENV + LFO", "CHANNEL", "AUTO"};
            static const char* kDrum[3] = {"VOICE", "CHANNEL", "AUTO"};
            auto pick = [&](const char* const* names, int n, int* tab) { for (int i = 0; i < n; ++i) if (w == names[i]) { *tab = i; selCell_ = 0; } };
            if (t.type == TrackType::Drum) pick(kDrum, 3, &drumTab_);
            else if (t.type == TrackType::Sampler) pick(kSampler, 5, &samplerTab_);
            else {
                if (t.type == TrackType::Chord) chordTab_ = w == "CHORDS" ? 0 : 1;
                pick(kSynth, 5, &synthTab_);
            }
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
    } else if (t.type == TrackType::Chord && chordTab_ == 0) {
        midilearn::SetPanelTab("CHORDS");
        DrawChords(app, ti);
        // sends / insert FX / length for the chord track live in SOUND
    } else {
        DrawSound(app, ti);
    }

    lastCellCount_ = cellCounter_;
    selCell_ = std::clamp(selCell_, 0, std::max(0, cellCounter_ - 1));
    midilearn::SetPanelTab("");
    ImGui::PopID();

    // the preset browser belongs to the track it was opened for, not to the one selected now
    {
        const int bt = browser_.TrackIndex();
        const int bslot = bt >= 0 ? (PresetSlotForTrack(bt)) : 0;
        browser_.Draw(app, bt >= 0 ? presetIdx_[bslot] : -1, [&](int idx) { if (bt >= 0) ApplyPresetToTrack(app, bt, idx); });
    }
}

} // namespace t8::desktop
