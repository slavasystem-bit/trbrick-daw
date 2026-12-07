#pragma once
// MIDI LEARN on the screen (approved mockup mockups/midi_learn/): the program knobs report themselves here while they are
// drawn (ParamCell, ValueField), so every knob of the program can be learned and turned from the Launchkey with no list of
// parameters of its own. The rules (the map, the turns in flight) are in app/MidiMap.h.
//
//   MIDI MAP mode (the header button, Cmd+M): every learnable knob is tinted blue, a learned one carries its Launchkey tag
//   (K5, K5/2 = the second knob page); a click arms a knob (amber), the next Launchkey knob turned is then bound to it.
//   Delete forgets the armed knob's Launchkey knob, Esc or Cmd+M leave the mode. Right-click on a knob (outside the mode):
//   Learn MIDI knob... / Forget MIDI knob.
#include "imgui.h"
#include "Visual.h"
#include "app/MidiMap.h"
#include <cstdio>
#include <string>

namespace t8::desktop::midilearn {

// Where the knobs drawn now live (set by the shell each frame and by the panels around their knobs).
struct Ctx {
    int tab = 0, tool = 0;           // AppState::activeTab / tool this frame
    std::string area = "LIVE";       // "MASTER FX", "MIX LAB"... (the shell), "SOUND" (the instrument block)
    std::string panelTab;            // the instrument block's tab being drawn ("FILTER"), "" = no tab
    std::string nextLabel;           // a name for the next ValueField (KnobColumn's caption)
    std::string nextKey;             // a key for the next ParamCell (a synth patch cell: by its name, not its row)
    // the right-click menu
    bool openMenu = false;
    midimap::Binding menu;
};
inline Ctx& C() { static Ctx c; return c; }

inline bool On() { return midimap::G().on; }
inline void NextLabel(const char* l) { C().nextLabel = l ? l : ""; }
inline void NextKey(const std::string& k) { C().nextKey = k; }

// An instrument-block tab name as the Binding keeps it.
inline void SetPanelTab(const char* t) { C().panelTab = t ? t : ""; }

// The program knob just submitted (its InvisibleButton is the last item) reports itself. `key` "c:..." = an instrument-block cell,
// "v:..." = a value field. `continuous`: a knob or a bar (the right-click menu is offered on those; a list cell keeps its own
// right-click = back). Returns the detents a Launchkey knob turned for it since the last frame (0 = none); `*newGesture` = the
// first ones of a turn (the caller pushes one undo step, like a mouse drag that starts).
inline int Item(const std::string& key, const std::string& label, const std::string& valueText, bool continuous, bool* newGesture,
                bool rightClickMenu = true) {
    midimap::State& g = midimap::G();
    Ctx& c = C();
    *newGesture = false;
    g.Saw(key, label, valueText);
    const bool cell = key.rfind("c:", 0) == 0;
    auto binding = [&]() {
        midimap::Binding nb;
        nb.key = key; nb.label = label;
        nb.area = cell ? (c.panelTab.empty() ? std::string("SOUND") : "SOUND " + c.panelTab) : c.area;
        nb.tab = c.tab;
        nb.tool = cell ? 0 : c.tool;   // an instrument cell lives in the instrument block, whatever tool was open
        nb.panelTab = cell ? c.panelTab : std::string();
        return nb;
    };
    if (g.on) {
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            g.Arm(binding(), false);
            g.message = "MIDI MAP: " + label + " IS WAITING - TURN A KNOB ON THE LAUNCHKEY";
        }
        return 0;
    }
    if (rightClickMenu && continuous && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        c.openMenu = true;
        c.menu = binding();
    }
    return g.TakeDetents(key, newGesture);
}

// Drawn over the knob [a, b] after the knob itself: in MIDI MAP mode the blue tint (amber = armed) and the Launchkey tag of a
// learned knob; outside it, the amber frame of a knob armed from the right-click menu.
inline void Overlay(const std::string& key, ImVec2 a, ImVec2 b) {
    const midimap::State& g = midimap::G();
    const bool armed = !g.armed.Empty() && g.armed.key == key;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!g.on) {
        if (armed) dl->AddRect(a, b, vis::kAccent, 5.0f, 0, 2.0f);
        return;
    }
    int layer = 0, knob = 0;
    const bool bound = g.map.Find(key, &layer, &knob);
    dl->AddRectFilled(a, b, armed ? vis::kArmedTint : vis::kLearnTint, 5.0f);
    dl->AddRect(a, b, armed ? vis::kAccent : vis::kLearnLine, 5.0f, 0, armed ? 2.0f : 1.0f);
    if (bound || armed) {   // the Launchkey tag at the top right
        const std::string tag = armed ? std::string("...") : midimap::KnobTag(layer, knob);
        const float fs = vis::kMinTextPt;
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, 1000.0f, 0.0f, tag.c_str());
        const ImVec2 t0(b.x - ts.x - 6.0f, a.y - ts.y * 0.6f), t1(b.x, a.y + ts.y * 0.4f + 2.0f);   // half above the knob: the caption stays readable
        dl->AddRectFilled(t0, t1, armed ? vis::kAccent : vis::kLearn, 3.0f);
        dl->AddText(ImGui::GetFont(), fs, ImVec2(t0.x + 3.0f, t0.y + 1.0f), vis::kLearnInk, tag.c_str());
    }
}

// The key of a value field: its ImGui id (the same every launch for the same field in the same place).
inline std::string FieldKey(ImGuiID id) { char b[16]; std::snprintf(b, sizeof b, "v:%08x", static_cast<unsigned>(id)); return b; }

// The name of a value field that has no caption of its own: KnobColumn's caption, else its id without the ## ("bpm" -> "BPM").
inline std::string FieldLabel(const char* id) {
    Ctx& c = C();
    std::string l;
    if (!c.nextLabel.empty()) { l = c.nextLabel; c.nextLabel.clear(); return l; }
    for (const char* p = id; *p; ++p) if (*p != '#') l += static_cast<char>(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    return l.size() >= 2 ? l : std::string("VALUE");
}

// The info line while MIDI MAP is on (the shell calls it before the line is drawn).
inline std::string ModeText() {
    const midimap::State& g = midimap::G();
    if (!g.armed.Empty()) return "MIDI MAP: " + g.armed.label + " is waiting: turn a knob on the Launchkey   Delete: forget its knob   Esc or Cmd+M: done";
    return "MIDI MAP: click any blue knob, then turn a knob on the Launchkey   Esc or Cmd+M: done   Settings > MIDI Map...: the whole map";
}

// The right-click menu of a knob (the shell draws it once per frame, so its popup id is the shell's own).
inline void DrawMenu() {
    Ctx& c = C();
    midimap::State& g = midimap::G();
    if (c.openMenu) { ImGui::OpenPopup("##midilearnmenu"); c.openMenu = false; }
    if (ImGui::BeginPopup("##midilearnmenu")) {
        ImGui::TextDisabled("%s", c.menu.label.c_str());
        if (ImGui::Selectable("Learn MIDI knob...")) {
            g.Arm(c.menu, true);
            g.message = c.menu.label + " IS WAITING - TURN A KNOB ON THE LAUNCHKEY";
        }
        int l = 0, k = 0;
        if (g.map.Find(c.menu.key, &l, &k)) {
            const std::string f = "Forget MIDI knob (" + midimap::KnobTag(l, k) + ")";
            if (ImGui::Selectable(f.c_str())) {
                g.map.Forget(c.menu.key); g.dirty = true;
                g.message = midimap::KnobTag(l, k) + " IS THE LAUNCHKEY'S OWN KNOB AGAIN";
            }
        }
        ImGui::EndPopup();
    }
}

} // namespace t8::desktop::midilearn
