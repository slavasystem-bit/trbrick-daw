#pragma once
// Settings > MIDI Map... > KNOB PAGES (approved mockup mockups/launchkey_knob_layout/, sem 2026-12-09): the person's own FUNC pages.
// Top: the layout (STANDARD = the program's own ring, or one of the person's) and the instrument group (synths + chord, drums,
// sampler: their knobs differ). Left: the pages, top to bottom = the FUNC ring; a page moves with ≡ (drag) or ▲ ▼, the eye hides
// it, ✕ deletes it. A knob takes a job dragged from the list in the middle; a knob dragged onto another swaps them (also between
// pages). Right: the chosen knob's job and its name on the screen. Rules and the file: app/LaunchkeyLayout.h.
#include "imgui.h"
#include "Visual.h"
#include "ValueField.h"
#include "LiveWidgets.h"
#include "InfoLine.h"
#include "app/AppState.h"
#include "app/LaunchkeyDaw.h"
#include "app/LaunchkeyLayout.h"
#include "app/WorkflowLog.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace t8::desktop {

struct LayoutEditorUi {
    int group = 0;            // the pages of: 0 synths + chord, 1 drums, 2 sampler
    int selPage = 0, selKnob = 0;
    char name[16] = {};       // the chosen knob's name box
    int shownPage = -1, shownKnob = -1, shownGroup = -1, shownLayout = -2;
    bool renaming = false;
    char layoutName[16] = {};
    bool deleteArmed = false;
    bool resetArmed = false;
    bool savePending = false; // a change waits until no box is being typed in (not one file write per letter)
};

namespace layout_editor_detail {

// The job lists of the middle column: the knob slots by kind.
struct Kind { const char* title; std::vector<int> slots; };
inline const std::vector<Kind>& Kinds() {
    static const std::vector<Kind> k = {
        {"KNOBS 1 (SOUND)", {0, 1, 2, 3, 4, 5, 6, 7}},
        {"KNOBS 2 (FX)", {8, 9, 10, 11, 12, 13, 14, 15}},
        {"EQ", {16, 17, 18, 19, 20, 21, 22, 23}},
        {"LFO", {24, 25, 32, 33, 34, 35, 36, 37}},
        {"ARP (THE CHORD'S PLAY)", {26, 27, 28, 29, 30, 31, lk::kArpStepsSlot, lk::kArpRotateSlot}},
        {"SONG", {38, 39, 40, 41}},
        // MORE (only on these pages): master, MASTER FX, more of the instrument's sound
        {"MASTER", {lk::kMoreSlot0 + lk::kMoreVolume, lk::kMoreSlot0 + lk::kMoreDrive, lk::kMoreSlot0 + lk::kMoreFilter}},
        {"MASTER DELAY", {lk::kMoreSlot0 + lk::kMoreDlyTime, lk::kMoreSlot0 + lk::kMoreDlyFdbk, lk::kMoreSlot0 + lk::kMoreDlyTone, lk::kMoreSlot0 + lk::kMoreDlyLevel}},
        {"MASTER REVERB", {lk::kMoreSlot0 + lk::kMoreRevSize, lk::kMoreSlot0 + lk::kMoreRevDamp, lk::kMoreSlot0 + lk::kMoreRevPre, lk::kMoreSlot0 + lk::kMoreRevLevel}},
        {"MORE SOUND", {lk::kMoreSlot0 + lk::kMoreFltDecay, lk::kMoreSlot0 + lk::kMoreNoise, lk::kMoreSlot0 + lk::kMoreUnison, lk::kMoreSlot0 + lk::kMoreWtPos, lk::kMoreSlot0 + lk::kMoreFmRange}},
        {"OSCILLATOR", {lk::kMoreSlot0 + lk::kMoreEngine, lk::kMoreSlot0 + lk::kMoreOscWave, lk::kMoreSlot0 + lk::kMoreOsc2Wave, lk::kMoreSlot0 + lk::kMoreOsc2Level}},
        {"EUCLID (THE TRACK'S STEPS)", {lk::kMoreSlot0 + lk::kMoreEucHits, lk::kMoreSlot0 + lk::kMoreEucSteps, lk::kMoreSlot0 + lk::kMoreEucRotate}},
        {"SAMPLES BROWSER", {lk::kMoreSlot0 + lk::kMoreBrFiles, lk::kMoreSlot0 + lk::kMoreBrType, lk::kMoreSlot0 + lk::kMoreBrSource}},
        {"SAMPLE (MODE, ROOT, START, LENGTH, DIRECTION)", {lk::kMoreSlot0 + lk::kMoreSmpMode, lk::kMoreSlot0 + lk::kMoreSmpRoot, lk::kMoreSlot0 + lk::kMoreSmpStart, lk::kMoreSlot0 + lk::kMoreSmpLength, lk::kMoreSlot0 + lk::kMoreSmpDir}},
        {"LENGTH: STEPS (TRACK) / LEN (SCENE)", {lk::kMoreSlot0 + lk::kMoreTrackLen, lk::kMoreSlot0 + lk::kMoreSceneLen}},
    };
    return k;
}
// An instrument of the group, for the knob names (the selected one when it is in the group).
inline int TrackOf(int group, int selected) {
    if (group == 3) return selected;   // SAMPLES: the instrument the browser opens for
    if (LaunchkeyDaw::LayoutGroup(selected) == group) return selected;
    return group == 1 ? 0 : group == 2 ? kSamplerTrackIndex : kNumDrumTracks;
}
struct CellRef { int page, knob; };
// A job the group's instruments have (the drums: no LFO, no chord, none of MORE SOUND; the sampler: of MORE SOUND only FLT DECAY).
inline bool GroupHas(int group, int slot) {
    if (lk::IsBrowseSlot(slot)) return group == 3;   // the browser's knobs: only the SAMPLES pages
    if (lk::IsSampleSlot(slot)) return true;         // the sample's: every group (a synth: its SAMPLE engine)
    if (group == 3) return GroupHas(2, slot);        // SAMPLES pages: the browser, the sample and the sampler's knobs
    if (lk::IsEuclidSlot(slot) || lk::IsTrackLenSlot(slot) || lk::IsSceneLenSlot(slot)) return true;   // LENGTH, SCENE LEN: every track   // EUCLID: every track (the chord only ROTATE)
    if (group == 1 && ((slot >= lk::kLfoSlot0 && slot < lk::kLfoXSlot0 + lk::kLfoXKnobs) || slot >= lk::kMoreSlot0 + lk::kMoreFltDecay)) return false;
    if (group == 2 && slot > lk::kMoreSlot0 + lk::kMoreFltDecay) return false;
    return true;
}

} // namespace layout_editor_detail

inline void DrawLayoutEditor(AppState& app, LayoutEditorUi& ui) {
    namespace ld = layout_editor_detail;
    lklayout::State& g = lklayout::G();
    lklayout::Layouts& L = g.layouts;
    const int selTrack = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
    bool changed = false;

    // ---- the layout row ----
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("LAYOUT");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170.0f);
    const std::string curName = L.Active() ? L.Cur()->name : std::string("STANDARD");
    if (ChoiceBegin("##lklayout", curName.c_str())) {
        if (ImGui::Selectable("STANDARD", !L.Active())) { L.current = -1; changed = true; }
        if (ImGui::IsItemHovered()) Hint("The program's own FUNC ring (KNOBS 1, KNOBS 2, EQ, LFO, ARP, SONG).");
        for (int i = 0; i < static_cast<int>(L.list.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(L.list[static_cast<size_t>(i)].name.c_str(), L.current == i)) { L.current = i; changed = true; }
            ImGui::PopID();
        }
        ChoiceEnd();
    }
    if (ImGui::IsItemHovered()) Hint("Which knob pages the Launchkey uses now. STANDARD = the program's own; edit it and it becomes MY LAYOUT.");
    auto addLayout = [&](lklayout::Layout l) {
        if (static_cast<int>(L.list.size()) >= lklayout::kMaxLayouts) { app.SetStatus("UP TO 8 LAYOUTS"); return; }
        L.list.push_back(std::move(l));
        L.current = static_cast<int>(L.list.size()) - 1;
        changed = true;
    };
    auto freeName = [&](const std::string& base) {
        for (int n = 1; n < 100; ++n) {
            const std::string nm = n == 1 ? base : base + " " + std::to_string(n);
            bool used = false; for (const auto& l : L.list) used = used || l.name == nm;
            if (!used) return nm;
        }
        return base;
    };
    ImGui::SameLine(0, 6);
    if (MiniButton("+ NEW", 70)) addLayout(lklayout::NewLayout(freeName("MY LAYOUT")));
    if (ImGui::IsItemHovered()) Hint("A new layout, starting from the program's own pages.");
    ImGui::SameLine(0, 4);
    ImGui::BeginDisabled(!L.Active());
    if (MiniButton("DUPLICATE", 96)) { lklayout::Layout c = *L.Cur(); c.name = freeName(lklayout::Clean(c.name, 9) + " C"); addLayout(c); }
    ImGui::SameLine(0, 4);
    if (!ui.renaming) {
        if (MiniButton("RENAME", 76)) { ui.renaming = true; std::snprintf(ui.layoutName, sizeof ui.layoutName, "%s", L.Cur()->name.c_str()); }
    } else {
        ImGui::SetNextItemWidth(130.0f);
        ImGui::SetKeyboardFocusHere();
        if (ImGui::InputText("##lkname", ui.layoutName, sizeof ui.layoutName, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_EnterReturnsTrue) ||
            ImGui::IsItemDeactivated()) {
            if (const std::string nm = lklayout::Clean(ui.layoutName); L.Active() && !nm.empty()) { L.Cur()->name = nm; changed = true; }
            ui.renaming = false;
        }
    }
    ImGui::SameLine(0, 4);
    if (MiniButton(ui.deleteArmed ? "DELETE?" : "DELETE", 76)) {
        if (!ui.deleteArmed) ui.deleteArmed = true;
        else { L.list.erase(L.list.begin() + L.current); L.current = -1; ui.deleteArmed = false; changed = true; }
    }
    if (ImGui::IsItemHovered()) Hint("Deletes this layout (a second click confirms). The Launchkey goes back to STANDARD.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, 24);
    if (MiniButton(L.fourKnobs ? "4 KNOBS + VOL###lkfour" : "8 KNOBS###lkfour", 130)) { L.fourKnobs = !L.fourKnobs; changed = true; }
    if (ImGui::IsItemHovered())
        Hint(L.fourKnobs ? "4 KNOBS + VOL (like the hardware groovebox): knobs 1-4 turn the page, FUNC / the arrows show its knobs 5-8 on them, knob 8 = the volume, 5-7 do nothing. Click: all 8 knobs."
                         : "All 8 knobs turn the page. Click: 4 KNOBS + VOL (like the hardware groovebox).");
    ImGui::SameLine(0, 8);
    {
        wflog::Log& wl = wflog::G();
        const bool on = wl.On();
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, vis::kRed);
        if (MiniButton(on ? "\xE2\x97\x8F LOG ON###wflog" : "LOG###wflog", 90)) {
            if (on) { wl.Stop(ImGui::GetTime()); app.SetStatus("WORKFLOW LOG OFF: Library/workflow_log.txt"); }
            else if (wl.Start()) app.SetStatus("WORKFLOW LOG ON: every Launchkey pad, button and knob goes into Library/workflow_log.txt");
            else app.SetStatus("CANNOT WRITE Library/workflow_log.txt");
        }
        if (on) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
            Hint("WORKFLOW LOG: while on, every Launchkey pad, button and knob turn is written with the time, the pages and what the program did into Library/workflow_log.txt. Play as usual, then send the file. Keys (notes) are not written.");
    }
    ImGui::SameLine(0, 24);
    ImGui::TextDisabled("FOR");
    ImGui::SameLine();
    static const char* kGroups[lklayout::kGroups] = {"SYNTHS + CHORD", "DRUMS", "SAMPLER", "SAMPLES (BROWSER)"};
    if (ui.shownLayout == -2) ui.group = LaunchkeyDaw::LayoutGroup(selTrack);   // first time: the selected instrument's group
    Segmented("##lkgroup", &ui.group, kGroups, lklayout::kGroups, 140.0f);
    if (ImGui::IsItemHovered()) Hint("Each group of instruments has its own pages (the drums have no filter or LFO). The Launchkey uses the selected instrument's group.");

    // STANDARD is shown as the program's own pages; the first change makes it a layout of the person's (MY LAYOUT)
    lklayout::Layout standard;
    const bool isStandard = !L.Active();
    if (isStandard) standard = lklayout::NewLayout(freeName("MY LAYOUT"));
    lklayout::Layout& lay = isStandard ? standard : *L.Cur();
    std::vector<lklayout::Page>& pages = lay.groups[static_cast<size_t>(std::clamp(ui.group, 0, lklayout::kGroups - 1))];
    bool edited = false;   // a change to `lay`
    if (ui.shownGroup != ui.group || ui.shownLayout != L.current) { ui.selPage = 0; ui.selKnob = 0; ui.shownPage = -1; ui.shownGroup = ui.group; ui.shownLayout = L.current; ui.deleteArmed = false; ui.resetArmed = false; }
    ui.selPage = std::clamp(ui.selPage, 0, std::max(0, static_cast<int>(pages.size()) - 1));

    // ---- the ring ----
    {
        std::string ring;
        const std::vector<int> r = lklayout::Ring(lay, ui.group);
        for (size_t i = 0; i < r.size(); ++i) ring += (i ? "  >  " : "") + pages[static_cast<size_t>(r[i])].name;
        if (!r.empty()) ring += "  >  back to " + pages[static_cast<size_t>(r[0])].name;
        else ring = "every page hidden: the Launchkey uses STANDARD";
        const std::vector<int> fr = lklayout::FuncRing(lay, ui.group);
        ImGui::TextDisabled(fr.empty() ? "The arrows and FUNC go round the pages from top to bottom:" : "The arrows go round:");
        ImGui::SameLine();
        ImGui::TextColored(vis::kOnV, "%s", ring.c_str());
        if (!fr.empty()) {
            std::string f;
            for (size_t i = 0; i < fr.size(); ++i) f += (i ? "  >  " : "") + pages[static_cast<size_t>(fr[i])].name;
            ImGui::SameLine(0, 16); ImGui::TextDisabled("FUNC:"); ImGui::SameLine(); ImGui::TextColored(vis::kOnV, "%s  >  back", f.c_str());
        }
    }

    // names of the knob slots for this group
    const int nameTrack = ld::TrackOf(ui.group, selTrack);
    std::array<std::string, lklayout::kSlotCount> names;
    {
        SceneLock lock(app.sequencer.PatternMutex(), "KNOB PAGES");
        for (int s = 0; s < lklayout::kSlotCount; ++s) if (lklayout::ValidSlot(s)) names[static_cast<size_t>(s)] = lk::ReadKnob(app, nameTrack, s).name;
    }
    auto slotName = [&](int s) { return lklayout::ValidSlot(s) ? names[static_cast<size_t>(s)] : std::string("-"); };

    // ---- left: the pages ----
    const float pagesW = 820.0f, listH = 430.0f;
    ImGui::BeginChild("##lkpages", ImVec2(pagesW, listH), ImGuiChildFlags_Borders);
    const ImVec2 cellSz(74.0f, 44.0f);
    int movePage = -1, moveTo = -1, deletePage = -1;
    for (int p = 0; p < static_cast<int>(pages.size()); ++p) {
        lklayout::Page& pg = pages[static_cast<size_t>(p)];
        ImGui::PushID(p);
        ImGui::BeginGroup();
        ImGui::BeginDisabled(pg.hidden);
        char pn[16]; std::snprintf(pn, sizeof pn, "%s", pg.name.c_str());
        ImGui::SetNextItemWidth(108.0f);
        if (ImGui::InputText("##pn", pn, sizeof pn, ImGuiInputTextFlags_CharsUppercase)) { pg.name = lklayout::Clean(pn); edited = true; }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) Hint("The page's name on the Launchkey screen (top right of the 8-knob overview).");
        ImGui::Button("=##drag", ImVec2(22, 20));
        if (ImGui::BeginDragDropSource()) { ImGui::SetDragDropPayload("LKPAGE", &p, sizeof p); ImGui::Text("move %s", pg.name.c_str()); ImGui::EndDragDropSource(); }
        if (ImGui::IsItemHovered()) Hint("Drag the page up or down: FUNC goes round the pages in this order.");
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(p == 0);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) { movePage = p; moveTo = p - 1; }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(p + 1 >= static_cast<int>(pages.size()));
        if (ImGui::ArrowButton("##dn", ImGuiDir_Down)) { movePage = p; moveTo = p + 1; }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        if (ImGui::Button(pg.hidden ? "SHOW" : "HIDE", ImVec2(38, 20))) { pg.hidden = !pg.hidden; edited = true; }
        if (ImGui::IsItemHovered()) Hint("HIDE = the arrows skip this page (it stays here).");
        ImGui::SameLine(0, 2);
        if (ToggleButton("FUNC##fn", pg.func, ImVec2(38, 20))) { pg.func = !pg.func; edited = true; }   // FUNC's own ring (sem 2026-12-10)
        if (ImGui::IsItemHovered()) Hint("FUNC = this page goes in the FUNC button's own ring, not the arrows' one.\nFUNC: the arrows' page > FUNC pages top to bottom > back. No FUNC pages = FUNC goes round like the arrow down.");
        ImGui::EndGroup();
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKPAGE")) { movePage = *static_cast<const int*>(pl->Data); moveTo = p; }
            ImGui::EndDragDropTarget();
        }
        for (int k = 0; k < lklayout::kKnobs; ++k) {
            ImGui::SameLine(0, k == 0 ? 10.0f : 4.0f);
            const lklayout::Cell& c = pg.cells[static_cast<size_t>(k)];
            const bool sel = ui.selPage == p && ui.selKnob == k;
            const std::string shown = c.slot < 0 ? std::string("-") : (c.name.empty() ? slotName(c.slot) : c.name);
            char lbl[64]; std::snprintf(lbl, sizeof lbl, "%d\n%s###k%d", k + 1, shown.c_str(), k);
            ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(sel ? vis::kAccentDim : c.slot < 0 ? vis::kInset : vis::kCellHover));
            ImGui::BeginDisabled(pg.hidden);
            if (ImGui::Button(lbl, cellSz)) { ui.selPage = p; ui.selKnob = k; }
            ImGui::EndDisabled();
            ImGui::PopStyleColor();
            if (ImGui::BeginDragDropSource()) {
                const ld::CellRef r{p, k};
                ImGui::SetDragDropPayload("LKCELL", &r, sizeof r);
                ImGui::Text("knob %d: %s", k + 1, shown.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKCELL")) {
                    const ld::CellRef r = *static_cast<const ld::CellRef*>(pl->Data);
                    lklayout::Swap(pages, r.page, r.knob, p, k); edited = true; ui.selPage = p; ui.selKnob = k;
                }
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("LKSLOT")) {
                    lklayout::Assign(pg, k, *static_cast<const int*>(pl->Data)); edited = true; ui.selPage = p; ui.selKnob = k;
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left))
                Hint("Drag a job from the list onto a knob = it does that. Drag a knob onto another = they swap (also between pages).");
        }
        ImGui::SameLine(0, 6);
        if (ImGui::Button("X##del", ImVec2(22, cellSz.y))) deletePage = p;
        if (ImGui::IsItemHovered()) Hint("Deletes this page (the other pages stay).");
        ImGui::PopID();
    }
    if (movePage >= 0 && lklayout::MovePage(pages, movePage, moveTo)) { edited = true; if (ui.selPage == movePage) ui.selPage = moveTo; }
    if (deletePage >= 0 && pages.size() > 1) { pages.erase(pages.begin() + deletePage); edited = true; ui.selPage = 0; }
    ImGui::BeginDisabled(static_cast<int>(pages.size()) >= lklayout::kMaxPages);
    if (MiniButton("+ ADD PAGE", 110)) {
        lklayout::Page np; np.name = "PAGE " + std::to_string(pages.size() + 1);
        pages.push_back(np); edited = true; ui.selPage = static_cast<int>(pages.size()) - 1; ui.selKnob = 0;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("A new empty page at the bottom (up to 8). Fill it by dragging jobs onto its knobs.");
    ImGui::EndChild();

    // ---- middle: the jobs ----
    ImGui::SameLine(0, 10);
    const float libW = 200.0f;
    ImGui::BeginChild("##lklib", ImVec2(libW, listH), ImGuiChildFlags_Borders);
    for (const ld::Kind& kd : ld::Kinds()) {
        if (ui.group == 1 && (kd.slots[0] == 24 || kd.slots[0] == 26)) continue;   // the drums: no LFO, no chord
        if (!ld::GroupHas(ui.group, kd.slots[0])) continue;
        ImGui::Spacing(); ImGui::TextDisabled("%s", kd.title);
        for (int s : kd.slots) {
            if (!ld::GroupHas(ui.group, s)) continue;
            const std::string nm = slotName(s);
            if (nm.empty() || nm == "-") continue;
            int uses = 0; for (const auto& pg : pages) for (const auto& c : pg.cells) uses += c.slot == s;
            ImGui::PushID(s);
            char lbl[48]; std::snprintf(lbl, sizeof lbl, "%s%s", nm.c_str(), uses ? "  *" : "");
            if (ImGui::Selectable(lbl, false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                ui.selPage < static_cast<int>(pages.size())) { lklayout::Assign(pages[static_cast<size_t>(ui.selPage)], ui.selKnob, s); edited = true; }
            if (ImGui::BeginDragDropSource()) { ImGui::SetDragDropPayload("LKSLOT", &s, sizeof s); ImGui::Text("%s", nm.c_str()); ImGui::EndDragDropSource(); }
            if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) Hint("Drag onto a knob, or double-click = the chosen knob does it. * = already on a knob.");
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    // ---- right: the chosen knob ----
    ImGui::SameLine(0, 10);
    ImGui::BeginGroup();
    const float rightW = 200.0f;
    if (!pages.empty()) {
        lklayout::Page& pg = pages[static_cast<size_t>(ui.selPage)];
        lklayout::Cell& c = pg.cells[static_cast<size_t>(std::clamp(ui.selKnob, 0, lklayout::kKnobs - 1))];
        ImGui::TextColored(vis::kOnV, "%s  -  knob %d", pg.name.c_str(), ui.selKnob + 1);
        ImGui::TextDisabled("DOES");
        ImGui::SetNextItemWidth(rightW);
        if (ChoiceBegin("##does", c.slot < 0 ? "- (nothing)" : slotName(c.slot).c_str())) {
            if (ImGui::Selectable("- (nothing)", c.slot < 0)) { lklayout::Assign(pg, ui.selKnob, -1); edited = true; }
            for (const ld::Kind& kd : ld::Kinds()) {
                if (!ld::GroupHas(ui.group, kd.slots[0])) continue;
                ImGui::TextDisabled("%s", kd.title);
                for (int s : kd.slots) {
                    if (!ld::GroupHas(ui.group, s)) continue;
                    ImGui::PushID(s);
                    if (ImGui::Selectable(slotName(s).c_str(), c.slot == s)) { lklayout::Assign(pg, ui.selKnob, s); edited = true; }
                    ImGui::PopID();
                }
            }
            ChoiceEnd();
        }
        if (ui.shownPage != ui.selPage || ui.shownKnob != ui.selKnob || edited) {
            std::snprintf(ui.name, sizeof ui.name, "%s", c.name.c_str());
            ui.shownPage = ui.selPage; ui.shownKnob = ui.selKnob;
        }
        ImGui::TextDisabled("NAME ON THE SCREEN");
        ImGui::SetNextItemWidth(rightW);
        if (ImGui::InputTextWithHint("##kname", c.slot < 0 ? "-" : slotName(c.slot).c_str(), ui.name, lklayout::kNameMax + 1, ImGuiInputTextFlags_CharsUppercase)) {
            c.name = lklayout::Clean(ui.name);
            if (c.slot >= 0 && c.name == slotName(c.slot)) c.name.clear();
            edited = true;
        }
        if (ImGui::IsItemHovered()) Hint("Empty = its own name. Up to 12 letters; the 8-knob overview shows the first 5.");
        if (MiniButton("EMPTY THIS KNOB", rightW)) { lklayout::Assign(pg, ui.selKnob, -1); edited = true; }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rightW);
        ImGui::TextDisabled("Its picture: the SCREEN page (per job). Drag a job from the list onto a knob, or a knob onto another to swap them.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (MiniButton(ui.resetArmed ? "SURE? CLICK AGAIN" : "STANDARD PAGES", rightW)) {
            if (!ui.resetArmed) ui.resetArmed = true;
            else { pages = lklayout::StandardPages(ui.group); edited = true; ui.resetArmed = false; ui.selPage = 0; }
        }
        if (ImGui::IsItemHovered()) Hint("Puts this group's pages back to the program's own (a second click confirms).");
    }
    ImGui::EndGroup();

    if (edited && isStandard) addLayout(standard);   // the first change to STANDARD = a layout of the person's
    if (edited || changed) { ++g.version; ui.savePending = true; if (!edited) ui.resetArmed = false; }   // the Launchkey follows at once
    if (ui.savePending && !ImGui::IsAnyItemActive()) { g.dirty = true; ui.savePending = false; }    // saved when the typing stops
}

} // namespace t8::desktop
