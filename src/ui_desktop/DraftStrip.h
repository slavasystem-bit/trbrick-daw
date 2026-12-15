#pragma once
// C4 (audit UI-10, CODE-3): one "try -> keep" strip for both LABs. CHORD LAB and MIX LAB draw the same strip, in the same place (the
// title strip of the tool, between what the tool does and "Esc closes"), with the same words, sizes and colours:
//
//   [DRAFT · 3 CHANGES]  [A BEFORE|B DRAFT]  [KEEP IN SCENE 01]  [UNDO ALL]
//
// The panel says what its draft is (DraftStripView) and does what was pressed (DraftAct); the strip itself only draws and reports.
// A BEFORE / B DRAFT only change what is heard; KEEP writes the draft into the scene; UNDO ALL takes back everything done in the LAB
// since it was opened, a kept draft included. The explanations go to the info line (C5).
#include "imgui.h"
#include "InfoLine.h"
#include "LiveWidgets.h"
#include "Visual.h"
#include <algorithm>
#include <cstdio>

namespace t8::desktop {

enum class DraftAct { None, HearA, HearB, Keep, UndoAll };

struct DraftStripView {
    bool hasDraft = false;      // there is something to compare and keep
    bool canKeep = false;       // KEEP has something to write (a draft that is not empty)
    bool hearingA = false;      // A BEFORE is being heard now
    int changes = 0;            // the number shown in the chip (changes in the draft)
    int undoSteps = 0;          // what UNDO ALL would take back (0 = nothing)
    char keepWhere[24] = "SCENE 01";   // where KEEP writes: "SCENE 01", or "BRICK 3" when MIX LAB analyses a brick on TRACK
    const char* beforeIs = "";  // what A plays, for the info line ("the scene's own chords")
    const char* draftIs = "";   // what B plays ("the draft")
    const char* keepDoes = "";  // what KEEP does, one sentence
};

namespace draft_detail {
constexpr float kChipW = 150.0f, kAbW = 82.0f, kKeepW = 140.0f, kUndoW = 86.0f, kGap = 8.0f, kAbGap = 2.0f;
inline float W(float minW, const char* label) { return std::max(minW, ImGui::CalcTextSize(label).x + 16.0f); }
// An outlined button: the colour is in the text and the frame, the fill stays dark (KEEP amber, UNDO ALL red).
inline bool Outlined(const char* label, ImVec2 size, ImU32 col) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(vis::kCell));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vis::V4(vis::kCellHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, vis::V4(vis::kLineHi));
    const bool hit = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    return hit;
}
} // namespace draft_detail

// The width of the strip (the same in both LABs, so it sits in the same place).
inline float DraftStripWidth() {
    using namespace draft_detail;
    return kChipW + kGap + W(kAbW, "A BEFORE") + kAbGap + W(kAbW, "B DRAFT") + kGap + W(kKeepW, "KEEP IN SCENE 16") + kGap + W(kUndoW, "UNDO ALL");
}

// Draws the strip with its left edge at the cursor, on the current line. Returns what was pressed.
// gap / dangerGap: the room between the parts and before UNDO ALL (the touch layout keeps finger-size room, E3).
inline DraftAct DrawDraftStrip(const DraftStripView& v, float gap = draft_detail::kGap, float dangerGap = draft_detail::kGap) {
    using namespace draft_detail;
    DraftAct act = DraftAct::None;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetFrameHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID("draftStrip");

    // the chip: what the draft is now
    char chip[48];
    if (v.hasDraft) std::snprintf(chip, sizeof chip, "DRAFT \xC2\xB7 %d CHANGE%s", v.changes, v.changes == 1 ? "" : "S");
    else if (v.undoSteps > 0) std::snprintf(chip, sizeof chip, "KEPT IN %s", v.keepWhere);
    else std::snprintf(chip, sizeof chip, "NO DRAFT YET");
    {
        const ImVec2 a(p.x, p.y + 1.0f), b(p.x + kChipW, p.y + h - 1.0f);
        const bool lit = v.hasDraft || v.undoSteps > 0;
        if (lit) dl->AddRectFilled(a, b, vis::kAccentGlow, (b.y - a.y) * 0.5f);
        else dl->AddRect(a, b, vis::kLine, (b.y - a.y) * 0.5f);
        const ImVec2 ts = ImGui::CalcTextSize(chip);
        dl->AddText(ImVec2(a.x + (kChipW - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), lit ? vis::kAccentHi : vis::kTextDim, chip);
        ImGui::InvisibleButton("##draftChip", ImVec2(kChipW, h));
        if (ImGui::IsItemHovered()) {
            if (v.hasDraft) Hint("A draft with %d change%s. A BEFORE / B DRAFT compares it, KEEP writes it into the scene, UNDO ALL takes it back.", v.changes, v.changes == 1 ? "" : "s");
            else if (v.undoSteps > 0) Hint("Kept. UNDO ALL still takes back the %d change%s made since this LAB was opened.", v.undoSteps, v.undoSteps == 1 ? "" : "s");
            else Hint("Nothing is changed yet: your first change starts a draft. The scene stays as it is until you press KEEP.");
        }
    }

    // A / B: only what is heard changes
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(!v.hasDraft);
    if (ToggleButton("A BEFORE", v.hasDraft && v.hearingA, ImVec2(W(kAbW, "A BEFORE"), 0), ToggleTab()) && !v.hearingA) act = DraftAct::HearA;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        Hint(v.hasDraft ? "A BEFORE: hear %s. Nothing is written." : "A / B compares the draft with %s. There is no draft yet.", v.beforeIs);
    ImGui::SameLine(0, kAbGap);
    ImGui::BeginDisabled(!v.hasDraft);
    if (ToggleButton("B DRAFT", v.hasDraft && !v.hearingA, ImVec2(W(kAbW, "B DRAFT"), 0), ToggleTab()) && v.hearingA) act = DraftAct::HearB;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        Hint(v.hasDraft ? "B DRAFT: hear %s. A new change always goes into the draft." : "There is no draft yet: your first change starts one (B = %s).", v.draftIs);

    // KEEP
    ImGui::SameLine(0, gap);
    char keep[48]; std::snprintf(keep, sizeof keep, "KEEP IN %s###keep", v.keepWhere);
    ImGui::BeginDisabled(!v.canKeep);
    if (Outlined(keep, ImVec2(W(kKeepW, "KEEP IN SCENE 16"), 0), vis::kOn)) act = DraftAct::Keep;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        Hint(v.canKeep ? "%s One undo step; UNDO ALL still takes it back." : "Nothing to keep yet: make a change and a draft starts.", v.keepDoes);

    // UNDO ALL
    ImGui::SameLine(0, dangerGap);
    ImGui::BeginDisabled(v.undoSteps == 0 && !v.hasDraft);
    if (Outlined("UNDO ALL", ImVec2(W(kUndoW, "UNDO ALL"), 0), vis::kDanger)) act = DraftAct::UndoAll;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        Hint("Take back every change made in this LAB since it was opened, in this scene (%d step%s), a kept draft included. Copies into other scenes (APPLY TO ALL) stay; Cmd+Z takes those back.", v.undoSteps, v.undoSteps == 1 ? "" : "s");

    ImGui::PopID();
    return act;
}

} // namespace t8::desktop
