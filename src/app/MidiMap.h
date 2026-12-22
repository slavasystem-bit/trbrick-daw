#pragma once
// MIDI LEARN (approved mockup mockups/midi_learn/, 2026-12-07): the person's own map of the Launchkey's knobs onto any knob of
// the program, so a new mapping needs no new version of the program.
//
//   - a learned knob is remembered by the program knob's KEY: "c:<id>" = a cell of the instrument block (it follows the selected
//     instrument, like the Launchkey's own FILTER knob), "v:<hex>" = any other value field (always the same one: MASTER FX, BPM...)
//   - turning a learned Launchkey knob only queues detents here; the knob of the program takes them the next time it is drawn,
//     through the same code a mouse drag goes through (ui_desktop/MidiLearn.h). A knob that is not on the screen is brought up
//     first (its tab, its tool, its instrument-block tab), so no parameter needs a second copy of its rules.
//   - the map is the person's, on this Mac, for every project: Library/midi_map.txt (one line per learned knob).
//
// No ImGui / SDL here, so the rules are tested by t8_selftest. Screen thread only.
#include "core/FileSafety.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace t8::midimap {

constexpr int kKnobs = 8;
constexpr int kLayers = 2;            // the Launchkey's two knob pages (an EQ / ARP layer joins when those modes do)
constexpr int kPads = 16;             // top row 0-7, bottom row 8-15
constexpr int kPadLayers = 3;         // the Launchkey's pad pages (pad arrows): instruments, LIVE mutes, scenes + chords
constexpr int kScreenNameMax = 8;     // the name on the Launchkey screen
constexpr double kGestureGap = 0.8;   // seconds: detents closer than this are one turn (one undo step), like the Launchkey's own knobs
constexpr double kPendingLife = 0.5;  // seconds a turn waits for its knob to come on the screen

// One learned Launchkey knob.
struct Binding {
    std::string key;        // the program's knob ("c:p:CUTOFF", "v:1a2b3c4d"); empty = the Launchkey's own default
    std::string label;      // its name where it was learned ("ENV AMT")
    std::string area;       // where it lives ("SOUND FILTER", "MASTER FX")
    std::string screen;     // the name on the Launchkey screen (upper-case ASCII, <= kScreenNameMax)
    int tab = 0;            // where to bring it up: the main tab (AppState::activeTab, 0 = leave it)
    int tool = 0;           // the open tool (AppState::Tool as int)
    std::string panelTab;   // the instrument block's tab ("FILTER"), empty = none
    bool button = false;    // a button of the program ("b:..."): a pad presses it (a knob turns a knob)
    bool Empty() const { return key.empty(); }
    bool FollowsInstrument() const { return key.rfind("c:", 0) == 0; }
};

// What the Launchkey screen can show: ASCII capitals, digits and a few marks, at most kScreenNameMax.
inline std::string ScreenName(const std::string& in) {
    std::string o;
    for (char c : in) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u >= 0x80 || u < 0x20) continue;
        o += static_cast<char>(std::toupper(u));
        if (static_cast<int>(o.size()) >= kScreenNameMax) break;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o.empty() ? std::string("KNOB") : o;
}

// "P3" = top pad 3, "P11" = bottom pad 3 (pads 9-16), "/L" = the LIVE pad page, "/S" = scenes.
inline std::string PadTag(int layer, int pad) {
    char b[32];
    std::snprintf(b, sizeof b, "P%d%s", pad + 1, layer == 1 ? "/L" : layer == 2 ? "/S" : "");
    return b;
}

// "K5" on the first knob page, "K5/2" on the second (the tag over a learned knob, the table, the info line).
inline std::string KnobTag(int layer, int knob) {
    char b[32];
    if (layer == 0) std::snprintf(b, sizeof b, "K%d", knob + 1);
    else std::snprintf(b, sizeof b, "K%d/%d", knob + 1, layer + 1);
    return b;
}

class Map {
public:
    Binding& AtPad(int layer, int pad) { return pads_[PadIdx(layer, pad)]; }
    const Binding& AtPad(int layer, int pad) const { return pads_[PadIdx(layer, pad)]; }
    Binding& At(int layer, int knob) { return knobs_[Idx(layer, knob)]; }
    const Binding& At(int layer, int knob) const { return knobs_[Idx(layer, knob)]; }

    // Learns: the Launchkey knob (layer, knob) now turns `b`. A program knob has one Launchkey knob: an older one lets it go.
    // Returns the name that knob had before ("" = the Launchkey's default), for the info line.
    std::string Bind(int layer, int knob, Binding b) {
        b.screen = ScreenName(b.screen.empty() ? b.label : b.screen);
        b.button = false;
        for (Binding& o : knobs_) if (!b.key.empty() && o.key == b.key) o = Binding{};
        Binding& slot = At(layer, knob);
        const std::string was = slot.label;
        slot = std::move(b);
        return was;
    }
    // A pad presses the button `b`; a button has one pad (an older one lets it go). Returns the old name of that pad.
    std::string BindPad(int layer, int pad, Binding b) {
        b.screen = ScreenName(b.screen.empty() ? b.label : b.screen);
        b.button = true;
        for (Binding& o : pads_) if (!b.key.empty() && o.key == b.key) o = Binding{};
        Binding& slot = AtPad(layer, pad);
        const std::string was = slot.label;
        slot = std::move(b);
        return was;
    }
    // Forgets every Launchkey knob or pad that works `key`. Returns how many.
    int Forget(const std::string& key) {
        int n = 0;
        for (Binding& o : knobs_) if (!key.empty() && o.key == key) { o = Binding{}; ++n; }
        for (Binding& o : pads_) if (!key.empty() && o.key == key) { o = Binding{}; ++n; }
        return n;
    }
    void Clear(int layer, int knob) { At(layer, knob) = Binding{}; }
    void ClearPad(int layer, int pad) { AtPad(layer, pad) = Binding{}; }
    void ResetAll() { for (Binding& o : knobs_) o = Binding{}; for (Binding& o : pads_) o = Binding{}; }
    bool FindPad(const std::string& key, int* layer, int* pad) const {
        for (int i = 0; i < kPadLayers * kPads; ++i)
            if (!key.empty() && pads_[static_cast<size_t>(i)].key == key) { *layer = i / kPads; *pad = i % kPads; return true; }
        return false;
    }
    // The learned knob or pad that works `key`, nullptr = none.
    const Binding* BindingOf(const std::string& key) const {
        int l = 0, k = 0;
        if (Find(key, &l, &k)) return &At(l, k);
        if (FindPad(key, &l, &k)) return &AtPad(l, k);
        return nullptr;
    }
    // The tag of the Launchkey knob or pad that works `key` ("K5", "P3/L"), "" = none.
    std::string TagOf(const std::string& key) const {
        int l = 0, k = 0;
        if (Find(key, &l, &k)) return KnobTag(l, k);
        if (FindPad(key, &l, &k)) return PadTag(l, k);
        return std::string();
    }
    // The Launchkey knob that turns `key`: true and (layer, knob) when there is one.
    bool Find(const std::string& key, int* layer, int* knob) const {
        for (int i = 0; i < kLayers * kKnobs; ++i)
            if (!key.empty() && knobs_[static_cast<size_t>(i)].key == key) { *layer = i / kKnobs; *knob = i % kKnobs; return true; }
        return false;
    }
    int Count() const { int n = 0; for (const Binding& o : knobs_) if (!o.Empty()) ++n; for (const Binding& o : pads_) if (!o.Empty()) ++n; return n; }

    // ---- the file: a header line, then one tab-separated line per learned knob ----
    //   knob|pad <layer> <index> <key> <label> <area> <screen> <tab> <tool> <panelTab>
    std::string Serialize() const {
        std::string out = "# TR-Brick MIDI map: Launchkey knobs and pads learned with MIDI MAP (Cmd+M). Settings > MIDI Map... resets them.\n";
        auto line = [&](const char* kind, int l, int k, const Binding& b) {
            out += std::string(kind) + "\t" + std::to_string(l) + "\t" + std::to_string(k) + "\t" + Clean(b.key) + "\t" + Clean(b.label) + "\t" +
                   Clean(b.area) + "\t" + Clean(b.screen) + "\t" + std::to_string(b.tab) + "\t" + std::to_string(b.tool) + "\t" +
                   Clean(b.panelTab) + "\n";
        };
        for (int l = 0; l < kLayers; ++l)
            for (int k = 0; k < kKnobs; ++k) if (!At(l, k).Empty()) line("knob", l, k, At(l, k));
        for (int l = 0; l < kPadLayers; ++l)
            for (int k = 0; k < kPads; ++k) if (!AtPad(l, k).Empty()) line("pad", l, k, AtPad(l, k));
        return out;
    }
    // Reads what Serialize wrote; a line it does not understand is skipped (a newer program's file still opens).
    void Parse(const std::string& text) {
        ResetAll();
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> f;
            size_t a = 0;
            for (;;) {
                const size_t t = line.find('\t', a);
                f.push_back(line.substr(a, t == std::string::npos ? std::string::npos : t - a));
                if (t == std::string::npos) break;
                a = t + 1;
            }
            if (f.size() < 10 || (f[0] != "knob" && f[0] != "pad")) continue;
            const bool pad = f[0] == "pad";
            const int l = std::atoi(f[1].c_str()), k = std::atoi(f[2].c_str());
            if (l < 0 || l >= (pad ? kPadLayers : kLayers) || k < 0 || k >= (pad ? kPads : kKnobs) || f[3].empty()) continue;
            Binding b;
            b.key = f[3]; b.label = f[4]; b.area = f[5]; b.screen = ScreenName(f[6].empty() ? f[4] : f[6]);
            b.tab = std::atoi(f[7].c_str()); b.tool = std::atoi(f[8].c_str()); b.panelTab = f[9];
            if (pad) BindPad(l, k, b); else Bind(l, k, b);
        }
    }
    // Writes the file so a crash or a power cut leaves the old one or the new one, never half of it.
    bool Save(const std::string& path) const {
        const std::string tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f << Serialize();
            f.flush();
            if (!f) return false;
        }
        FlushFileToDisk(tmp);
        if (std::rename(tmp.c_str(), path.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
        FlushDirOf(path);
        return true;
    }
    bool Load(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) { ResetAll(); return false; }
        std::stringstream ss; ss << f.rdbuf();
        Parse(ss.str());
        return true;
    }

private:
    static size_t Idx(int layer, int knob) {
        return static_cast<size_t>(std::clamp(layer, 0, kLayers - 1) * kKnobs + std::clamp(knob, 0, kKnobs - 1));
    }
    static size_t PadIdx(int layer, int pad) {
        return static_cast<size_t>(std::clamp(layer, 0, kPadLayers - 1) * kPads + std::clamp(pad, 0, kPads - 1));
    }
    static std::string Clean(const std::string& s) {   // no tab or line break inside a field
        std::string o = s;
        for (char& c : o) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return o;
    }
    std::array<Binding, kLayers * kKnobs> knobs_{};
    std::array<Binding, kPadLayers * kPads> pads_{};
};

// ---- learning and the turns in flight (the screen thread's state; ui_desktop/MidiLearn.h draws it) ----
struct Pending {
    std::string key;
    int detents = 0;
    bool newGesture = false;   // the first detents of a turn: the knob pushes one undo step
    double at = 0.0;           // when the first of these detents came
    bool brought = false;      // its tab / tool was already asked for
};

// What a program knob looked like the last time it was drawn (for the screen, the table and "is it on the screen?").
struct Seen {
    std::string key, label, text;
    int frame = -1000;
};

struct State {
    Map map;
    bool on = false;            // MIDI MAP mode (the header button, Cmd+M)
    Binding armed;              // the program knob clicked in MIDI MAP mode (or "Learn MIDI knob..."), waiting for a Launchkey knob
    bool armedOnce = false;     // armed from the right-click menu: one learn, then MIDI MAP stays off
    std::vector<Pending> pending;
    std::unordered_map<std::string, Seen> seen;   // by key (a few hundred knobs are drawn each frame: no linear search)
    int frame = 0;              // the screen's frame counter (Tick)
    double now = 0.0;
    std::string message;        // a new line for the info line / status (main shows it and clears it)
    bool dirty = false;         // the map changed: save it
    // the Launchkey screen: the learned knob last turned, and what its screen showed last
    int screenLayer = -1, screenKnob = -1;
    double screenAt = -100.0;
    std::string screenSent;
    // a short note for the Launchkey screen (MIDI LEARN, K5 LEARNED); main sends it and clears it
    std::string noteTitle, noteLine1, noteLine2;
    // where a turned knob should be brought up (the shell / instrument block read these, then clear them)
    int wantTab = 0, wantTool = -1;
    std::string wantPanelTab;
    bool wantFxSends = false;   // a Launchkey knob turned the delay, the reverb or DRIVE: MASTER FX shows that tab (touch)
    std::string wantPanelKey;                                          // the learned cell itself: the block knows the tab it is on now
    std::array<int, 8> dawSlots{{-1, -1, -1, -1, -1, -1, -1, -1}};     // the jobs the Launchkey's 8 knobs have now (LaunchkeyDaw.h), -1 = none for the instrument block

    // Called once per screen frame, before the panels draw.
    void Tick(double t) {
        ++frame; now = t;
        if (frame % 120 == 0)   // forget the knobs not drawn for a while (the list stays as long as the screens visited lately)
            for (auto it = seen.begin(); it != seen.end();) it = it->second.frame < frame - 120 ? seen.erase(it) : std::next(it);
        // a turn whose knob never came on the screen: say why, once
        for (size_t i = 0; i < pending.size();) {
            if (now - pending[i].at > kPendingLife) {
                const Seen* s = Find(pending[i].key);
                const Binding* b = map.BindingOf(pending[i].key);
                if (s == nullptr && b != nullptr)
                    message = map.TagOf(pending[i].key) + " " + b->label + (b->FollowsInstrument() ? ": THE SELECTED INSTRUMENT HAS NO SUCH KNOB" : ": NOT ON THE SCREEN NOW");
                pending.erase(pending.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }
    const Seen* Find(const std::string& key) const {
        const auto it = seen.find(key);
        return it != seen.end() && it->second.frame >= frame - 2 ? &it->second : nullptr;
    }
    // A program knob reports itself while it is drawn.
    void Saw(const std::string& key, const std::string& label, const std::string& text) {
        Seen& s = seen[key];
        s.key = key; s.label = label; s.text = text; s.frame = frame;
    }

    void Toggle() {
        on = !on; armed = Binding{}; armedOnce = false;
        if (on) Note("MIDI LEARN", "CLICK, TURN/PRESS", "");
        else message = "MIDI MAP OFF: " + std::to_string(map.Count()) + " LAUNCHKEY KNOB" + (map.Count() == 1 ? "" : "S") + " / PADS OF YOUR OWN";
    }
    void Arm(const Binding& b, bool once) { armed = b; armedOnce = once; }

    // A knob of the Launchkey turned (layer = its knob page). Returns true when MIDI LEARN took it: the Launchkey's own
    // default must then not run.
    bool Turn(int layer, int knob, int delta) {
        if (layer < 0 || layer >= kLayers || knob < 0 || knob >= kKnobs || delta == 0) return false;
        if (!armed.Empty() && armed.button) { message = armed.label + " IS A BUTTON: PRESS A PAD ON THE LAUNCHKEY"; return true; }
        if (!armed.Empty()) {   // learning: this knob now turns the armed one
            const std::string tag = KnobTag(layer, knob);
            const std::string was = map.Bind(layer, knob, armed);
            const Binding& b = map.At(layer, knob);
            message = tag + " NOW = " + b.label + (b.FollowsInstrument() ? " (EVERY INSTRUMENT THAT HAS IT)" : "") + (was.empty() || was == b.label ? "" : ". WAS " + was);
            Note(tag + " LEARNED", b.screen, b.FollowsInstrument() ? "SELECTED INSTR." : "ALWAYS THIS");
            dirty = true;
            armed = Binding{};
            if (armedOnce) { armedOnce = false; on = false; }
            return true;
        }
        if (on) { message = "MIDI MAP: FIRST CLICK A KNOB IN THE PROGRAM, THEN TURN A KNOB ON THE LAUNCHKEY"; return true; }
        const Binding& b = map.At(layer, knob);
        if (b.Empty()) return false;
        screenLayer = layer; screenKnob = knob; screenAt = now;
        Queue(b, delta, now - lastTurnAt_ > kGestureGap || lastTurnKey_ != b.key);
        lastTurnAt_ = now; lastTurnKey_ = b.key;
        return true;
    }
    // A pad of the Launchkey was pressed (layer = its pad page). Returns true when MIDI LEARN took it.
    bool Press(int layer, int pad) {
        if (layer < 0 || layer >= kPadLayers || pad < 0 || pad >= kPads) return false;
        if (!armed.Empty() && !armed.button) { message = armed.label + " IS A KNOB: TURN A KNOB ON THE LAUNCHKEY"; return true; }
        if (!armed.Empty()) {   // learning: this pad now presses the armed button
            const std::string tag = PadTag(layer, pad);
            const std::string was = map.BindPad(layer, pad, armed);
            const Binding& b = map.AtPad(layer, pad);
            message = tag + " NOW = " + b.label + (was.empty() || was == b.label ? "" : ". WAS " + was);
            Note(tag + " LEARNED", b.screen, "");
            dirty = true;
            armed = Binding{};
            if (armedOnce) { armedOnce = false; on = false; }
            return true;
        }
        if (on) { message = "MIDI MAP: FIRST CLICK A BUTTON IN THE PROGRAM, THEN PRESS A PAD ON THE LAUNCHKEY"; return true; }
        const Binding& b = map.AtPad(layer, pad);
        if (b.Empty()) return false;
        Queue(b, 1, true);
        Note(PadTag(layer, pad), b.screen, "");   // the Launchkey screen names what the pad pressed
        return true;
    }
    // The button `key` is drawn now: true once when a pad pressed it (the button then acts as if clicked).
    bool TakePress(const std::string& key) { bool ng = false; return TakeDetents(key, &ng) > 0; }

private:
    // A turn or press waits for its program knob / button; one not on the screen is brought up first.
    void Queue(const Binding& b, int amount, bool newGesture) {
        Pending* p = nullptr;
        for (Pending& q : pending) if (q.key == b.key) p = &q;
        if (p == nullptr) {
            pending.push_back(Pending{b.key, 0, false, now, false});
            p = &pending.back();
        }
        if (newGesture) p->newGesture = true;
        p->detents += amount;
        p->at = std::max(p->at, now - kPendingLife * 0.5);   // keeps waiting while the knob keeps turning
        if (Find(b.key) == nullptr && !p->brought) {   // not on the screen: bring it up
            p->brought = true;
            wantTab = b.tab; wantTool = b.tool; wantPanelTab = b.panelTab; wantPanelKey = b.panelTab.empty() ? std::string() : b.key;
        }
    }

public:
    // The program knob `key` is drawn now: the detents waiting for it (0 = none); `*newGesture` = push one undo step first.
    int TakeDetents(const std::string& key, bool* newGesture) {
        for (size_t i = 0; i < pending.size(); ++i)
            if (pending[i].key == key) {
                const int d = pending[i].detents;
                *newGesture = pending[i].newGesture;
                pending.erase(pending.begin() + static_cast<long>(i));
                return d;
            }
        *newGesture = false;
        return 0;
    }
    void Note(const std::string& title, const std::string& l1, const std::string& l2) { noteTitle = title; noteLine1 = l1; noteLine2 = l2; }

private:
    double lastTurnAt_ = -100.0;
    std::string lastTurnKey_;
};

inline State& G() { static State s; return s; }

} // namespace t8::midimap
