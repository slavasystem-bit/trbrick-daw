#pragma once
// Settings > MIDI Map... > PAD PAGES (approved mockup mockups/launchkey_pad_layout/, sem 2026-12-09): the person's own pad pages.
// The same layouts as KNOB PAGES (a layout = its knob pages + its pad pages). Left: the pages, top to bottom = the ring of the pad
// arrows ▲ / ▼; each page 2 rows of 8 pads, like the Launchkey; a SEQ page is the step sequencer, whole. Middle: the jobs (drag one
// onto a pad, or double-click = the chosen pad). Right: the chosen pad's job, its name on the screen, TOGGLE / HOLD, its colour.
// Rules and the file: app/LaunchkeyLayout.h; what a job does on the Launchkey: LaunchkeyDaw::RunPad.
#include "imgui.h"
#include "Visual.h"
#include "ValueField.h"
#include "LiveWidgets.h"
#include "InfoLine.h"
#include "app/AppState.h"
#include "app/LaunchkeyDaw.h"
#include "app/LaunchkeyLayout.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace t8::desktop {

struct PadEditorUi {
    int selPage = 0, selPad = 0;
    char name[16] = {};
    int shownPage = -1, shownPad = -1, shownLayout = -2;
    bool resetArmed = false;
    bool savePending = false;   // a change waits until no box is being typed in
};

namespace pad_editor_detail {
struct JobRef { int kind, arg; };
struct PadRef { int page, pad; };
} // namespace pad_editor_detail

inline void DrawPadEditor(AppState& app, PadEditorUi& ui) {
    namespace pd = pad_editor_detail;
    using K = lklayout::PadKind;
    lklayout::State& g = lklayout::G();
    lklayout::Layouts& L = g.layouts;
    bool changed = false, edited = false;

    // ---- the layout row (the same layouts as KNOB PAGES) ----
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("LAYOUT");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170.0f);
    const std::string curName = L.Active() ? L.Cur()->name : std::string("STANDARD");
    if (ChoiceBegin("##lkpadlayout", curName.c_str())) {
        if (ImGui::Selectable("STANDARD", !L.Active())) { L.current = -1; changed = true; }
        for (int i = 0; i < static_cast<int>(L.list.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(L.list[static_cast<size_t>(i)].name.c_str(), L.current == i)) { L.current = i; changed = true; }
            ImGui::PopID();
        }
        ChoiceEnd();
    }
    if (ImGui::IsItemHovered()) Hint("The same layouts as KNOB PAGES: a layout has its knob pages and its pad pages. New, rename, delete: on KNOB PAGES.");
    ImGui::SameLine(0, 14);
    ImGui::TextDisabled("The same pads for every instrument.");

    lklayout::Layout standard;
    const bool isStandard = !L.Active();
    if (isStandard) {
        std::string nm = "MY LAYOUT";
        for (int n = 2; n < 100; ++n) { bool used = false; for (const auto& l : L.list) used = used || l.name == nm; if (!used) break; nm = "MY LAYOUT " + std::to_string(n); }
        standard = lklayout::NewLayout(nm);
    }
    lklayout::Layout& lay = isStandard ? standard : *L.Cur();
    const bool own = !lay.padPages.empty();
    std::vector<lklayout::PadPage> shownStd;
    if (!own) { shownStd = lklayout::StandardPadPages(); shownStd.push_back(lklayout::StandardSamplesPage()); }   // + the SAMPLES page (sem 2026-12-11)
    std::vector<lklayout::PadPage>& pages = own ? lay.padPages : shownStd;   // the program's own until the first change
    if (ui.shownLayout != L.current) { ui.selPage = 0; ui.selPad = 0; ui.shownPage = -1; ui.shownLayout = L.current; ui.resetArmed = false; }
    ui.selPage = std::clamp(ui.selPage, 0, std::max(0, static_cast<int>(pages.size()) - 1));

    // ---- the ring ----
    {
        std::string ring;
        const std::vector<int> r = lklayout::PadRing(pages);
        for (size_t i = 0; i < r.size(); ++i) ring += (i ? "  >  " : "") + pages[static_cast<size_t>(r[i])].name;
        if (!r.empty()) ring += "  >  back to " + pages[static_cast<size_t>(r[0])].name;
        else ring = "every page hidden: the Launchkey uses its own pad pages";
        ImGui::TextDisabled("The pad arrow down goes round the pages from top to bottom (up = back):");
        ImGui::SameLine();
        ImGui::TextColored(vis::kOnV, "%s", ring.c_str());
    }

    // the jobs' words (track names: under the scene lock, once a frame)
    std::vector<std::array<std::string, lklayout::kPads>> names(pages.size());
    std::array<std::string, kNumTracks> tn;
    {
        SceneLock lock(app.sequencer.PatternMutex(), "PAD PAGES");
        for (size_t p = 0; p < pages.size(); ++p)
            for (int i = 0; i < lklayout::kPads; ++i) names[p][static_cast<size_t>(i)] = LaunchkeyDaw::PadJobName(app, pages[p].pads[static_cast<size_t>(i)]);
        static const char* kShort[kNumTracks] = {"KICK", "SNARE", "CLAP", "CHH", "OHH", "PERC", "BASS", "SYN2", "SYN3", "CHORD", "SMPL", "CHRD2"};
        for (int t = 0; t < kNumTracks; ++t) tn[static_cast<size_t>(t)] = kShort[t];   // short and fixed: the cells are small (the pads show the real names)
    }
    auto jobName = [&](int page, int pad) { return names[static_cast<size_t>(page)][static_cast<size_t>(pad)]; };

    // ---- left: the pages ----
    const float pagesW = 750.0f, listH = 440.0f;
    ImGui::BeginChild("##lkpadpages", ImVec2(pagesW, listH), ImGuiChildFlags_Borders);
    const ImVec2 padSz(72.0f, 34.0f);
    int movePage = -1, moveTo = -1, deletePage = -1;
    for (int p = 0; p < static_cast<int>(pages.size()); ++p) {
        lklayout::PadPage& pg = pages[static_cast<size_t>(p)];
        ImGui::PushID(p);
        ImGui::BeginGroup();
        ImGui::BeginDisabled(pg.hidden);
        char pn[16]; std::snprintf(pn, sizeof pn, "%s", pg.name.c_str());
        ImGui::SetNextItemWidth(108.0f);
        if (ImGui::InputText("##pn", pn, sizeof pn, ImGuiInputTextFlags_CharsUppercase)) { pg.name = lklayout::Clean(pn); edited = true; }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) Hint("The page's name on the Launchkey screen.");
        ImGui::Button("=##drag", ImVec2(22, 20));
        if (ImGui::BeginDragDropSource()) { ImGui::SetDragDropPayload("LKPADPAGE", &p, sizeof p); ImGui::Text("move %s", pg.name.c_str()); ImGui::EndDragDropSource(); }
        if (ImGui::IsItemHovered()) Hint("Drag the page up or down: the pad arrows go round the pages in this order.");
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(p == 0);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) { movePage = p; moveTo = p - 1; }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(p + 1 >= static_cast<int>(pages.size()));
        if (ImGui::ArrowButton("##dn", ImGuiDir_Down)) { movePage = p; moveTo = p + 1; }
        ImGui::EndDisabled();
        if (ImGui::Button(pg.hidden ? "SHOW" : "HIDE", ImVec2(50, 20))) { pg.hidden = !pg.hidden; edited = true; }
        if (ImGui::IsItemHovered()) Hint("HIDE = the pad arrows skip this page (it stays here).");
        ImGui::SameLine(0, 4);
        if (ImGui::Button("X##del", ImVec2(22, 20))) deletePage = p;
        if (ImGui::IsItemHovered()) Hint("Deletes this page (the other pages stay).");
        ImGui::EndGroup();
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKPADPAGE")) { movePage = *static_cast<const int*>(pl->Data); moveTo = p; }
            ImGui::EndDragDropTarget();
        }
        ImGui::SameLine(0, 10);
        ImGui::BeginGroup();
        if (pg.seq) {
            ImGui::BeginDisabled(pg.hidden);
            ImGui::Button("SEQ: 16 STEPS OF THE SELECTED INSTRUMENT (A WHOLE PAGE)", ImVec2(8 * padSz.x + 7 * 4.0f, 2 * padSz.y + 4.0f));
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered()) Hint("The step sequencer: its pads are the steps. It can move in the ring or hide; its pads are not split.");
        } else {
            for (int i = 0; i < lklayout::kPads; ++i) {
                if (i % 8 != 0) ImGui::SameLine(0, 4.0f);
                const lklayout::Pad& pad = pg.pads[static_cast<size_t>(i)];
                const bool sel = ui.selPage == p && ui.selPad == i;
                std::string shown = pad.kind == K::None ? std::string("-") : !pad.name.empty() ? pad.name : jobName(p, i);
                const size_t sp = shown.find(' ');   // two lines: the job, then its instrument / number
                if (pad.name.empty() && sp != std::string::npos) shown[sp] = '\n';
                char lbl[64]; std::snprintf(lbl, sizeof lbl, "%s###pad%d", shown.c_str(), i);
                ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(sel ? vis::kAccentDim : pad.kind == K::None ? vis::kInset : vis::kCellHover));
                ImGui::BeginDisabled(pg.hidden);
                if (ImGui::Button(lbl, padSz)) { ui.selPage = p; ui.selPad = i; }
                ImGui::EndDisabled();
                ImGui::PopStyleColor();
                if (pad.colour > 0) {   // the pad's own colour: a dot top right
                    const ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
                    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(mx.x - 6.0f, mn.y + 6.0f), 3.5f, vis::PadSwatch(pad.colour));
                }
                if (ImGui::BeginDragDropSource()) {
                    const pd::PadRef r{p, i};
                    ImGui::SetDragDropPayload("LKPADCELL", &r, sizeof r);
                    ImGui::Text("pad %d: %s", i + 1, shown.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKPADCELL")) {
                        const pd::PadRef r = *static_cast<const pd::PadRef*>(pl->Data);
                        lklayout::SwapPads(pages, r.page, r.pad, p, i); edited = true; ui.selPage = p; ui.selPad = i;
                    }
                    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKPADJOB")) {
                        const pd::JobRef j = *static_cast<const pd::JobRef*>(pl->Data);
                        lklayout::AssignPad(pg, i, static_cast<K>(j.kind), j.arg); edited = true; ui.selPage = p; ui.selPad = i;
                    }
                    ImGui::EndDragDropTarget();
                }
                if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left))
                    Hint("Drag a job from the list onto a pad = it does that. Drag a pad onto another = they swap (also between pages).");
            }
        }
        ImGui::EndGroup();
        ImGui::Spacing();
        ImGui::PopID();
    }
    if (movePage >= 0 && lklayout::MovePage(pages, movePage, moveTo)) { edited = true; if (ui.selPage == movePage) ui.selPage = moveTo; }
    if (deletePage >= 0 && pages.size() > 1) { pages.erase(pages.begin() + deletePage); edited = true; ui.selPage = 0; }
    ImGui::BeginDisabled(static_cast<int>(pages.size()) >= lklayout::kMaxPadPages);
    if (MiniButton("+ ADD PAGE", 110)) {
        lklayout::PadPage np; np.name = "PADS " + std::to_string(pages.size() + 1);
        pages.push_back(np); edited = true; ui.selPage = static_cast<int>(pages.size()) - 1; ui.selPad = 0;
    }
    ImGui::SameLine(0, 6);
    if (MiniButton("+ ADD SEQ PAGE", 130)) {
        lklayout::PadPage np; np.name = "SEQ"; np.seq = true;
        pages.push_back(np); edited = true; ui.selPage = static_cast<int>(pages.size()) - 1; ui.selPad = 0;
    }
    ImGui::SameLine(0, 6);
    ImGui::BeginDisabled(lklayout::SamplesPage(pages) != nullptr);
    if (MiniButton("+ ADD SAMPLES PAGE", 150)) {
        pages.push_back(lklayout::StandardSamplesPage()); edited = true; ui.selPage = static_cast<int>(pages.size()) - 1; ui.selPad = 0;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("A new page at the bottom (up to 8): an empty one to fill with jobs, a step sequencer page, or the SAMPLES page (the pads while the browser is open, one per layout).");
    ImGui::EndChild();

    // ---- middle: the jobs ----
    ImGui::SameLine(0, 10);
    const float libW = 214.0f;
    ImGui::BeginChild("##lkpadlib", ImVec2(libW, listH), ImGuiChildFlags_Borders);
    const bool canAssign = ui.selPage < static_cast<int>(pages.size()) && !pages[static_cast<size_t>(ui.selPage)].seq;
    auto job = [&](const char* label, K kind, int arg, float w) {
        ImGui::PushID(static_cast<int>(kind) * 100 + arg);
        int uses = 0;
        for (const auto& pg : pages) for (const auto& pp : pg.pads) uses += pp.kind == kind && pp.arg == arg;
        char lbl[48]; std::snprintf(lbl, sizeof lbl, "%s%s", label, uses ? " *" : "");
        if (ImGui::Selectable(lbl, false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(w, 0)) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && canAssign) {
            lklayout::AssignPad(pages[static_cast<size_t>(ui.selPage)], ui.selPad, kind, arg); edited = true;
        }
        if (ImGui::BeginDragDropSource()) { const pd::JobRef j{static_cast<int>(kind), arg}; ImGui::SetDragDropPayload("LKPADJOB", &j, sizeof j); ImGui::Text("%s", label); ImGui::EndDragDropSource(); }
        if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) Hint("Drag onto a pad, or double-click = the chosen pad does it. * = already on a pad.");
        ImGui::PopID();
    };
    auto grid = [&](const char* title, K kind, int count, auto&& label) {   // a job per instrument / scene: small cells, 4 a row
        ImGui::Spacing(); ImGui::TextDisabled("%s", title);
        for (int a = 0; a < count; ++a) {
            if (a % 4 != 0) ImGui::SameLine(0, 4);
            job(label(a).c_str(), kind, a, 42.0f);
        }
    };
    auto trName = [&](int a) { return tn[static_cast<size_t>(a)]; };
    auto num = [](int a) { return std::to_string(a + 1); };
    grid("SELECT (INSTRUMENT)", K::Select, kNumTracks, trName);
    grid("MUTE", K::Mute, kNumTracks, trName);
    grid("SOLO", K::Solo, kNumTracks, trName);
    grid("SCENE (GO)", K::Scene, kNumLiveScenes, num);
    grid("CHORDS (CHORD SCENE)", K::Chords, kNumChordScenes, num);
    ImGui::Spacing(); ImGui::TextDisabled("LIVE");
    for (K k : {K::Stutter, K::Drop, K::Fill, K::NextFill, K::Riser, K::NextRiser}) job(lk::PadKindName(k), k, 0, 0.0f);
    ImGui::Spacing(); ImGui::TextDisabled("RECORD / SOUND");
    for (K k : {K::RecMidi, K::Lfo, K::PresetList, K::NextSound}) job(lk::PadKindName(k), k, 0, 0.0f);
    ImGui::Spacing(); ImGui::TextDisabled("TRANSPORT / EDIT");
    for (K k : {K::PlayStop, K::Undo, K::Redo, K::Apply}) job(lk::PadKindName(k), k, 0, 0.0f);
    ImGui::Spacing(); ImGui::TextDisabled("SAMPLES (BROWSER / THE SAMPLE)");
    for (K k : {K::BrowseHear, K::BrowseAuto, K::BrowseTake, K::BrowseFav, K::BrowseClose, K::Slices, K::FitTo, K::LayOut}) job(lk::PadKindName(k), k, 0, 0.0f);
    grid("GO TO KNOB PAGE (FUNC RING)", K::KnobPage, lklayout::kMaxPages, num);
    grid("LAYOUT", K::LayoutPick, lklayout::kMaxLayouts, [&](int a) { return a < static_cast<int>(L.list.size()) ? L.list[static_cast<size_t>(a)].name.substr(0, 5) : std::to_string(a + 1); });
    ImGui::EndChild();

    // ---- right: the chosen pad ----
    ImGui::SameLine(0, 10);
    ImGui::BeginGroup();
    const float rightW = 220.0f;
    if (!pages.empty()) {
        lklayout::PadPage& pg = pages[static_cast<size_t>(ui.selPage)];
        if (pg.seq) {
            ImGui::TextColored(vis::kOnV, "%s", pg.name.c_str());
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
            ImGui::TextDisabled("The step sequencer page: 16 steps of the selected instrument. FUNC there = HUMANIZE / SWING / LENGTH.");
            ImGui::PopTextWrapPos();
        } else {
            lklayout::Pad& pad = pg.pads[static_cast<size_t>(std::clamp(ui.selPad, 0, lklayout::kPads - 1))];
            ImGui::TextColored(vis::kOnV, "%s  -  pad %d (%s row)", pg.name.c_str(), ui.selPad % 8 + 1, ui.selPad < 8 ? "top" : "bottom");
            if (pg.samples) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
                ImGui::TextDisabled("SAMPLES page: the pads while the browser is open (the arrow above FUNC). Not in the pad arrows' ring.");
                ImGui::PopTextWrapPos();
            }
            ImGui::TextDisabled("DOES");
            const std::string does = pad.kind == K::None ? std::string("- (nothing)") : ui.selPad < lklayout::kPads && static_cast<size_t>(ui.selPage) < names.size() ? jobName(ui.selPage, ui.selPad) : std::string();
            ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(vis::kInset));
            ImGui::Button(does.c_str(), ImVec2(rightW, 0));
            ImGui::PopStyleColor();
            if (ui.shownPage != ui.selPage || ui.shownPad != ui.selPad || edited) {
                std::snprintf(ui.name, sizeof ui.name, "%s", pad.name.c_str());
                ui.shownPage = ui.selPage; ui.shownPad = ui.selPad;
            }
            ImGui::TextDisabled("NAME ON THE SCREEN");
            ImGui::SetNextItemWidth(rightW);
            if (ImGui::InputTextWithHint("##pname", pad.kind == K::None ? "-" : does.c_str(), ui.name, lklayout::kNameMax + 1, ImGuiInputTextFlags_CharsUppercase)) {
                pad.name = lklayout::Clean(ui.name); edited = true;
            }
            if (ImGui::IsItemHovered()) Hint("Empty = the job's own words. The pad page's picture shows the first 4 letters (2 + 2).");
            ImGui::TextDisabled("PRESS");
            ImGui::BeginDisabled(!lklayout::PadCanHold(pad.kind));
            int hold = pad.hold ? 1 : 0;
            static const char* kHold[2] = {"TOGGLE", "HOLD"};
            if (Segmented("##hold", &hold, kHold, 2, (rightW - 4.0f) / 2.0f)) { pad.hold = hold == 1; edited = true; }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("HOLD = on only while you hold the pad (STUTTER, DROP, MUTE, SOLO, LFO). TOGGLE = a press turns it on, the next one off.");
            ImGui::TextDisabled("COLOUR");
            if (ImGui::Button(pad.colour == 0 ? "[AUTO]" : "AUTO", ImVec2(56, 22))) { pad.colour = 0; edited = true; }
            if (ImGui::IsItemHovered()) Hint("AUTO = the program's colour for the job (the instrument's colour, green scenes, red REC...).");
            for (int c = 1; c <= lklayout::kPadColours; ++c) {
                ImGui::SameLine(0, 3);
                ImGui::PushID(c);
                ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(vis::PadSwatch(c)));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vis::V4(vis::PadSwatch(c)));
                if (ImGui::Button(pad.colour == c ? "o" : "##sw", ImVec2(16, 22))) { pad.colour = c; edited = true; }
                ImGui::PopStyleColor(2);
                ImGui::PopID();
            }
            ImGui::TextDisabled("On = bright, off = dim.");
            if (MiniButton("EMPTY THIS PAD", rightW)) { lklayout::AssignPad(pg, ui.selPad, K::None, 0); pad.name.clear(); edited = true; }
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
        ImGui::TextDisabled("Shift + pad stays the Launchkey's own (its firmware), so there is no second layer on Shift.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (MiniButton(ui.resetArmed ? "SURE? CLICK AGAIN" : "STANDARD PADS", rightW)) {
            if (!ui.resetArmed) ui.resetArmed = true;
            else { lay.padPages.clear(); changed = true; ui.resetArmed = false; ui.selPage = 0; }
        }
        if (ImGui::IsItemHovered()) Hint("This layout's pads go back to the program's own (INSTRUMENTS, LIVE, SCENES, SEQ). A second click confirms.");
    }
    ImGui::EndGroup();

    if (edited && !own) lay.padPages = pages;   // the first change: the shown pages become this layout's own
    if (edited && isStandard) {   // the first change to STANDARD = a layout of the person's
        if (static_cast<int>(L.list.size()) >= lklayout::kMaxLayouts) { app.SetStatus("UP TO 8 LAYOUTS"); edited = false; }
        else { L.list.push_back(lay); L.current = static_cast<int>(L.list.size()) - 1; ui.shownLayout = L.current; }
    }
    if (edited || changed) { ++g.version; ui.savePending = true; if (edited) ui.resetArmed = false; }
    if (ui.savePending && !ImGui::IsAnyItemActive()) { g.dirty = true; ui.savePending = false; }
}

} // namespace t8::desktop
