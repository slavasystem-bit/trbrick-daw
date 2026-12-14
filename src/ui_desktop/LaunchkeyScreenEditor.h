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
#include <vector>

namespace t8::desktop {

struct ScreenEditorUi {
    int sel = 3;                  // 3.. = knob slot sel - 3 (0-2, the pad pages' screens at rest, are pictures of their own now:
                                  // not edited here)
    char line[3][72] = {};        // the three line boxes
    int cursor[3] = {0, 0, 0};    // where each box's text cursor is (INSERT puts the word there)
    int lastLine = 0;             // the box that was typed in last
    char name[16] = {};
    bool resetArmed = false;
    int shownSel = -1;            // the boxes hold this screen's text (another screen = fill them again)
    // MY DRAWING
    int tool = 0;                 // PENCIL, ERASER, LINE, BOX, FILL
    std::vector<lk::Bitmap> undo; // the drawing before each stroke (UNDO)
    int undoSlot = -1;            // the slot the undo steps belong to
    bool drag = false;
    int x0 = 0, y0 = 0, lastX = 0, lastY = 0;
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

// Flood fill from (x, y): the connected dots of the same colour become `on`.
inline void FloodFill(lk::Bitmap& b, int x, int y, bool on) {
    if (b.Get(x, y) == on || x < 0 || y < 0 || x >= lk::kScreenW || y >= lk::kScreenH) return;
    std::vector<std::pair<int, int>> todo{{x, y}};
    while (!todo.empty()) {
        const auto [px, py] = todo.back();
        todo.pop_back();
        if (px < 0 || py < 0 || px >= lk::kScreenW || py >= lk::kScreenH || b.Get(px, py) == on) continue;
        b.Put(px, py, on);
        todo.push_back({px + 1, py}); todo.push_back({px - 1, py}); todo.push_back({px, py + 1}); todo.push_back({px, py - 1});
    }
}
// A line / box in either colour (Bitmap draws only white).
inline void Shape(lk::Bitmap& b, int x0, int y0, int x1, int y1, bool box, bool on) {
    lk::Bitmap m;
    if (box) m.Rect(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)); else m.Line(x0, y0, x1, y1);
    for (int y = 0; y < lk::kScreenH; ++y) for (int x = 0; x < lk::kScreenW; ++x) if (m.Get(x, y)) b.Put(x, y, on);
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
    ui.sel = std::clamp(ui.sel, lkscreens::kRestPages, lkscreens::kRestPages + lkscreens::kSlots - 1);   // the pad pages: own pictures
    const bool knob = ui.sel >= lkscreens::kRestPages;
    const int index = knob ? ui.sel - lkscreens::kRestPages : ui.sel;
    g.preview.on = true; g.preview.knob = knob; g.preview.index = index;   // the same screen on the Launchkey while this is open
    if (ui.shownSel != ui.sel) {   // another screen (picked last frame): its text in the boxes
        ui.shownSel = ui.sel;
        if (knob) {
            std::snprintf(ui.name, sizeof ui.name, "%s", g.screens.knobs[static_cast<size_t>(index)].name.c_str());
        } else {
            const lkscreens::RestScreen& r = g.screens.rest[static_cast<size_t>(index)];
            const std::array<std::string, 3> tpl = r.Changed() ? r.lines : lkscreens::StandardRest(index);
            for (int i = 0; i < 3; ++i) { std::snprintf(ui.line[i], sizeof ui.line[i], "%s", tpl[static_cast<size_t>(i)].c_str()); ui.cursor[i] = static_cast<int>(tpl[static_cast<size_t>(i)].size()); }
        }
    }

    // everything read from the project under the scene lock: the knob names, the words, the picture
    std::array<std::string, lkscreens::kSlots> names;
    lk::Bitmap bm, autoPic;
    bool hasAuto = false;
    std::string trackName;
    {
        SceneLock lock(app.sequencer.PatternMutex(), "SCREEN EDITOR");
        trackName = lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)]));
        for (int s = 0; s < lkscreens::kSlots; ++s)
            names[static_cast<size_t>(s)] = lkscreens::IsSeqSlot(s) ? std::string(lkscreens::SeqName(s - lkscreens::kSeqSlot0)) : lk::ReadKnob(app, track, s).name;
        if (knob && lkscreens::IsSeqSlot(index)) {   // a SEQ knob: only its name (its screen is the SEQ overview)
            sd::TextScreen(bm, {lkscreens::NameFor(g, index, drumLike, names[static_cast<size_t>(index)]), "SEQ KNOB", ""});
        } else if (knob) {
            lkscreens::KnobScreen& ks = g.screens.knobs[static_cast<size_t>(index)];
            if (ks.pic == lkscreens::Pic::Drawing) {   // the program's own picture, for START FROM AUTO
                ks.pic = lkscreens::Pic::Auto;
                hasAuto = lk::KnobPicture(app, track, index, autoPic);
                ks.pic = lkscreens::Pic::Drawing;
            }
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
    // No "AT REST" screens: every pad page shows a picture of its own at rest (the person, 2026-12-08 / 09: remove the text
    // screens), so only the knobs are listed.
    auto slotItems = [&](const char* title, int from, int to) {
        if (title[0] != 0) header(title);
        for (int s = from; s < to; ++s) {
            char b[48];
            const int knobNo = s == lk::kArpStepsSlot ? lk::kArpKnobs + 1 : s == lk::kArpRotateSlot ? lk::kArpKnobs + 2 : s < lk::kLfoSlot0 ? s % 8 + 1 : s < lk::kArpSlot0 ? s - lk::kLfoSlot0 + 1 : s < lk::kLfoXSlot0 ? s - lk::kArpSlot0 + 1
                             : s < lk::kSongSlot0 ? s - lk::kLfoXSlot0 + 3 : s < lkscreens::kSeqSlot0 ? s - lk::kSongSlot0 + 1
                             : lkscreens::IsMoreSlot(s) ? 0 : (s - lkscreens::kSeqSlot0) % 8 + 1;   // the knob it is on its page (MORE: on the person's pages)
            if (knobNo > 0) std::snprintf(b, sizeof b, "%d %s", knobNo, names[static_cast<size_t>(s)].c_str());
            else std::snprintf(b, sizeof b, "%s", names[static_cast<size_t>(s)].c_str());
            item(lkscreens::kRestPages + s, b, g.screens.knobs[static_cast<size_t>(s)].Changed());
        }
    };
    slotItems("KNOBS 1", 0, 8);
    slotItems("KNOBS 2", 8, 16);
    slotItems("EQ (FUNC)", lk::kEqSlot0, lk::kLfoSlot0);
    slotItems("LFO (FUNC)", lk::kLfoSlot0, lk::kArpSlot0);
    slotItems("", lk::kLfoXSlot0, lk::kSongSlot0);   // LFO knobs 3-8 right under 1-2
    slotItems("ARP (FUNC ON CHORD)", lk::kArpSlot0, lk::kLfoXSlot0);
    slotItems("", lk::kArpStepsSlot, lk::kArpRotateSlot + 1);   // knobs 7 STEPS, 8 ROTATE (their slot numbers are after the MORE jobs)
    slotItems("SONG (FUNC)", lk::kSongSlot0, lkscreens::kSeqSlot0);
    slotItems("SEQ PADS: STEP", lkscreens::kSeqSlot0, lkscreens::kSeqSlot0 + 8);
    slotItems("SEQ PADS: FUNC", lkscreens::kSeqSlot0 + 8, lkscreens::kMoreSlot0);
    slotItems("MORE (KNOB PAGES)", lkscreens::kMoreSlot0, lk::kArpStepsSlot);
    ImGui::EndChild();

    // ---- middle: the screen ----
    ImGui::SameLine(0, 14);
    const float scale = 2.5f;
    ImGui::BeginGroup();
    ImGui::TextDisabled("On the Launchkey now (%s):", trackName.c_str());
    ImGui::Dummy(ImVec2(0, 6));
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const ImVec2 dots(o.x + 8, o.y + 8);
    lkscreens::KnobScreen* drawKnob = knob && g.screens.knobs[static_cast<size_t>(index)].pic == lkscreens::Pic::Drawing ? &g.screens.knobs[static_cast<size_t>(index)] : nullptr;
    if (ui.undoSlot != index) { ui.undo.clear(); ui.undoSlot = index; }
    if (drawKnob != nullptr) {   // MY DRAWING: click a dot = white, Option+click = black, drag = draw
        lk::Bitmap& d = g.screens.drawing[static_cast<size_t>(index)];
        ImGui::SetCursorScreenPos(dots);
        ImGui::InvisibleButton("##dots", ImVec2(lk::kScreenW * scale, lk::kScreenH * scale));
        const ImVec2 m = ImGui::GetIO().MousePos;
        const int mx = std::clamp(static_cast<int>((m.x - dots.x) / scale), 0, lk::kScreenW - 1);
        const int my = std::clamp(static_cast<int>((m.y - dots.y) / scale), 0, lk::kScreenH - 1);
        const bool on = !ImGui::GetIO().KeyAlt && ui.tool != 1;
        if (ImGui::IsItemActivated()) {
            ui.undo.push_back(d);
            if (ui.undo.size() > 40) ui.undo.erase(ui.undo.begin());
            ui.drag = true; ui.x0 = ui.lastX = mx; ui.y0 = ui.lastY = my;
            if (ui.tool == 4) { sd::FloodFill(d, mx, my, on); g.dirty = true; ++g.version; }
            if (ui.tool <= 1) { d.Put(mx, my, on); ++g.version; }
        } else if (ui.drag && ImGui::IsItemActive() && ui.tool <= 1 && (mx != ui.lastX || my != ui.lastY)) {
            sd::Shape(d, ui.lastX, ui.lastY, mx, my, false, on);
            ui.lastX = mx; ui.lastY = my;
            ++g.version;   // saved when the stroke ends
        }
        if (ui.drag && ImGui::IsItemDeactivated()) {
            if (ui.tool == 2 || ui.tool == 3) sd::Shape(d, ui.x0, ui.y0, mx, my, ui.tool == 3, on);
            ui.drag = false;
            g.dirty = true; ++g.version;
        }
        if (ui.drag && (ui.tool == 2 || ui.tool == 3)) sd::Shape(bm, ui.x0, ui.y0, mx, my, ui.tool == 3, on);   // the shape while it is dragged
        if (ImGui::IsItemHovered()) Hint("Click a dot = white, Option+click = black, drag = draw. The grey band is where the program writes the name and value.");
        ImGui::SetCursorScreenPos(o);
    }
    sd::DrawDots(ImGui::GetWindowDrawList(), dots, bm, scale);
    if (drawKnob != nullptr && drawKnob->drawMode < 2) {   // where the program writes over the drawing
        const float y0 = drawKnob->drawMode == 0 ? 0.0f : (lk::kScreenH - 8) * scale, y1 = drawKnob->drawMode == 0 ? (lk::kPicTop - 1) * scale : lk::kScreenH * scale;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(dots.x, dots.y + y0), ImVec2(dots.x + lk::kScreenW * scale, dots.y + y1), vis::kOledBand);
    }
    ImGui::Dummy(ImVec2(lk::kScreenW * scale + 16, lk::kScreenH * scale + 16));
    if (drawKnob != nullptr) {   // the drawing tools under the screen
        lk::Bitmap& d = g.screens.drawing[static_cast<size_t>(index)];
        static const char* kTools[5] = {"PENCIL", "ERASER", "LINE", "BOX", "FILL"};
        Segmented("##tools", &ui.tool, kTools, 5, 64.0f);
        auto act = [&](const char* label, float w) { return MiniButton(label, w); };
        auto keep = [&]() { ui.undo.push_back(d); if (ui.undo.size() > 40) ui.undo.erase(ui.undo.begin()); g.dirty = true; ++g.version; };
        if (act("INVERT", 70)) { keep(); d.Invert(); }
        ImGui::SameLine(0, 4);
        if (act("CLEAR", 64)) { keep(); d.Clear(); }
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!hasAuto);
        if (act("START FROM AUTO", 130)) { keep(); d = autoPic; }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Copies the program's own picture of this knob into your drawing, to change it.");
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(ui.undo.empty());
        if (act("UNDO", 60)) { d = ui.undo.back(); ui.undo.pop_back(); g.dirty = true; ++g.version; }
        ImGui::EndDisabled();
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + lk::kScreenW * scale + 16);
    ImGui::TextDisabled("%s", knob ? "A knob's picture stays still; its value changes on the top line while you turn it."
                                   : "Three lines, up to 16 letters each (the Launchkey's text screen draws them in its own font).");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    // ---- right: what can be changed ----
    ImGui::SameLine(0, 14);
    ImGui::BeginGroup();
    const float rightW = 270.0f;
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
        if (lkscreens::IsSeqSlot(index)) {   // the SEQ overview draws all 8 at once: a name, nothing else
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
            ImGui::TextDisabled("A SEQ knob has only a name: the SEQ screen shows all 8 knobs at once (the first 4 letters fit).");
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();
            return;
        }
        ImGui::TextDisabled("PICTURE");
        static const char* kPic[lkscreens::kPicKinds] = {"AUTO", "TEXT ONLY", "BIG NUMBER", "BAR", "MY DRAWING"};
        int pic = static_cast<int>(k.pic);
        if (Segmented("##pic1", &pic, kPic, 2, 134.0f)) { k.pic = static_cast<lkscreens::Pic>(pic); changed(); }
        int pic2 = pic - 2;
        if (Segmented("##pic2", &pic2, kPic + 2, 3, 88.0f)) { k.pic = static_cast<lkscreens::Pic>(pic2 + 2); changed(); }
        if (ImGui::IsItemHovered()) Hint("AUTO = what the program draws (filter curve, ADSR, EQ, bar). TEXT ONLY = no picture, the name and the value. MY DRAWING = your own dots.");
        if (k.pic == lkscreens::Pic::Drawing) {
            ImGui::TextDisabled("WITH MY DRAWING");
            static const char* kMode[3] = {"NAME + VALUE ON TOP", "VALUE BAR AT THE BOTTOM", "JUST THE DRAWING"};
            for (int i = 0; i < 3; ++i)
                if (ToggleButton(kMode[i], k.drawMode == i, ImVec2(rightW, 0), ToggleTab()) && k.drawMode != i) { k.drawMode = i; changed(); }
        }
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
