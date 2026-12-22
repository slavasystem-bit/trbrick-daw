#include "FxPanel.h"
#include "CellFace.h"
#include "KnobWidgets.h"
#include "LiveWidgets.h"
#include "ParamCell.h"
#include "ValueField.h"
#include "MixLabPanel.h"
#include "Visual.h"
#include "imgui.h"
#include "InfoLine.h"
#include "SoundViz.h"
#include "app/LaunchkeyDaw.h"
#include "app/MidiMap.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace t8::desktop {

namespace {
// The knob jobs of the Launchkey that belong to one four of MASTER FX, in the order they stand.
constexpr int kDelaySlots[4] = {lk::kMoreDlyTime, lk::kMoreDlyFdbk, lk::kMoreDlyTone, lk::kMoreDlyLevel};
constexpr int kReverbSlots[4] = {lk::kMoreRevSize, lk::kMoreRevDamp, lk::kMoreRevPre, lk::kMoreRevLevel};
bool OnLaunchkey(const int (&jobs)[4]) {
    for (int s : midimap::G().dawSlots) for (int j : jobs) if (s == lk::kMoreSlot0 + j) return true;
    return false;
}
constexpr float kGap = 8.0f;
} // namespace

// The tab follows a turned knob (touch; on the Mac both halves are drawn and `page_` is not used).
void FxPanel::FollowKnobs() {
    midimap::State& mg = midimap::G();
    if (mg.wantFxSends) { page_ = 0; mg.wantFxSends = false; }   // the Launchkey's own DELAY / REVERB / DRIVE
    // A learned knob of MASTER FX that waits and was not drawn in the last frame stands on the other tab. Once per knob: one that is
    // on neither must not make the tabs flicker.
    const bool wasDrawn = drawnAt_ == mg.frame - 1;
    drawnAt_ = mg.frame;
    if (mg.pending.empty()) { flippedFor_.clear(); return; }
    if (!wasDrawn) return;
    for (const midimap::Pending& p : mg.pending) {
        const midimap::Binding* b = mg.map.BindingOf(p.key);
        if (b == nullptr || b->tool != static_cast<int>(AppState::Tool::MasterFx) || mg.Find(p.key) != nullptr || p.key == flippedFor_) continue;
        page_ = 1 - page_;
        flippedFor_ = p.key;
        return;
    }
}

// One card per block: its name (and switches) on top, its picture at the left, its knobs in fours at the right -- the same picture, fours
// and cells as the sound block (approved mockup mockups/one_look_controls, sem 2026-12-22). Two columns on the Mac: DELAY, REVERB, DRIVE
// and the master chain. On the touch screen the two columns are two tabs and a card is one row, so nothing scrolls.
void FxPanel::Draw(AppState& app) {
    SceneLock lock(app.sequencer.PatternMutex(), "FX");
    FxSettings& fx = app.project.fx;
    static const FxSettings kFxDef{};                 // C3: Option+click on a knob puts these back
    static const MasterChainSettings kChainDef{};
    MasterChainSettings& m = fx.master;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const viz::BeatClock clk = viz::MakeBeatClock(app.sequencer, app.project);

    ImGui::PushID("FxPanel");
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const bool narrow = room.x < 1150.0f;
    const bool lkDelay = OnLaunchkey(kDelaySlots), lkReverb = OnLaunchkey(kReverbSlots);
    FollowKnobs();
    const bool showFx = !narrow || page_ == 0, showChain = !narrow || page_ == 1;

    const float line = ImGui::GetTextLineHeight(), frameH = ImGui::GetFrameHeight() + (narrow ? 8.0f : 0.0f);
    const float topH = narrow ? 38.0f : 30.0f, colW = narrow ? room.x : (room.x - kGap) * 0.5f;
    const float cardH = std::clamp((room.y - topH - 2.0f * kGap - 2.0f) / 3.0f, narrow ? 96.0f : 128.0f, narrow ? 130.0f : 214.0f);
    const ImVec2 savedPad = ImGui::GetStyle().FramePadding;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(savedPad.x, savedPad.y + (narrow ? 4.0f : 0.0f)));   // finger-high buttons

    bool changed = false;
    auto touch = [&] { if (!changed) { app.PushSoundUndo(); changed = true; } };

    // ---- the card being drawn ----
    struct { ImVec2 a, b, knobs; float picW = 0.0f, fourW = 0.0f, fourH = 0.0f; bool head = false; } c;
    auto fourRect = [&](int f, ImVec2& a, ImVec2& b) {
        a = narrow ? ImVec2(c.knobs.x + f * (c.fourW + kGap), c.knobs.y) : ImVec2(c.knobs.x, c.knobs.y + f * (c.fourH + kGap));
        b = ImVec2(a.x + c.fourW, a.y + c.fourH);
    };
    // `row` 0..2 in its column; `head`: the card has switches in its title row
    auto card = [&](int col, int row, const char* name, bool head, int fours, ImU32 lit, auto&& picture, const char* hint) {
        c.a = ImVec2(at.x + (narrow ? 0.0f : col * (colW + kGap)), at.y + topH + row * (cardH + kGap));
        c.b = ImVec2(c.a.x + colW, c.a.y + cardH);
        c.head = head;
        dl->AddRect(c.a, c.b, vis::kLine, 6.0f);
        dl->AddText(ImVec2(c.a.x + 10.0f, c.a.y + 5.0f + (frameH - line) * 0.5f), vis::kText, name);
        const float under = c.a.y + frameH + 9.0f;
        c.picW = narrow ? 132.0f : std::clamp(colW * 0.25f, 130.0f, 190.0f);
        const ImVec2 pic(c.a.x + 8.0f, under);
        c.knobs = ImVec2(pic.x + c.picW + kGap, narrow && !head ? c.a.y + 8.0f : under);
        const float right = c.b.x - 8.0f, low = c.b.y - 8.0f;
        c.fourW = narrow ? (right - c.knobs.x - kGap) * 0.5f : right - c.knobs.x;
        c.fourH = narrow ? low - c.knobs.y : std::min(74.0f, (low - c.knobs.y - kGap) * 0.5f);
        ImGui::SetCursorScreenPos(pic);
        picture(ImVec2(c.picW, narrow ? low - pic.y : 2.0f * c.fourH + kGap));
        if (ImGui::IsItemHovered()) Hint("%s", hint);
        for (int f = 0; f < fours; ++f) { ImVec2 a, b; fourRect(f, a, b); DrawFourFrame(dl, a, b, f == 0 ? lit : 0); }
        ImGui::SetCursorScreenPos(ImVec2(c.a.x + (narrow ? c.knobs.x - c.a.x : 118.0f), c.a.y + 5.0f));   // the switches of the title row
    };
    // the cursor goes to place `i` (0..7) of the card; returns the size of the cell
    auto place = [&](int i) {
        ImVec2 a, b; fourRect(i / 4, a, b);
        const float cw = (c.fourW - 8.0f) / 4.0f;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 5.0f + (i % 4) * cw, a.y + 3.0f));
        return ImVec2(cw - 4.0f, c.fourH - 6.0f);
    };
    char vb[24];

    // ---- the row on top: which half (touch), the sidechain, the presets of the master chain ----
    if (narrow) {
        static const char* const kPages[2] = {"DELAY  REVERB  DRIVE", "MASTER CHAIN"};
        for (int i = 0; i < 2; ++i) {
            const bool on = page_ == i;
            ImGui::SetCursorScreenPos(ImVec2(at.x + i * 206.0f, at.y));
            ToggleColors tc = ToggleTab(); tc.on = tc.off; tc.textOn = tc.textOff = ImVec4();   // the tab look of the sound block
            if (ToggleButton((std::string(kPages[i]) + "##fxpage").c_str(), on, ImVec2(200.0f, frameH), tc)) page_ = i;
            if (ImGui::IsItemHovered()) Hint(i == 0 ? "The effects every instrument sends to: DELAY and REVERB, and the DRIVE of the whole mix." : "The whole mix on its way out: compressor, tone, limiter.");
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            dl->AddRect(a, b, on ? vis::kKnobMark[i] : vis::kLine, 4.0f, 0, on ? 2.0f : 1.0f);
            DrawKnobMark(dl, i, ImVec2(a.x + 14.0f, (a.y + b.y) * 0.5f), 5.0f, vis::kKnobMark[i]);
            dl->AddText(ImVec2(a.x + 25.0f, (a.y + b.y - line) * 0.5f), on ? vis::kText : vis::kTextDim, kPages[i]);
        }
    }
    if (showFx) {   // SIDECHAIN lives in MIX LAB > SIDECHAIN (4 pumps); here only how it stands
        int on = 0;
        for (const auto& pp : fx.pumps) if (pp.on) ++on;
        ImGui::SetCursorScreenPos(ImVec2(at.x + (narrow ? room.x - 330.0f : 10.0f), at.y));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(vis::kHeadingV, "SIDECHAIN");
        ImGui::SameLine(0, 10);
        if (on) ImGui::Text("%d pump%s on", on, on == 1 ? "" : "s"); else ImGui::TextDisabled("all pumps off");
        ImGui::SameLine(0, 12);
        if (ImGui::Button("OPEN SIDECHAIN", ImVec2(0, 0))) { MixLabPanel::requestSidechain = true; app.OpenTool(AppState::Tool::MixLab); }
        if (ImGui::IsItemHovered()) Hint("SIDECHAIN is in MIX LAB: up to 4 pumps, any instrument or a steady beat turning any instruments down.");
    }
    auto presetRow = [&](const char* idp, const char* const* names, int n, int cur, float bw, auto&& apply) {
        for (int i = 0; i < n; ++i) {
            if (i > 0) ImGui::SameLine(0, 4);
            char id[24]; std::snprintf(id, sizeof(id), "%s##%s%d", names[i], idp, i);
            if (ToggleButton(id, cur == i, ImVec2(bw, 0), ToggleTab())) { touch(); apply(i); }
            if (ImGui::IsItemHovered() && std::strcmp(idp, "mp") == 0 && i < 4) {   // C5: what each master preset does (was a line on screen)
                static const char* const kWhat[4] = {"CLEAN: polish, the mix stays as it is, a little glue and a safe ceiling.", "WARM: tape, softer highs, round low end.",
                                                     "LOUD: dense, more compression, louder.", "LO-FI: crunch, a darker, gritty master."};
                Hint("%s", kWhat[i]);
            }
        }
    };
    if (showChain) {
        ImGui::SetCursorScreenPos(ImVec2(at.x + (narrow ? 440.0f : colW + kGap + 10.0f), at.y));
        if (!narrow) { ImGui::AlignTextToFramePadding(); ImGui::TextColored(vis::kHeadingV, "MASTER CHAIN"); ImGui::SameLine(0, 14); }
        if (ToggleButton("CHAIN##mcon", m.chainOn, ImVec2(74, 0))) {
            touch(); m.chainOn = !m.chainOn;
            if (m.chainOn && m.chainPreset < 0 && !m.compOn && m.lowDb == 0 && m.highDb == 0 && m.saturation == 0) ApplyMasterPreset(m, 0);
        }
        if (ImGui::IsItemHovered()) Hint("High-pass, tone, saturation, stereo width and the output limiter.\nOff = no tone/width/saturation. The limiter and mono bass stay in OUTPUT.");
        ImGui::SameLine(0, 14);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("PRESET");
        ImGui::SameLine(0, 8);
        presetRow("mp", kMasterPresetNames, kNumMasterPresets, m.chainOn ? m.chainPreset : -1, narrow ? 70.0f : 60.0f, [&](int i) { ApplyMasterPreset(m, i); });
    }

    auto pct = [&](float v) { std::snprintf(vb, sizeof vb, "%d%%", static_cast<int>(v * 100.0f + 0.5f)); return vb; };
    auto set = [&](float& v, float nv) { if (nv != v) { touch(); v = nv; return true; } return false; };

    if (showFx) {
        // ---- DELAY --------------------------------------------------------
        card(0, 0, "DELAY", false, 2, lkDelay ? vis::kKnobMark[0] : 0,
             [&](ImVec2 s) { viz::DrawDelayView(s, fx.delayTimeSec, fx.delayFeedback, fx.delayTone, fx.delayPingPong, fx.delayLevel, clk); },
             "The echoes: grey = the note, amber = its repeats. TIME spaces them, FEEDBACK makes them last, LEVEL = how loud, TONE darkens the later ones. PING-PONG: left (top), right (bottom).");
        {   // a note length from a fixed list, so a choice and not a knob
            const ImVec2 s = place(0);
            const int now = std::clamp(fx.delayDivisionIndex, 0, kNumDelayDivisions - 1);
            ValueSpec sp; sp.lo = 0.0f; sp.hi = static_cast<float>(kNumDelayDivisions - 1); sp.step = 1.0f / 14.0f; sp.wheel = 1.0f; sp.integer = true;
            sp.def = static_cast<float>(kFxDef.delayDivisionIndex); sp.text = kDelayDivisions[now].label; sp.caption = "TIME"; sp.mark = 0; sp.height = s.y;
            float v = static_cast<float>(now);
            ValueField("fxtime", &v, sp, s.x);
            if (ImGui::IsItemHovered()) Hint("DELAY TIME as a note length: it follows the tempo.");
            const int n = std::clamp(static_cast<int>(std::lround(v)), 0, kNumDelayDivisions - 1);
            if (n != now) { touch(); fx.delayDivisionIndex = n; }
        }
        { const ImVec2 s = place(1); set(fx.delayFeedback, KnobAbsolute("fb", "FEEDBACK", pct(fx.delayFeedback), fx.delayFeedback, 0.0f, 0.9f, "DELAY FEEDBACK %.0f%%", s, kFxDef.delayFeedback, 100.0f, 1)); }
        { const ImVec2 s = place(2); set(fx.delayTone, KnobAbsolute("dtone", "TONE", pct(fx.delayTone), fx.delayTone, 0.0f, 1.0f, "DELAY TONE %.0f%%", s, kFxDef.delayTone, 100.0f, 2)); }
        { const ImVec2 s = place(3); set(fx.delayLevel, KnobAbsolute("dl", "LEVEL", pct(fx.delayLevel), fx.delayLevel, 0.0f, 1.0f, "DELAY LEVEL %.0f%%", s, kFxDef.delayLevel, 100.0f, 3)); }
        {
            const ImVec2 s = place(4), p = ImGui::GetCursorScreenPos();
            const float bh = std::min(s.y - line - 4.0f, line + 14.0f);
            ParamCellCenteredText(dl, p, ImVec2(p.x + s.x, p.y + line + 2.0f), "PING-PONG", vis::kTextDim, true);
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + line + 3.0f + (s.y - line - 3.0f - bh) * 0.5f));
            if (ToggleButton(fx.delayPingPong ? "ON##ping" : "OFF##ping", fx.delayPingPong, ImVec2(s.x, bh), ToggleTab())) { touch(); fx.delayPingPong = !fx.delayPingPong; }
            if (ImGui::IsItemHovered()) Hint("PING-PONG: the echoes jump between left and right.");
        }

        // ---- REVERB ---------------------------------------------------------
        card(0, 1, "REVERB", false, 1, lkReverb ? vis::kKnobMark[0] : 0,
             [&](ImVec2 s) { viz::DrawReverbView(s, fx.reverbSize, fx.reverbDamp, fx.reverbPreMs, fx.reverbLevel, clk); },
             "The tail after a hit: PRE = the gap before it, SIZE = how long it rings, DAMP = how soon the bright top (the highs) dies, LEVEL = how loud.");
        { const ImVec2 s = place(0); set(fx.reverbSize, KnobAbsolute("rs", "SIZE", pct(fx.reverbSize), fx.reverbSize, 0.0f, 0.97f, "REVERB SIZE %.0f%%", s, kFxDef.reverbSize, 100.0f, 0)); }
        { const ImVec2 s = place(1); set(fx.reverbDamp, KnobAbsolute("rd", "DAMP", pct(fx.reverbDamp), fx.reverbDamp, 0.0f, 1.0f, "REVERB DAMP %.0f%%", s, kFxDef.reverbDamp, 100.0f, 1)); }
        {
            const ImVec2 s = place(2);
            std::snprintf(vb, sizeof vb, "%d ms", static_cast<int>(fx.reverbPreMs + 0.5f));
            set(fx.reverbPreMs, KnobAbsolute("rpre", "PRE", vb, fx.reverbPreMs, 0.0f, 120.0f, "REVERB PRE-DELAY %.0f ms", s, kFxDef.reverbPreMs, 1.0f, 2));
        }
        { const ImVec2 s = place(3); set(fx.reverbLevel, KnobAbsolute("rl", "LEVEL", pct(fx.reverbLevel), fx.reverbLevel, 0.0f, 1.0f, "REVERB LEVEL %.0f%%", s, kFxDef.reverbLevel, 100.0f, 3)); }

        // ---- DRIVE ------------------------------------------------------------
        card(0, 2, "DRIVE", false, 1, 0, [&](ImVec2 s) { viz::DrawDriveView(s, fx.distortionDrive, clk); },
             "Grey = the wave that goes in, amber = what comes out. More DRIVE flattens it into a brick (louder, grittier).");
        { const ImVec2 s = place(0); set(fx.distortionDrive, KnobAbsolute("dr", "DRIVE", pct(fx.distortionDrive), fx.distortionDrive, 0.0f, 1.0f, "MASTER DRIVE %.0f%%", s, kFxDef.distortionDrive, 100.0f)); }
    }

    // =====================================================================
    // MASTER CHAIN: compressor + "finished track" polish
    // =====================================================================
    if (showChain) {
        const int row0 = 0, col = 1;
        // a knob that edits one float of the chain; `preset` (if given) goes to -1 = custom
        auto knob = [&](int i, const char* id, const char* label, float MasterChainSettings::*f, float lo, float hi, const char* tip, const char* valFmt, int* preset, float vscale = 1.0f, bool enabled = true) {
            const ImVec2 s = place(i);
            std::snprintf(vb, sizeof vb, valFmt, static_cast<double>(m.*f * vscale));
            if (set(m.*f, KnobAbsolute(id, label, vb, m.*f, lo, hi, tip, s, kChainDef.*f, vscale, -1, enabled)) && preset) *preset = -1;
        };
        auto meter = [&](float gr, float full, bool on, const char* name, float w) {   // gain reduction, fills from the left
            const float h = ImGui::GetFrameHeight() - 6.0f;
            ImVec2 p = ImGui::GetCursorScreenPos();
            p.y += 3.0f;
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), vis::kInset, 3.0f);
            const float fill = std::clamp(gr / full, 0.0f, 1.0f) * w;
            if (on && fill > 0.5f) dl->AddRectFilled(p, ImVec2(p.x + fill, p.y + h), vis::kAccent, 3.0f);
            char gb[24]; if (on) std::snprintf(gb, sizeof gb, "%s -%.1f dB", name, static_cast<double>(gr)); else std::snprintf(gb, sizeof gb, "%s off", name);
            dl->AddText(ImVec2(p.x + 6.0f, p.y + (h - line) * 0.5f), vis::kText, gb);
            ImGui::Dummy(ImVec2(w, ImGui::GetFrameHeight()));
        };

        // ---- compressor ----
        const float grNow = app.engine.GetMasterChain().GainReductionDb();
        card(col, row0, "COMPRESSOR", true, 2, 0, [&](ImVec2 s) { viz::DrawCompView(s, m.compOn, m.compThreshDb, m.compRatio, grNow); },
             "Left = quiet, right = loud. The bend = THRESHOLD, the slope after it = RATIO. The dot = the music now; the red stroke = how much the compressor takes off now (GR).");
        if (ToggleButton("ON##compon", m.compOn, ImVec2(46, 0))) { touch(); m.compOn = !m.compOn; }
        ImGui::SameLine(0, 10);
        presetRow("cp", kCompPresetNames, kNumCompPresets, m.compPreset, 60.0f, [&](int i) { ApplyCompPreset(m, i); m.chainPreset = -1; });
        ImGui::SameLine(0, 12);
        meter(grNow, 12.0f, m.compOn, "GR", 130.0f);
        knob(0, "cth", "THRESHOLD", &MasterChainSettings::compThreshDb, -40.0f, 0.0f, "THRESHOLD %.0f dB", "%.0f dB", &m.compPreset);
        knob(1, "crt", "RATIO", &MasterChainSettings::compRatio, 1.0f, 10.0f, "RATIO %.1f : 1", "%.1f:1", &m.compPreset);
        knob(2, "cat", "ATTACK", &MasterChainSettings::compAttackMs, 1.0f, 100.0f, "ATTACK %.0f ms", "%.0f ms", &m.compPreset);
        knob(3, "crl", "RELEASE", &MasterChainSettings::compReleaseMs, 20.0f, 800.0f, "RELEASE %.0f ms", "%.0f ms", &m.compPreset);
        knob(4, "cmk", "MAKEUP", &MasterChainSettings::compMakeupDb, 0.0f, 12.0f, "MAKEUP +%.1f dB", "+%.1f dB", &m.compPreset);
        knob(5, "cmx", "MIX", &MasterChainSettings::compMix, 0.0f, 1.0f, "MIX %.0f%% (below 100%% = parallel compression)", "%.0f%%", &m.compPreset, 100.0f);
        knob(6, "scs", "SC HPF", &MasterChainSettings::compScHpfHz, 20.0f, 300.0f, "COMPRESSOR DETECTOR HIGH-PASS %.0f Hz", "%.0f Hz", &m.compPreset);
        if (ImGui::IsItemHovered()) Hint("SC HPF: the compressor ignores content below this frequency, so the kick and\nsub do not pump the whole mix. Only the detector is filtered.");

        // ---- tone / polish ----
        const bool on = m.chainOn;
        card(col, row0 + 1, on ? "TONE / POLISH" : narrow ? "TONE (CHAIN off)" : "TONE / POLISH  (CHAIN is off)", false, 2, 0,
             [&](ImVec2 s) { viz::DrawToneView(s, on, m.hpfHz, m.lowDb, m.midDb, m.highDb, static_cast<float>(app.engine.SampleRate())); },
             "The tone of the master: HI-PASS, LOW, MID and HIGH as one curve (lows left, highs right). Flat and grey while CHAIN is off.");
        knob(0, "hpf", "HI-PASS", &MasterChainSettings::hpfHz, 20.0f, 400.0f, "HIGH-PASS %.0f Hz", "%.0f Hz", &m.chainPreset, 1.0f, on);
        knob(1, "lo", "LOW", &MasterChainSettings::lowDb, -9.0f, 9.0f, "LOW SHELF %+.1f dB", "%+.1f", &m.chainPreset, 1.0f, on);
        knob(2, "mi", "MID", &MasterChainSettings::midDb, -9.0f, 9.0f, "MID %+.1f dB", "%+.1f", &m.chainPreset, 1.0f, on);
        knob(3, "hi", "HIGH", &MasterChainSettings::highDb, -9.0f, 9.0f, "HIGH SHELF %+.1f dB", "%+.1f", &m.chainPreset, 1.0f, on);
        knob(4, "wd", "WIDTH", &MasterChainSettings::width, 0.0f, 2.0f, "STEREO WIDTH %.0f%% (100%% = as is, 0 = mono)", "%.0f%%", &m.chainPreset, 100.0f, on);
        knob(5, "sat", "SATURATE", &MasterChainSettings::saturation, 0.0f, 1.0f, "SATURATION %.0f%%", "%.0f%%", &m.chainPreset, 100.0f, on);

        // ---- output: limiter + mono bass (always active, independent of the chain) ----
        const float limNow = app.engine.GetLimiter().GainReductionDb();
        card(col, row0 + 2, "OUTPUT", true, 1, 0, [&](ImVec2 s) { viz::DrawOutputView(app.engine, s, m.ceilingDb, m.limiterOn, limNow); },
             "The middle of the whole mix (left + right) as it leaves. Red dashes = CEILING; red wave = the limiter is pressing it down now.");
        if (ToggleButton("LIMITER##limon", m.limiterOn, ImVec2(80, 0))) { touch(); m.limiterOn = !m.limiterOn; }
        if (ImGui::IsItemHovered()) Hint("Look-ahead true-peak limiter (1.5 ms). Always the last stage,\nso no peak can pass the ceiling, also between the samples.\nOff = only a hard clip at 0 dBFS.");
        ImGui::SameLine(0, 12);
        meter(limNow, 6.0f, m.limiterOn, "LIM", 130.0f);
        knob(0, "ceil", "CEILING", &MasterChainSettings::ceilingDb, -6.0f, 0.0f, "TRUE-PEAK CEILING %.1f dB", "%.1f dB", &m.chainPreset);
        knob(1, "mbass", "MONO BASS", &MasterChainSettings::monoBassHz, 0.0f, 250.0f, "MONO BELOW %.0f Hz (0 = off)", "%.0f Hz", nullptr);
        if (ImGui::IsItemHovered()) Hint("Everything below this frequency is summed to the centre (flat crossover).\nKeeps kick and bass solid on club systems and vinyl. 0 = off.");
    }

    // One sync point at the end: everything above writes into the project's copy, pushed once to the live Mixer::fx.
    if (changed) {
        m.compMix = std::clamp(m.compMix, 0.0f, 1.0f);
        app.engine.GetMixer().fx = fx;
    }
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(room.x, topH + 3.0f * cardH + 2.0f * kGap));
    ImGui::PopID();
}

} // namespace t8::desktop
