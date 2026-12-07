#pragma once
// Settings > MIDI Map... > SCREEN (approved mockup mockups/launchkey_screen_editor/, 2026-12-07): the Launchkey screen editor.
// Left: every screen the Launchkey shows (the screen at rest of each pad page, every knob slot). Middle: that screen as the
// device shows it (128 x 64 dots, live: the real instrument, scene and tempo). Right: what can be changed. While the window is
// open the chosen screen is on the device as well (app/LaunchkeyScreens.h, Preview). Rules and the file: LaunchkeyScreens.h.
#include "imgui.h"
#include "Visual.h"
#include "ValueField.h"
#include "LiveWidgets.h"
#include "InfoLine.h"
#include "app/AppState.h"
#include "app/LaunchkeyDaw.h"
#include "app/LaunchkeyScreens.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace t8::desktop {

struct ScreenEditorUi {
    int sel = 0;                  // 0-2 = the screen at rest of a pad page, 3.. = knob slot sel - 3
    char line[3][72] = {};        // the three line boxes
    int cursor[3] = {0, 0, 0};    // where each box's text cursor is (INSERT puts the word there)
    int lastLine = 0;             // the box that was typed in last
    char name[16] = {};
    bool resetArmed = false;
    int shownSel = -1;            // the boxes hold this screen's text (another screen = fill them again)
};

namespace screen_editor_detail {

inline int CursorCallback(ImGuiInputTextCallbackData* d) { *static_cast<int*>(d->UserData) = d->CursorPos; return 0; }

// The device's 128 x 64 dots, `scale` screen pixels each.
inline void DrawDots(ImDrawList* dl, ImVec2 o, const lk::Bitmap& bm, float scale) {
    const ImVec2 a(o.x - 8, o.y - 8), b(o.x + lk::kScreenW * scale + 8, o.y + lk::kScreenH * scale + 8);
    dl->AddRectFilled(a, b, vis::kOledBg, 6.0f);
    dl->AddRect(a, b, vis::kOledFrame, 6.0f, 0, 2.0f);
    for (int y = 0; y < lk::kScreenH; ++y)
        for (int x = 0; x < lk::kScreenW; ++x)
            if (bm.Get(x, y))
                dl->AddRectFilled(ImVec2(o.x + x * scale, o.y + y * scale), ImVec2(o.x + (x + 1) * scale - 0.5f, o.y + (y + 1) * scale - 0.5f), vis::kOledDot);
}

// Three text lines on the dots, about where the device's own three-line screen puts them (its font is its own, a bit bigger).
inline void TextScreen(lk::Bitmap& bm, const std::array<std::string, 3>& lines) {
    bm.Clear();
    for (int i = 0; i < 3; ++i) lk::DrawText(bm, 2, 6 + i * 21, lines[static_cast<size_t>(i)].substr(0, 21));
}

inline bool IsDrumLike(int track) {
    const lk::KnobOwner o = lk::OwnerOf(track);
    return o == lk::KnobOwner::Drum || o == lk::KnobOwner::Sampler;
}

} // namespace screen_editor_detail

inline void DrawScreenEditor(AppState& app, ScreenEditorUi& ui) {
    namespace sd = screen_editor_detail;
    lkscreens::State& g = lkscreens::G();
    const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
    const bool drumLike = sd::IsDrumLike(track);
    ui.sel = std::clamp(ui.sel, 0, lkscreens::kRestPages + lkscreens::kSlots - 1);
    const bool knob = ui.sel >= lkscreens::kRestPages;
    const int index = knob ? ui.sel - lkscreens::kRestPages : ui.sel;
    g.preview.on = true; g.preview.knob = knob; g.preview.index = index;   // the same screen on the Launchkey while this is open

    // everything read from the project under the scene lock: the knob names, the words, the picture
    std::array<std::string, lkscreens::kSlots> names;
    lk::Bitmap bm;
    std::string trackName;
    {
        SceneLock lock(app.sequencer.PatternMutex(), "SCREEN EDITOR");
        trackName = lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)]));
        for (int s = 0; s < lkscreens::kSlots; ++s) names[static_cast<size_t>(s)] = lk::ReadKnob(app, track, s).name;
        if (knob) {
            if (!lk::KnobPicture(app, track, index, bm)) {
                const lk::Knob kn = lk::ReadKnob(app, track, index);
                sd::TextScreen(bm, {lkscreens::NameFor(g, index, drumLike, kn.name), lkscreens::ScreenText(kn.text, 16), ""});
            }
        } else {
            const lkscreens::RestScreen& r = g.screens.rest[static_cast<size_t>(index)];
            const std::array<std::string, 3> tpl = r.Changed() ? r.lines : lkscreens::StandardRest(index);
            const lkscreens::Tokens t = LaunchkeyDaw::Tokens(app);
            std::array<std::string, 3> out;
            for (size_t i = 0; i < 3; ++i) out[i] = lkscreens::Expand(tpl[i], t, r.Changed() ? lkscreens::kLineMax : 20);
            sd::TextScreen(bm, out);
        }
    }

    // ---- left: the list of screens ----
    const float listW = 200.0f, listH = 372.0f;
    ImGui::BeginChild("##lkscreens", ImVec2(listW, listH), ImGuiChildFlags_Borders);
    auto header = [](const char* t) { ImGui::Spacing(); ImGui::TextDisabled("%s", t); };
    auto item = [&](int id, const std::string& label, bool changed) {
        ImGui::PushID(id);
        const std::string full = label + (changed ? "  *" : "");
        if (ImGui::Selectable(full.c_str(), ui.sel == id)) { ui.sel = id; ui.resetArmed = false; }
        if (changed && ImGui::IsItemHovered()) Hint("* = changed by you");
        ImGui::PopID();
    };
    header("AT REST (nothing turns)");
    static const char* kRest[lkscreens::kRestPages] = {"Instruments pads", "LIVE pads", "Scenes + chords pads"};
    for (int p = 0; p < lkscreens::kRestPages; ++p) item(p, kRest[p], g.screens.rest[static_cast<size_t>(p)].Changed());
    auto slotItems = [&](const char* title, int from, int to) {
        header(title);
        for (int s = from; s < to; ++s) {
            char b[48];
            std::snprintf(b, sizeof b, "%d %s", s >= lk::kLfoSlot0 ? s - lk::kLfoSlot0 + 3 : s % 8 + 1, names[static_cast<size_t>(s)].c_str());
            item(lkscreens::kRestPages + s, b, g.screens.knobs[static_cast<size_t>(s)].Changed());
        }
    };
    slotItems("KNOBS 1", 0, 8);
    slotItems("KNOBS 2", 8, 16);
    slotItems("EQ (FUNC)", lk::kEqSlot0, lk::kLfoSlot0);
    slotItems("SHIFT + KNOB", lk::kLfoSlot0, lkscreens::kSlots);
    ImGui::EndChild();

    // ---- middle: the screen ----
    ImGui::SameLine(0, 14);
    const float scale = 2.5f;
    ImGui::BeginGroup();
    ImGui::TextDisabled("On the Launchkey now (%s):", trackName.c_str());
    ImGui::Dummy(ImVec2(0, 6));
    const ImVec2 o = ImGui::GetCursorScreenPos();
    sd::DrawDots(ImGui::GetWindowDrawList(), ImVec2(o.x + 8, o.y + 8), bm, scale);
    ImGui::Dummy(ImVec2(lk::kScreenW * scale + 16, lk::kScreenH * scale + 16));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + lk::kScreenW * scale + 16);
    ImGui::TextDisabled("%s", knob ? "A knob's picture stays still; its value changes on the top line while you turn it."
                                   : "Three lines, up to 16 letters each (the Launchkey's text screen draws them in its own font).");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    // ---- right: what can be changed ----
    ImGui::SameLine(0, 14);
    ImGui::BeginGroup();
    const float rightW = 270.0f;
    if (ui.shownSel != ui.sel) {   // another screen: its text in the boxes
        ui.shownSel = ui.sel;
        if (knob) {
            std::snprintf(ui.name, sizeof ui.name, "%s", g.screens.knobs[static_cast<size_t>(index)].name.c_str());
        } else {
            const lkscreens::RestScreen& r = g.screens.rest[static_cast<size_t>(index)];
            const std::array<std::string, 3> tpl = r.Changed() ? r.lines : lkscreens::StandardRest(index);
            for (int i = 0; i < 3; ++i) { std::snprintf(ui.line[i], sizeof ui.line[i], "%s", tpl[static_cast<size_t>(i)].c_str()); ui.cursor[i] = static_cast<int>(tpl[static_cast<size_t>(i)].size()); }
        }
    }
    auto changed = [&]() { g.dirty = true; ++g.version; ui.resetArmed = false; };
    if (!knob) {
        lkscreens::RestScreen& r = g.screens.rest[static_cast<size_t>(index)];
        bool edited = false;
        for (int i = 0; i < 3; ++i) {
            ImGui::PushID(i);
            ImGui::TextDisabled("LINE %d", i + 1);
            ImGui::SetNextItemWidth(rightW);
            if (ImGui::InputText("##line", ui.line[i], sizeof ui.line[i], ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CallbackAlways,
                                 sd::CursorCallback, &ui.cursor[i])) edited = true;
            if (ImGui::IsItemActive()) ui.lastLine = i;
            if (ImGui::IsItemHovered()) Hint("Plain words are fine (\"SEM LIVE\"). A word in { } is filled in by the program, e.g. {BPM}.");
            ImGui::PopID();
        }
        ImGui::TextDisabled("INSERT (goes where the cursor was)");
        const auto& words = lkscreens::TokenNames();
        float x = 0.0f;
        for (size_t w = 0; w < words.size(); ++w) {
            const float bw = ImGui::CalcTextSize(words[w].c_str()).x + 14.0f;
            if (w > 0 && x + bw <= rightW) ImGui::SameLine(0, 4); else x = 0.0f;
            x += bw + 4.0f;
            ImGui::PushID(static_cast<int>(w));
            if (MiniButton(words[w].c_str(), bw)) {
                const int L = std::clamp(ui.lastLine, 0, 2);
                std::string s = ui.line[L];
                const size_t at = static_cast<size_t>(std::clamp(ui.cursor[L], 0, static_cast<int>(s.size())));
                const std::string tok = "{" + words[w] + "}";
                s.insert(at, tok);
                std::snprintf(ui.line[L], sizeof ui.line[L], "%s", s.c_str());
                ui.cursor[L] = static_cast<int>(std::min(s.size(), at + tok.size()));
                edited = true;
            }
            ImGui::PopID();
        }
        if (edited) {
            for (int i = 0; i < 3; ++i) r.lines[static_cast<size_t>(i)] = lkscreens::ScreenText(ui.line[i], 64);
            if (r.lines == lkscreens::StandardRest(index)) r = lkscreens::RestScreen{};   // typed back to the program's own = not changed
            changed();
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
        ImGui::TextDisabled("Latin letters, digits and signs only: the screen has no Cyrillic. The screen at rest stays until a knob or a note covers it.");
        ImGui::PopTextWrapPos();
    } else {
        lkscreens::KnobScreen& k = g.screens.knobs[static_cast<size_t>(index)];
        ImGui::TextDisabled("NAME ON THE SCREEN");
        ImGui::SetNextItemWidth(rightW);
        if (ImGui::InputTextWithHint("##name", names[static_cast<size_t>(index)].c_str(), ui.name, lkscreens::kNameMax + 1, ImGuiInputTextFlags_CharsUppercase)) {
            k.name = lkscreens::ScreenText(ui.name, lkscreens::kNameMax);
            if (k.name == names[static_cast<size_t>(index)]) k.name.clear();
            changed();
        }
        if (ImGui::IsItemHovered()) Hint("Empty = the program's own name (%s). Up to %d letters.", names[static_cast<size_t>(index)].c_str(), lkscreens::kNameMax);
        ImGui::TextDisabled("PICTURE");
        static const char* kPic[4] = {"AUTO", "TEXT ONLY", "BIG NUMBER", "BAR"};
        int pic = static_cast<int>(k.pic);
        if (Segmented("##pic1", &pic, kPic, 2, 134.0f)) { k.pic = static_cast<lkscreens::Pic>(pic); changed(); }
        int pic2 = pic - 2;
        if (Segmented("##pic2", &pic2, kPic + 2, 2, 134.0f)) { k.pic = static_cast<lkscreens::Pic>(pic2 + 2); changed(); }
        if (ImGui::IsItemHovered()) Hint("AUTO = what the program draws (filter curve, ADSR, EQ, bar). TEXT ONLY = no picture, the name and the value.");
        ImGui::TextDisabled("SHOW IT");
        static const float kHold[4] = {0.0f, 1.5f, 3.0f, 5.0f};
        static const char* kHoldName[4] = {"ALWAYS", "1.5 s", "3 s", "5 s"};
        int hold = 0;
        for (int i = 1; i < 4; ++i) if (std::abs(k.hold - kHold[i]) < 0.05f) hold = i;
        if (Segmented("##hold", &hold, kHoldName, 4, 66.0f)) { k.hold = kHold[hold]; changed(); }
        if (ImGui::IsItemHovered()) Hint("ALWAYS = the picture stays after the knob until something else (another knob group, instrument or pad page).\n1.5 / 3 / 5 s = it shows for a moment, then the screen at rest comes back.");
        ImGui::TextDisabled("WHICH INSTRUMENTS");
        static const char* kGroup[3] = {"ALL", "SYNTHS", "DRUMS+SMP"};
        int grp = static_cast<int>(k.group);
        if (Segmented("##grp", &grp, kGroup, 3, 88.0f)) { k.group = static_cast<lkscreens::Group>(grp); changed(); }
        if (ImGui::IsItemHovered()) Hint("Which instruments use this screen. SYNTHS = the synths and CHORD; DRUMS+SMP = the six drums and the SAMPLER. The others keep the program's own.");
        if (!k.For(drumLike)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
            ImGui::TextColored(vis::kOnV, "%s is not in %s: it shows the program's own screen.", trackName.c_str(), lkscreens::GroupName(k.group));
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndGroup();
}

} // namespace t8::desktop
