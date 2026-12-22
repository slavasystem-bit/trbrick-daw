#include "FxPanel.h"
#include "KnobWidgets.h"
#include "LiveWidgets.h"
#include "ValueField.h"
#include "MixLabPanel.h"
#include "Visual.h"
#include "imgui.h"
#include "InfoLine.h"
#include "SoundViz.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace t8::desktop {

void FxPanel::Draw(AppState& app) {
    SceneLock lock(app.sequencer.PatternMutex(), "FX");
    FxSettings& fx = app.project.fx;
    const ImVec2 kKnobSize(40.0f, 40.0f);   // same size as the SOUND tab knobs (was 58: MASTER FX looked like another program)
    const float kBlockGap = 28.0f, kViewW = 120.0f, kKnobGap = 12.0f;   // DELAY | REVERB | DISTORTION fit one row at 1024 points (touch layout)
    static const FxSettings kFxDef{};                 // C3: Option+click on a knob puts these back
    static const MasterChainSettings kChainDef{};

    ImGui::PushID("FxPanel");
    // Sound views (one well per block, like the LFO preview): as tall as a knob column, placed before the block's knobs.
    const viz::BeatClock clk = viz::MakeBeatClock(app.sequencer, app.project);
    const float viewH = ImGui::GetTextLineHeightWithSpacing() + kKnobSize.y;
    auto view = [&](auto&& draw, const char* hint) {
        draw();
        if (ImGui::IsItemHovered()) Hint("%s", hint);
        ImGui::SameLine(0, 14);
    };
    // C1: the title (MASTER FX, what it does, key F, x) is the tool strip that main draws above

    // ---- DELAY --------------------------------------------------------
    ImGui::BeginGroup();
    ImGui::TextColored(vis::kHeadingV, "DELAY");
    // Tempo-synced division, not a free time knob -- same prev/next
    // browse as every other discrete-index control in this UI (Scenes/
    // KIT browser), since kDelayDivisions is a fixed named list, not a
    // continuous range.
    ImGui::TextDisabled("TIME");
    ImGui::SameLine();
    if (MiniButton("<##dt")) { app.PushSoundUndo(); fx.delayDivisionIndex = (fx.delayDivisionIndex - 1 + kNumDelayDivisions) % kNumDelayDivisions; }
    ImGui::SameLine();
    ImGui::Text("%s", kDelayDivisions[std::clamp(fx.delayDivisionIndex, 0, kNumDelayDivisions - 1)].label);
    ImGui::SameLine();
    if (MiniButton(">##dt")) { app.PushSoundUndo(); fx.delayDivisionIndex = (fx.delayDivisionIndex + 1) % kNumDelayDivisions; }

    view([&] { viz::DrawDelayView(ImVec2(kViewW, viewH), fx.delayTimeSec, fx.delayFeedback, fx.delayTone, fx.delayPingPong, fx.delayLevel, clk); },
         "The echoes: grey = the note, amber = its repeats. TIME spaces them, FEEDBACK makes them last, LEVEL = how loud, TONE darkens the later ones. PING-PONG: left (top), right (bottom).");
    float newFeedback = fx.delayFeedback;
    char fbBuf[8]; std::snprintf(fbBuf, sizeof(fbBuf), "%d%%", static_cast<int>(fx.delayFeedback * 100));
    KnobColumn("FEEDBACK", fbBuf, [&] {
        newFeedback = KnobAbsolute("fb", fx.delayFeedback, 0.0f, 0.9f, "DELAY FEEDBACK %.0f%%", kKnobSize, kFxDef.delayFeedback, 100.0f);
    });
    ImGui::SameLine(0, kKnobGap);
    float newTone = fx.delayTone;
    char tnBuf[8]; std::snprintf(tnBuf, sizeof(tnBuf), "%d%%", static_cast<int>(fx.delayTone * 100 + 0.5f));
    KnobColumn("TONE", tnBuf, [&] {
        newTone = KnobAbsolute("dtone", fx.delayTone, 0.0f, 1.0f, "DELAY TONE %.0f%%", kKnobSize, kFxDef.delayTone, 100.0f);
    });
    ImGui::SameLine(0, kKnobGap);
    bool newPing = fx.delayPingPong;
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(1, 14));
    Check("PING-PONG", &newPing);
    ImGui::EndGroup();
    ImGui::SameLine(0, kKnobGap);
    float newDelayLevel = fx.delayLevel;
    char dlBuf[8]; std::snprintf(dlBuf, sizeof(dlBuf), "%d%%", static_cast<int>(fx.delayLevel * 100));
    KnobColumn("LEVEL", dlBuf, [&] {
        newDelayLevel = KnobAbsolute("dl", fx.delayLevel, 0.0f, 1.0f, "DELAY LEVEL %.0f%%", kKnobSize, kFxDef.delayLevel, 100.0f);
    });
    ImGui::EndGroup();

    ImGui::SameLine(0, kBlockGap);

    // ---- REVERB ---------------------------------------------------------
    ImGui::BeginGroup();
    ImGui::TextColored(vis::kHeadingV, "REVERB");
    view([&] { viz::DrawReverbView(ImVec2(kViewW, viewH), fx.reverbSize, fx.reverbDamp, fx.reverbPreMs, fx.reverbLevel, clk); },
         "The tail after a hit: PRE = the gap before it, SIZE = how long it rings, DAMP = how soon the bright top (the highs) dies, LEVEL = how loud.");
    float newSize = fx.reverbSize;
    char szBuf[8]; std::snprintf(szBuf, sizeof(szBuf), "%d%%", static_cast<int>(fx.reverbSize * 100));
    KnobColumn("SIZE", szBuf, [&] {
        newSize = KnobAbsolute("rs", fx.reverbSize, 0.0f, 0.97f, "REVERB SIZE %.0f%%", kKnobSize, kFxDef.reverbSize, 100.0f);
    });
    ImGui::SameLine(0, kKnobGap);
    float newDamp = fx.reverbDamp;
    char dmBuf[8]; std::snprintf(dmBuf, sizeof(dmBuf), "%d%%", static_cast<int>(fx.reverbDamp * 100 + 0.5f));
    KnobColumn("DAMP", dmBuf, [&] {
        newDamp = KnobAbsolute("rd", fx.reverbDamp, 0.0f, 1.0f, "REVERB DAMP %.0f%%", kKnobSize, kFxDef.reverbDamp, 100.0f);
    });
    ImGui::SameLine(0, kKnobGap);
    float newPre = fx.reverbPreMs;
    char prBuf[12]; std::snprintf(prBuf, sizeof(prBuf), "%d ms", static_cast<int>(fx.reverbPreMs + 0.5f));
    KnobColumn("PRE", prBuf, [&] {
        newPre = KnobAbsolute("rpre", fx.reverbPreMs, 0.0f, 120.0f, "REVERB PRE-DELAY %.0fMS", kKnobSize, kFxDef.reverbPreMs);
    });
    ImGui::SameLine(0, kKnobGap);
    float newRevLevel = fx.reverbLevel;
    char rlBuf[8]; std::snprintf(rlBuf, sizeof(rlBuf), "%d%%", static_cast<int>(fx.reverbLevel * 100));
    KnobColumn("LEVEL", rlBuf, [&] {
        newRevLevel = KnobAbsolute("rl", fx.reverbLevel, 0.0f, 1.0f, "REVERB LEVEL %.0f%%", kKnobSize, kFxDef.reverbLevel, 100.0f);
    });
    ImGui::EndGroup();

    // Narrow window (touch layout, 1024pt): DISTORTION does not fit after REVERB and would sit
    // outside the panel with no sideways scroll, so it starts its own row instead.
    {
        const float distW = 110.0f + 14.0f + kKnobSize.x + ImGui::GetStyle().ItemSpacing.x;
        const float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        if (ImGui::GetItemRectMax().x + kBlockGap + distW <= rightEdge) ImGui::SameLine(0, kBlockGap);
        else ImGui::Spacing();
    }

    // ---- DISTORTION -------------------------------------------------------
    ImGui::BeginGroup();
    ImGui::TextColored(vis::kHeadingV, "DISTORTION");
    view([&] { viz::DrawDriveView(ImVec2(110.0f, viewH), fx.distortionDrive, clk); },
         "Grey = the wave that goes in, amber = what comes out. More DRIVE flattens it into a brick (louder, grittier).");
    float newDrive = fx.distortionDrive;
    char drBuf[8]; std::snprintf(drBuf, sizeof(drBuf), "%d%%", static_cast<int>(fx.distortionDrive * 100));
    KnobColumn("DRIVE", drBuf, [&] {
        newDrive = KnobAbsolute("dr", fx.distortionDrive, 0.0f, 1.0f, "MASTER DRIVE %.0f%%", kKnobSize, kFxDef.distortionDrive, 100.0f);
    });
    ImGui::EndGroup();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // ---- SIDECHAIN: lives in MIX LAB > SIDECHAIN (4 pumps); here only where it went and how it stands ----------------
    {
        ImGui::TextColored(vis::kHeadingV, "SIDECHAIN");
        int on = 0;
        for (const auto& pp : fx.pumps) if (pp.on) ++on;
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled(on ? "%d pump(s) on - edited in MIX LAB > SIDECHAIN" : "all pumps off - edited in MIX LAB > SIDECHAIN", on);
        ImGui::SameLine(0, 12);
        if (ImGui::Button("OPEN SIDECHAIN")) { MixLabPanel::requestSidechain = true; app.OpenTool(AppState::Tool::MixLab); }
        if (ImGui::IsItemHovered()) Hint("SIDECHAIN moved to MIX LAB: up to 4 pumps, any instrument or a steady beat turning any instruments down.");
    }

    // Single sync point at the end -- same "mutate the project copy, push
    // once to the live Mixer::fx copy" shape FxView.cpp's AdjustFxParam
    // call sites use, just done once per frame here instead of once per
    // field (every field above writes straight into `fx`, which IS
    // app.project.fx by reference).
    bool changed = (newFeedback != fx.delayFeedback) || (newTone != fx.delayTone) || (newPing != fx.delayPingPong) || (newDelayLevel != fx.delayLevel) ||
                   (newSize != fx.reverbSize) || (newRevLevel != fx.reverbLevel) || (newDamp != fx.reverbDamp) || (newPre != fx.reverbPreMs) ||
                   (newDrive != fx.distortionDrive);
    if (changed) app.PushSoundUndo();
    fx.delayFeedback = newFeedback;
    fx.delayTone = newTone;
    fx.delayPingPong = newPing;
    fx.delayLevel = newDelayLevel;
    fx.reverbSize = newSize;
    fx.reverbLevel = newRevLevel;
    fx.reverbDamp = newDamp;
    fx.reverbPreMs = newPre;
    fx.distortionDrive = newDrive;
    if (changed) {
        app.engine.GetMixer().fx = fx;
    }


    // =====================================================================
    // MASTER CHAIN: compressor + "finished track" polish
    // =====================================================================
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    {
        MasterChainSettings& m = fx.master;
        bool mcChanged = false;
        auto touch = [&] { if (!mcChanged) { app.PushSoundUndo(); mcChanged = true; } };
        // a knob that edits one float of the chain; `preset` (if given) goes to -1 = custom
        auto knob = [&](const char* id, const char* label, float MasterChainSettings::*f, float lo, float hi, const char* tip, const char* valFmt, int* preset, float vscale = 1.0f) {
            float& v = m.*f;
            char vb[24]; std::snprintf(vb, sizeof(vb), valFmt, v * vscale);
            float nv = v;
            KnobColumn(label, vb, [&] { nv = KnobAbsolute(id, v, lo, hi, tip, kKnobSize, kChainDef.*f, vscale); });
            if (nv != v) { touch(); v = nv; if (preset) *preset = -1; }
        };
        auto presetRow = [&](const char* idp, const char* const* names, int n, int cur, auto&& apply) {
            for (int i = 0; i < n; ++i) {
                if (i > 0) ImGui::SameLine(0, 4);
                char id[24]; std::snprintf(id, sizeof(id), "%s##%s%d", names[i], idp, i);
                if (ToggleButton(id, cur == i, ImVec2(56, 0), ToggleTab())) { touch(); apply(i); }
                if (ImGui::IsItemHovered() && std::strcmp(idp, "mp") == 0 && i < 4) {   // C5: what each master preset does (was a line on screen)
                    static const char* const kWhat[4] = {"CLEAN: polish, the mix stays as it is, a little glue and a safe ceiling.", "WARM: tape, softer highs, round low end.",
                                                         "LOUD: dense, more compression, louder.", "LO-FI: crunch, a darker, gritty master."};
                    Hint("%s", kWhat[i]);
                }
            }
        };

        // ---- header row: chain on/off + presets ----
        ImGui::TextColored(vis::kHeadingV, "MASTER CHAIN");
        ImGui::SameLine(0, 14);
        if (ToggleButton("CHAIN##mcon", m.chainOn, ImVec2(92, 0))) {
            touch(); m.chainOn = !m.chainOn;
            if (m.chainOn && m.chainPreset < 0 && !m.compOn && m.lowDb == 0 && m.highDb == 0 && m.saturation == 0) ApplyMasterPreset(m, 0);
        }
        if (ImGui::IsItemHovered()) Hint("High-pass, tone, saturation, stereo width and the output limiter.\nOff = no tone/width/saturation. The limiter and mono bass stay in OUTPUT.");
        ImGui::SameLine(0, 14);
        ImGui::TextDisabled("PRESET");
        ImGui::SameLine(0, 6);
        presetRow("mp", kMasterPresetNames, kNumMasterPresets, m.chainOn ? m.chainPreset : -1, [&](int i) { ApplyMasterPreset(m, i); });
        ImGui::Spacing();   // C5: what each preset does is said by its button in the info line

        // ---- compressor ----
        ImGui::BeginGroup();
        ImGui::TextColored(vis::kHeadingV, "COMPRESSOR");
        ImGui::SameLine(0, 10);
        if (ToggleButton("ON##compon", m.compOn, ImVec2(44, 0))) { touch(); m.compOn = !m.compOn; }
        ImGui::SameLine(0, 10);
        presetRow("cp", kCompPresetNames, kNumCompPresets, m.compPreset, [&](int i) { ApplyCompPreset(m, i); m.chainPreset = -1; });
        ImGui::SameLine(0, 12);
        {   // gain-reduction meter: fills from the left, 0..12 dB
            float gr = app.engine.GetMasterChain().GainReductionDb();
            ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = 150.0f, h = ImGui::GetFrameHeight() - 6.0f;
            p.y += 3.0f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), vis::kInset, 3.0f);
            float fill = std::clamp(gr / 12.0f, 0.0f, 1.0f) * w;
            if (m.compOn && fill > 0.5f) dl->AddRectFilled(p, ImVec2(p.x + fill, p.y + h), vis::kAccent, 3.0f);
            char gb[24]; std::snprintf(gb, sizeof(gb), m.compOn ? "GR -%.1f dB" : "GR off", gr);
            dl->AddText(ImVec2(p.x + 6.0f, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f), vis::kText, gb);
            ImGui::Dummy(ImVec2(w, ImGui::GetFrameHeight()));
        }
        view([&] { viz::DrawCompView(ImVec2(kViewW, viewH), m.compOn, m.compThreshDb, m.compRatio, app.engine.GetMasterChain().GainReductionDb()); },
             "Left = quiet, right = loud. The bend = THRESHOLD, the slope after it = RATIO. The dot = the music now; the red stroke = how much the compressor takes off now (GR).");
        knob("cth", "THRESHOLD", &MasterChainSettings::compThreshDb, -40.0f, 0.0f, "THRESHOLD %.0f dB", "%.0f dB", &m.compPreset);
        ImGui::SameLine(0, 14);
        knob("crt", "RATIO", &MasterChainSettings::compRatio, 1.0f, 10.0f, "RATIO %.1f : 1", "%.1f:1", &m.compPreset);
        ImGui::SameLine(0, 14);
        knob("cat", "ATTACK", &MasterChainSettings::compAttackMs, 1.0f, 100.0f, "ATTACK %.0f ms", "%.0f ms", &m.compPreset);
        ImGui::SameLine(0, 14);
        knob("crl", "RELEASE", &MasterChainSettings::compReleaseMs, 20.0f, 800.0f, "RELEASE %.0f ms", "%.0f ms", &m.compPreset);
        ImGui::SameLine(0, 14);
        knob("cmk", "MAKEUP", &MasterChainSettings::compMakeupDb, 0.0f, 12.0f, "MAKEUP +%.1f dB", "+%.1f dB", &m.compPreset);
        ImGui::SameLine(0, 14);
        knob("cmx", "MIX", &MasterChainSettings::compMix, 0.0f, 1.0f, "MIX %.0f%% (below 100%% = parallel compression)", "%.0f%%", &m.compPreset, 100.0f);
        ImGui::EndGroup();

        ImGui::Spacing();

        // ---- tone / polish ----
        ImGui::BeginGroup();
        ImGui::TextColored(vis::kHeadingV, "TONE / POLISH");
        if (!m.chainOn) { ImGui::SameLine(0, 10); ImGui::TextDisabled("(chain is off)"); }
        view([&] { viz::DrawToneView(ImVec2(kViewW, viewH), m.chainOn, m.hpfHz, m.lowDb, m.midDb, m.highDb, static_cast<float>(app.engine.SampleRate())); },
             "The tone of the master: HI-PASS, LOW, MID and HIGH as one curve (lows left, highs right). Flat and grey while CHAIN is off.");
        if (!m.chainOn) ImGui::BeginDisabled();
        knob("hpf", "HI-PASS", &MasterChainSettings::hpfHz, 20.0f, 400.0f, "HIGH-PASS %.0f Hz", "%.0f Hz", &m.chainPreset);
        ImGui::SameLine(0, 14);
        knob("lo", "LOW", &MasterChainSettings::lowDb, -9.0f, 9.0f, "LOW SHELF %+.1f dB", "%+.1f", &m.chainPreset);
        ImGui::SameLine(0, 14);
        knob("mi", "MID", &MasterChainSettings::midDb, -9.0f, 9.0f, "MID %+.1f dB", "%+.1f", &m.chainPreset);
        ImGui::SameLine(0, 14);
        knob("hi", "HIGH", &MasterChainSettings::highDb, -9.0f, 9.0f, "HIGH SHELF %+.1f dB", "%+.1f", &m.chainPreset);
        ImGui::SameLine(0, 14);
        knob("wd", "WIDTH", &MasterChainSettings::width, 0.0f, 2.0f, "STEREO WIDTH %.0f%% (100%% = as is, 0 = mono)", "%.0f%%", &m.chainPreset, 100.0f);
        ImGui::SameLine(0, 14);
        knob("sat", "SATURATE", &MasterChainSettings::saturation, 0.0f, 1.0f, "SATURATION %.0f%%", "%.0f%%", &m.chainPreset, 100.0f);
        if (!m.chainOn) ImGui::EndDisabled();
        ImGui::EndGroup();

        ImGui::Spacing();

        // ---- output: limiter + mono bass (always active, independent of the chain) ----
        ImGui::BeginGroup();
        ImGui::TextColored(vis::kHeadingV, "OUTPUT");
        ImGui::SameLine(0, 10);
        if (ToggleButton("LIMITER##limon", m.limiterOn, ImVec2(76, 0))) { touch(); m.limiterOn = !m.limiterOn; }
        if (ImGui::IsItemHovered()) Hint("Look-ahead true-peak limiter (1.5 ms). Always the last stage,\nso no peak can pass the ceiling, also between the samples.\nOff = only a hard clip at 0 dBFS.");
        ImGui::SameLine(0, 12);
        {   // limiter gain reduction, same style as the compressor meter
            const float lg = app.engine.GetLimiter().GainReductionDb();
            ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = 120.0f, h = ImGui::GetFrameHeight() - 6.0f;
            p.y += 3.0f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), vis::kInset, 3.0f);
            const float fill = std::clamp(lg / 6.0f, 0.0f, 1.0f) * w;
            if (m.limiterOn && fill > 0.5f) dl->AddRectFilled(p, ImVec2(p.x + fill, p.y + h), vis::kAccent, 3.0f);
            char gb[24]; std::snprintf(gb, sizeof(gb), m.limiterOn ? "LIM -%.1f dB" : "LIM off", lg);
            dl->AddText(ImVec2(p.x + 6.0f, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f), vis::kText, gb);
            ImGui::Dummy(ImVec2(w, ImGui::GetFrameHeight()));
        }
        view([&] { viz::DrawOutputView(app.engine, ImVec2(kViewW, viewH), m.ceilingDb, m.limiterOn, app.engine.GetLimiter().GainReductionDb()); },
             "The middle of the whole mix (left + right) as it leaves. Red dashes = CEILING; red wave = the limiter is pressing it down now.");
        knob("ceil", "CEILING", &MasterChainSettings::ceilingDb, -6.0f, 0.0f, "TRUE-PEAK CEILING %.1f dB", "%.1f dB", &m.chainPreset);
        ImGui::SameLine(0, 14);
        knob("mbass", "MONO BASS", &MasterChainSettings::monoBassHz, 0.0f, 250.0f, "MONO BELOW %.0f Hz (0 = off)", "%.0f Hz", nullptr);
        if (ImGui::IsItemHovered()) Hint("Everything below this frequency is summed to the centre (flat crossover).\nKeeps kick and bass solid on club systems and vinyl. 0 = off.");
        ImGui::SameLine(0, 14);
        knob("scs", "COMP SC HPF", &MasterChainSettings::compScHpfHz, 20.0f, 300.0f, "COMPRESSOR DETECTOR HIGH-PASS %.0f Hz", "%.0f Hz", &m.compPreset);
        if (ImGui::IsItemHovered()) Hint("The compressor ignores content below this frequency, so the kick and\nsub do not pump the whole mix. Only the detector is filtered.");
        ImGui::EndGroup();

        if (mcChanged) {
            m.compMix = std::clamp(m.compMix, 0.0f, 1.0f);
            app.engine.GetMixer().fx = fx;
        }
    }

    ImGui::PopID();
}

} // namespace t8::desktop
