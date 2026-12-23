#pragma once
// v44.48: the instrument switches of the LIVE panel and of WHO PLAYS on TRACK, drawn from one place.
//   bar   = mute (click, or drag over several)       S under the bar = solo       group buttons on the right: ALL DRUMS, DRUMS, HATS,
//   DROP, MUTE ALL, ALL ON.
// Everything reads and writes through AppState::Sw*(brick, ...): brick >= 0 is the mask of that brick of the track, -1 is the flags of
// the edited scene (the LIVE jam). The sequencer's M and S buttons use the same stores, so none of these places can disagree.
#include "app/AppState.h"
#include "BrickGlyphs.h"
#include "InfoLine.h"
#include "LiveWidgets.h"
#include "TrackStyle.h"
#include "Visual.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace t8::desktop::instrument_switches {

constexpr float kBarW = 16.0f, kBarGap = 2.0f, kSoloH = 13.0f;   // v44.50: 11 bars in the width the ten had; CHORD 2: 12 bars in that width

inline float StripWidth() { return kNumTracks * (kBarW + kBarGap) - kBarGap; }

// The S button under a bar (or, larger, under a pad of the touch layout). `dim`: the instrument has nothing to play. Returns true when it was clicked.
inline bool SoloCell(const char* id, ImVec2 p0, bool on, bool dim, ImVec2 size = ImVec2(kBarW, kSoloH)) {
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    const ImU32 fill = on ? vis::kAccent : (hov ? IM_COL32(52, 56, 70, 255) : IM_COL32(38, 42, 53, 255));
    dl->AddRectFilled(p0, p1, fill, 3.0f);
    if (!on) dl->AddRect(p0, p1, IM_COL32(52, 57, 72, 255), 3.0f);
    const ImU32 tc = on ? IM_COL32(26, 28, 36, 255) : (dim ? IM_COL32(90, 94, 110, 255) : vis::kTextDim);
    const ImVec2 ts = ImGui::CalcTextSize("S");
    dl->AddText(ImVec2(p0.x + (size.x - ts.x) * 0.5f, p0.y + (size.y - ts.y) * 0.5f), tc, "S");
    return clicked;
}

// v44.54: a switch waiting for the next bar line (NEXT BAR) pulses with the same white outline as a pending STUTTER.
inline void PendingOutline(ImVec2 p0, ImVec2 p1, float rounding = 3.0f) {
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 10.0f);
    ImGui::GetWindowDrawList()->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(255, 255, 255, static_cast<int>(90 + 140 * pulse)), rounding, 0, 2.0f);
}

// A dashed outline (an instrument that is off because another one is soloed).
inline void DashedRect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 c) {
    for (float y = p0.y; y < p1.y; y += 6.0f) { dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x, std::min(y + 3.0f, p1.y)), c); dl->AddLine(ImVec2(p1.x, y), ImVec2(p1.x, std::min(y + 3.0f, p1.y)), c); }
    for (float x = p0.x; x < p1.x; x += 6.0f) { dl->AddLine(ImVec2(x, p0.y), ImVec2(std::min(x + 3.0f, p1.x), p0.y), c); dl->AddLine(ImVec2(x, p1.y), ImVec2(std::min(x + 3.0f, p1.x), p1.y), c); }
}

// One instrument bar. State: not `has` = an empty slot (outline), `silenced` = off because another instrument is soloed (dim, dashed),
// `muted` = off by hand (dim), otherwise lit in the colour of the instrument.
// `name`: a finger-size pad (touch layout) carries the name in its middle instead of the pictogram.
inline void DrawBar(ImDrawList* dl, int t, ImVec2 p0, ImVec2 p1, bool has, bool muted, bool silenced, const char* name = nullptr) {
    const ImU32 tc = TrackColor(t);
    auto face = [&](ImU32 ink) {
        if (name == nullptr) { DrawInstrumentGlyph(dl, t, ImVec2((p0.x + p1.x) * 0.5f, p0.y + 11.0f), 14.0f, ink); return; }
        const float fs = 15.0f;
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, name);
        dl->AddText(ImGui::GetFont(), fs, ImVec2(std::max(p0.x + 2.0f, (p0.x + p1.x - ts.x) * 0.5f), (p0.y + p1.y - ts.y) * 0.5f), ink, name);
    };
    if (!has) {
        dl->AddRect(p0, p1, IM_COL32(60, 64, 82, 255), 3.0f);
        face(name ? vis::kTextDim : IM_COL32(80, 84, 100, 255));
        return;
    }
    if (silenced || muted) {
        dl->AddRectFilled(p0, p1, ColorAlpha(tc, silenced ? 26 : 38), 3.0f);
        if (silenced) DashedRect(dl, p0, p1, ColorAlpha(tc, 110));   // switched off by a solo, not by hand
        else dl->AddRect(p0, p1, ColorAlpha(tc, 100), 3.0f);
        face(ColorAlpha(tc, 170));
        return;
    }
    dl->AddRectFilled(p0, p1, ColorAlpha(tc, 235), 3.0f);
    face(IM_COL32(18, 20, 26, 235));
}

inline const char* StateWord(bool has, bool muted, bool silenced, bool solo) {
    if (!has) return "nothing to play here";
    if (solo) return "SOLO";
    if (silenced) return "off (another instrument is soloed)";
    return muted ? "OFF" : "ON";
}

// The six group buttons; `at(i)` = the place of button i.
template <class At>
inline void DrawGroupsAt(AppState& app, int brick, At&& at, float bw, float bh, float fontSize = 11.0f) {
    struct G { const char* label; uint16_t bits; const char* tip; };
    static const G kGroups[6] = {
        {"ALL DRUMS", kMuteDrums, "ALL DRUMS: kick, snare, clap, both hats and perc off or on together."},
        {"DRUMS", static_cast<uint16_t>((1u << 1) | (1u << 2) | (1u << 5)), "DRUMS: snare + clap + perc off or on together (the kick and the hats keep going)."},
        {"HATS", static_cast<uint16_t>((1u << 3) | (1u << 4)), "HATS: closed + open hat off or on together."},
        {"DROP", 0, "DROP: everything off except kick and bass. Press again to bring the others back as they were."},
        {"MUTE ALL", kMuteAllTracks, "MUTE ALL: every instrument off. Press again to bring them all back."},
        {"DROP+CHD", 0, "DROP+CHD (drop + chords): everything off except kick, bass and chords. Press again to bring the others back as they were.\n(Every mute and solo off in one press: the M and S buttons, or press MUTE ALL twice.)"},
    };
    ImGui::PushFont(nullptr, fontSize);   // the longest word, ALL DRUMS, has to fit in the button
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3.0f, 2.0f));
    for (int i = 0; i < 6; ++i) {
        ImGui::SetCursorScreenPos(at(i));
        ImGui::PushID(i);
        const G& g = kGroups[i];
        bool hit = false;
        if (i == 3) hit = ToggleButton(g.label, app.SwDropOn(brick), ImVec2(bw, bh));
        else if (i == 5) hit = ToggleButton(g.label, app.SwKeepOn(brick, app.kKeepKickBassChord), ImVec2(bw, bh));   // C5: a short name, same size
        else hit = ToggleButton(g.label, app.SwGroupMuted(brick, g.bits), ImVec2(bw, bh), ToggleRed());
        using QS = AppState::QueuedSwitch;
        const QS::Kind qk = i == 3 ? QS::Drop : (i == 5 ? QS::Keep : QS::Group);
        const uint16_t qa = i == 5 ? app.kKeepKickBassChord : (i == 3 ? static_cast<uint16_t>(0) : g.bits);
        if (brick < 0 && app.SwQueued(qk, qa)) PendingOutline(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), 4.0f);   // v44.54: waiting for the next bar
        if (hit) {
            if (brick < 0) app.LiveSwitch(qk, qa);   // v44.54: NEXT BAR may queue it; WHO PLAYS (brick >= 0) is always immediate
            else if (i == 3) app.SwToggleDrop(brick);
            else if (i == 5) app.SwToggleKeep(brick, app.kKeepKickBassChord);
            else app.SwToggleGroup(brick, g.bits);
        }
        if (ImGui::IsItemHovered()) Hint("%s", g.tip);
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::PopFont();
}
// In two columns of three, top left at `origin`. Returns the size they take.
inline ImVec2 DrawGroups(AppState& app, int brick, ImVec2 origin, float bw, float bh, float gap, float fontSize = 11.0f) {
    DrawGroupsAt(app, brick, [&](int i) { return ImVec2(origin.x + (i % 2) * (bw + gap), origin.y + (i / 2) * (bh + gap)); }, bw, bh, fontSize);
    return ImVec2(2 * bw + gap, 3 * bh + 2 * gap);
}

// The label of a LIVE group with no name of its own: its instruments, "KICK+BASS"; more than two: "KICK+BASS+2".
inline std::string LiveGroupAutoName(uint16_t bits) {
    std::string out; int n = 0, extra = 0;
    for (int t : kTrackOrder) {
        if (!(bits & (1u << t))) continue;
        if (n < 2) { if (n) out += "+"; out += TrackNameShort(t); } else ++extra;
        ++n;
    }
    if (extra) out += "+" + std::to_string(extra);
    return out;
}
inline std::string LiveGroupLabel(const Project::LiveGroup& g) { return g.name.find_first_not_of(' ') == std::string::npos ? LiveGroupAutoName(g.bits) : g.name; }

// How many buttons DrawLiveGroupsAt shows: the set ones and, while a slot is free, "+ GROUP".
inline int LiveGroupsShown(const Project& p) {
    int n = 0;
    for (const Project::LiveGroup& g : p.liveGroups) if (g.bits != 0) ++n;
    return std::min(n + 1, static_cast<int>(Project::kNumLiveGroups));
}

// The performer's own mute buttons of LIVE: Project::kNumLiveGroups next to the six group buttons. A set button mutes /
// brings back its instruments in one press (through LiveSwitch, so NEXT BAR waits for the bar line like the other groups); right-click
// changes it. The first free slot is "+ GROUP", which opens the same little editor. `at(slot, shown)` = the place of a button: its slot,
// and how many buttons were drawn before it.
template <class At>
inline void DrawLiveGroupsAt(AppState& app, At&& at, float bw, float bh, float fontSize = 11.0f) {
    static int editing = -1;   // the slot the editor is open for
    using QS = AppState::QueuedSwitch;
    ImGui::PushFont(nullptr, fontSize);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3.0f, 2.0f));
    bool shownAdd = false;
    int shown = 0;
    const ImGuiID popupId = ImGui::GetID("##liveGroupEdit");   // opened from inside the PushID of a slot, begun outside it
    for (int i = 0; i < Project::kNumLiveGroups; ++i) {
        const Project::LiveGroup& g = app.project.liveGroups[static_cast<size_t>(i)];
        if (g.bits == 0 && shownAdd) continue;
        ImGui::SetCursorScreenPos(at(i, shown++));
        ImGui::PushID(100 + i);
        if (g.bits != 0) {
            const std::string label = LiveGroupLabel(g) + "##lg";
            const bool hit = ToggleButton(label.c_str(), app.SwGroupMuted(-1, g.bits), ImVec2(bw, bh), ToggleRed());
            if (app.SwQueued(QS::Group, g.bits)) PendingOutline(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), 4.0f);
            if (hit) app.LiveSwitch(QS::Group, g.bits);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { editing = i; ImGui::OpenPopup(popupId); }
            if (ImGui::IsItemHovered()) {
                std::string who;
                for (int t : kTrackOrder) if (g.bits & (1u << t)) { if (!who.empty()) who += ", "; who += TrackNameShort(t); }
                Hint("%s: %s off or on together.  Right-click = change or delete this button.", LiveGroupLabel(g).c_str(), who.c_str());
            }
        } else {
            shownAdd = true;
            ImGui::PushStyleColor(ImGuiCol_Text, vis::kTextDim);
            if (ImGui::Button("+ GROUP##lgAdd", ImVec2(bw, bh))) { editing = i; ImGui::OpenPopup(popupId); }
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) Hint("MY GROUP: your own mute button. Pick the instruments it mutes (or take the ones muted now); one press then mutes them all.");
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::PopFont();

    // The editor: which instruments, or the ones muted now; the name (empty = made from the instruments); DONE / DELETE. Every change is
    // stored at once, so closing it any way keeps what is shown.
    if (ImGui::BeginPopup("##liveGroupEdit")) {
        if (editing < 0 || editing >= Project::kNumLiveGroups) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        const Project::LiveGroup cur = app.project.liveGroups[static_cast<size_t>(editing)];
        uint16_t bits = cur.bits;
        ImGui::TextDisabled("WHAT THIS BUTTON MUTES:");
        const ImVec2 o = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        constexpr float h = 30.0f;
        for (int t = 0; t < kNumTracks; ++t) {
            const ImVec2 p0(o.x + TrackDisplayPos(t) * (kBarW + kBarGap), o.y), p1(p0.x + kBarW, p0.y + h);
            const bool on = (bits & (1u << t)) != 0;
            ImGui::PushID(t);
            ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##lgBar", ImVec2(kBarW, h))) bits = static_cast<uint16_t>(bits ^ (1u << t));
            const bool hov = ImGui::IsItemHovered();
            DrawBar(dl, t, p0, p1, true, !on, false);
            if (on) dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(255, 255, 255, 230), 3.0f, 0, 2.0f);
            else if (hov) dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), vis::kLineHi, 3.0f);
            if (hov) Hint("%s: %s.  Click = in / out of this button.", TrackNameShort(t), on ? "this button mutes it" : "not in this button");
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h + 6.0f));
        if (ImGui::Button("TAKE WHAT IS MUTED NOW")) {
            const uint16_t now = app.SwMask(-1);
            if (now) bits = now; else app.SetStatus("NOTHING IS MUTED NOW: MUTE THE INSTRUMENTS ON THE PANEL FIRST, OR CLICK THEM ABOVE");
        }
        if (ImGui::IsItemHovered()) Hint("The instruments muted on the LIVE panel right now become this button.");
        char buf[Project::kLiveGroupNameMax + 1] = {};
        std::snprintf(buf, sizeof(buf), "%s", cur.name.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("NAME");
        ImGui::SameLine(0, 6);
        ImGui::SetNextItemWidth(150.0f);
        const std::string autoName = LiveGroupAutoName(bits);
        std::string name = cur.name;
        if (ImGui::InputTextWithHint("##lgName", autoName.empty() ? "pick instruments" : autoName.c_str(), buf, sizeof(buf), ImGuiInputTextFlags_CharsUppercase)) name = buf;
        if (ImGui::IsItemHovered()) Hint("The word on the button. Empty = made from its instruments (%s).", autoName.empty() ? "none yet" : autoName.c_str());
        if (bits != cur.bits || name != cur.name) app.SetLiveGroup(editing, bits, name);
        if (ToggleButton("DONE##lg", true, ImVec2(70, 0))) ImGui::CloseCurrentPopup();
        ImGui::SameLine(0, 6);
        if (ImGui::Button("DELETE##lg", ImVec2(70, 0))) { app.SetLiveGroup(editing, 0, std::string()); app.SetStatus("MY GROUP BUTTON DELETED"); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}

} // namespace t8::desktop::instrument_switches
