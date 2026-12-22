#pragma once
// The person's own knob pages for the Launchkey (approved mockup mockups/launchkey_knob_layout/, sem 2026-12-09): which pages FUNC
// goes round, in which order (top to bottom), what each of the 8 knobs does there and its name on the screen. A few layouts
// (MY LIVE, ...), each with its own pages for the synths + chord, the drums and the sampler (their knobs differ). STANDARD = the
// program's own ring (no layout chosen): nothing here is used then.
//
// A knob is a knob slot of LaunchkeyDaw (lk:: slot numbers, the same as the screen editor's): 0-7 KNOBS 1, 8-15 KNOBS 2, 16-23 EQ,
// 24 / 25 LFO RATE / DEPTH, 26-31 ARP, 32-37 the LFO page's knobs 3-8, 38-41 SONG, 53-68 MORE (master, delay, reverb, more synth
// knobs; 42-52 are the SEQ pad page's knobs, never on a knob page). -1 = an empty knob.
//
// Rules here, no ImGui (t8_selftest tests them). Screen thread only. Saved on this Mac for every project:
// Library/launchkey_layouts.txt (written safely, like the screen editor's file).
#include "core/FileSafety.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace t8::lklayout {

constexpr int kGroups = 4;        // 0 synths + chord, 1 the six drums, 2 the sampler, 3 SAMPLES: the browser's knobs (sem 2026-12-11)
constexpr int kMaxPages = 8;
constexpr int kMaxLayouts = 8;
constexpr int kKnobs = 8;
constexpr int kBaseSlots = 42;    // = lkscreens::kSeqSlot0: the knob slots of the program's own pages
constexpr int kMoreSlot0 = 53, kMoreSlots = 35;   // = lkscreens::kMoreSlot0 / kMoreSlots
constexpr int kSlotCount = kMoreSlot0 + kMoreSlots;   // slot numbers below this; ValidSlot says which a page can hold
inline bool ValidSlot(int s) { return (s >= 0 && s < kBaseSlots) || (s >= kMoreSlot0 && s < kSlotCount); }
constexpr int kNameMax = 12;      // letters of a knob or page name

inline const char* GroupName(int g) { return g == 1 ? "DRUMS" : g == 2 ? "SAMPLER" : g == 3 ? "SAMPLES" : "SYNTHS + CHORD"; }
// The SAMPLES browser's knob jobs (MORE slots, = lk::kMoreSlot0 + kMoreBrFiles ...): FILES, TYPE, SOURCE; then the sample's MODE,
// ROOT, START, LENGTH, DIRECTION (approved mockup launchkey_samples_pages, sem 2026-12-11).
constexpr int kBrowseSlot0 = kMoreSlot0 + 25, kSampleSlot0 = kMoreSlot0 + 28;

struct Cell {
    int slot = -1;        // -1 = empty
    std::string name;     // empty = the program's / the screen editor's name
    bool operator==(const Cell& o) const { return slot == o.slot && name == o.name; }
};
struct Page {
    std::string name;
    bool hidden = false;  // the arrows / FUNC skip it
    bool func = false;    // a FUNC page (sem 2026-12-10): in FUNC's own ring, not in the arrows' one
    std::array<Cell, kKnobs> cells{};
    bool operator==(const Page& o) const { return name == o.name && hidden == o.hidden && func == o.func && cells == o.cells; }
};
// ---- the person's own pad pages (approved mockup mockups/launchkey_pad_layout/, sem 2026-12-09): the pages ▲ / ▼ go round, top
// to bottom; 16 pads each (0-7 the top row, 8-15 the bottom one), each pad a job. A SEQ page is the step sequencer, whole. The same
// pads for every instrument. A layout with no pad pages uses the program's own (INSTRUMENTS, LIVE, SCENES, SEQ).
constexpr int kPads = 16;
constexpr int kMaxPadPages = 8;
constexpr int kPadColours = 8;    // a pad's own colour 1..8 (0 = AUTO): red, orange, yellow, green, blue, purple, pink, white
enum class PadKind : uint8_t {
    None, Select, Mute, Solo,     // arg = the instrument (0..11, CHORD 2 = 11)
    Scene, Chords,                // arg = the scene 0..15 / the chord scene 0..7
    RecMidi, Lfo, PresetList, NextSound, Fill, NextFill, Riser, NextRiser, Stutter, Drop, PlayStop, Undo, Redo, Apply,
    KnobPage,                     // arg = the knob page in the FUNC ring (0..7)
    LayoutPick,                   // arg = the layout (0..7)
    // the SAMPLES page (sem 2026-12-11): the browser's HEAR, AUTO, TAKE, FAVOURITE, CLOSE; the sample's SLICES, FIT TO, LAY OUT
    BrowseHear, BrowseAuto, BrowseTake, BrowseFav, BrowseClose, Slices, FitTo, LayOut,
    Count
};
inline bool PadHasArg(PadKind k) { return k == PadKind::Select || k == PadKind::Mute || k == PadKind::Solo || k == PadKind::Scene || k == PadKind::Chords || k == PadKind::KnobPage || k == PadKind::LayoutPick; }
inline int PadArgCount(PadKind k) {
    switch (k) {
        case PadKind::Select: case PadKind::Mute: case PadKind::Solo: return kNumTracks;
        case PadKind::Scene: return 16;
        case PadKind::Chords: case PadKind::KnobPage: case PadKind::LayoutPick: return 8;
        default: return 1;
    }
}
// HOLD makes sense for these (on while the pad is held); the rest act on the press.
inline bool PadCanHold(PadKind k) { return k == PadKind::Stutter || k == PadKind::Drop || k == PadKind::Mute || k == PadKind::Solo || k == PadKind::Lfo; }
struct Pad {
    PadKind kind = PadKind::None;
    int arg = 0;
    std::string name;     // empty = the program's name
    bool hold = false;    // HOLD: on while held (PadCanHold), else TOGGLE / a press
    int colour = 0;       // 0 = AUTO, 1..kPadColours
    bool operator==(const Pad& o) const { return kind == o.kind && arg == o.arg && name == o.name && hold == o.hold && colour == o.colour; }
};
struct PadPage {
    std::string name;
    bool hidden = false;  // ▲ / ▼ skip it
    bool seq = false;     // the SEQ page: 16 steps of the selected instrument (its pads are not jobs)
    bool samples = false; // the SAMPLES page: the pads while the browser is open (▶ above FUNC), not in the ▲ / ▼ ring
    std::array<Pad, kPads> pads{};
    bool operator==(const PadPage& o) const { return name == o.name && hidden == o.hidden && seq == o.seq && samples == o.samples && pads == o.pads; }
};
inline Pad MakePad(PadKind k, int arg = 0) { Pad p; p.kind = k; p.arg = PadHasArg(k) ? std::clamp(arg, 0, PadArgCount(k) - 1) : 0; return p; }
// The program's own pad pages as jobs (what the first change starts from): the instruments (6 drums on top, 6 more below; top 8 the
// preset list, bottom 8 the next sound, top 7 / bottom 7 free - sem 2026-12-21), LIVE (mutes; choose fill, FILL; choose riser, RISER), SCENES (1-8
// on top, chords 1-8 below), SEQ.
inline std::vector<PadPage> StandardPadPages() {
    std::vector<PadPage> v(4);
    v[0].name = "INSTRUMENTS"; v[1].name = "LIVE"; v[2].name = "SCENES"; v[3].name = "SEQ"; v[3].seq = true;
    for (int i = 0; i < 6; ++i) { v[0].pads[static_cast<size_t>(i)] = MakePad(PadKind::Select, i); v[1].pads[static_cast<size_t>(i)] = MakePad(PadKind::Mute, i); }
    for (int i = 0; i < 6; ++i) {   // BASS, SYNTH 2, SYNTH 3, CHORD, CHORD 2, SAMPLER: the screen's order (kTrackOrder)
        v[0].pads[static_cast<size_t>(8 + i)] = MakePad(PadKind::Select, kTrackOrder[6 + i]); v[1].pads[static_cast<size_t>(8 + i)] = MakePad(PadKind::Mute, kTrackOrder[6 + i]);
    }
    v[0].pads[7] = MakePad(PadKind::PresetList); v[0].pads[15] = MakePad(PadKind::NextSound);
    v[1].pads[6] = MakePad(PadKind::NextFill); v[1].pads[7] = MakePad(PadKind::Fill); v[1].pads[14] = MakePad(PadKind::NextRiser); v[1].pads[15] = MakePad(PadKind::Riser);
    for (int i = 0; i < 8; ++i) { v[2].pads[static_cast<size_t>(i)] = MakePad(PadKind::Scene, i); v[2].pads[static_cast<size_t>(8 + i)] = MakePad(PadKind::Chords, i); }
    return v;
}
inline std::vector<int> PadRing(const std::vector<PadPage>& pages) {
    std::vector<int> r;
    for (size_t i = 0; i < pages.size(); ++i) if (!pages[i].hidden && !pages[i].samples) r.push_back(static_cast<int>(i));
    return r;
}
// The program's own SAMPLES page (approved mockup): top SLICES, FIT TO, LAY OUT ... CLOSE on 8; bottom HEAR, AUTO, TAKE, FAVOURITE.
inline PadPage StandardSamplesPage() {
    PadPage p; p.name = "SAMPLES"; p.samples = true;
    p.pads[0] = MakePad(PadKind::Slices); p.pads[1] = MakePad(PadKind::FitTo); p.pads[2] = MakePad(PadKind::LayOut); p.pads[7] = MakePad(PadKind::BrowseClose);
    p.pads[8] = MakePad(PadKind::BrowseHear); p.pads[9] = MakePad(PadKind::BrowseAuto); p.pads[10] = MakePad(PadKind::BrowseTake); p.pads[11] = MakePad(PadKind::BrowseFav);
    return p;
}
// The SAMPLES page in use: the person's (the first one), else the program's own.
inline const PadPage* SamplesPage(const std::vector<PadPage>& pages) {
    for (const PadPage& p : pages) if (p.samples) return &p;
    return nullptr;
}
inline void AssignPad(PadPage& p, int pad, PadKind kind, int arg) {
    if (pad < 0 || pad >= kPads || static_cast<int>(kind) >= static_cast<int>(PadKind::Count)) return;
    const int colour = p.pads[static_cast<size_t>(pad)].colour;
    p.pads[static_cast<size_t>(pad)] = MakePad(kind, arg);
    p.pads[static_cast<size_t>(pad)].colour = colour;   // a new job keeps the pad's colour
}
inline void SwapPads(std::vector<PadPage>& pages, int pageA, int padA, int pageB, int padB) {
    const int n = static_cast<int>(pages.size());
    if (pageA < 0 || pageA >= n || pageB < 0 || pageB >= n || padA < 0 || padA >= kPads || padB < 0 || padB >= kPads) return;
    if (pages[static_cast<size_t>(pageA)].seq || pages[static_cast<size_t>(pageB)].seq) return;
    std::swap(pages[static_cast<size_t>(pageA)].pads[static_cast<size_t>(padA)], pages[static_cast<size_t>(pageB)].pads[static_cast<size_t>(padB)]);
}

struct Layout {
    std::string name;
    std::array<std::vector<Page>, kGroups> groups;
    std::vector<PadPage> padPages;   // empty = the program's own pad pages
};

// Upper case ASCII, no tabs, at most `max` letters (the screen has no Cyrillic: such a letter becomes ?).
inline std::string Clean(const std::string& in, size_t max = kNameMax) {
    std::string o;
    for (size_t i = 0; i < in.size() && o.size() < max; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c >= 0x80) { o += '?'; while (i + 1 < in.size() && (static_cast<unsigned char>(in[i + 1]) & 0xC0) == 0x80) ++i; }
        else if (c >= 0x20 && c != '|' && c != ',') o += static_cast<char>(std::toupper(c));
    }
    return o;
}

// The program's own ring as pages (what a new layout starts from): KNOBS 1, KNOBS 2, EQ, LFO (not the drums), ARP (synths + chord:
// the chord's play mode), SONG.
inline std::vector<Page> StandardPages(int group) {
    std::vector<Page> v;
    auto page = [&](const char* name, std::array<int, kKnobs> slots) {
        Page p; p.name = name;
        for (int i = 0; i < kKnobs; ++i) p.cells[static_cast<size_t>(i)].slot = slots[static_cast<size_t>(i)];
        v.push_back(p);
    };
    if (group == 3) {   // the browser: FILES, TYPE, SOURCE, MODE, ROOT, START, LENGTH, DIRECTION
        page("SAMPLES", {kBrowseSlot0, kBrowseSlot0 + 1, kBrowseSlot0 + 2, kSampleSlot0, kSampleSlot0 + 1, kSampleSlot0 + 2, kSampleSlot0 + 3, kSampleSlot0 + 4});
        return v;
    }
    page("KNOBS 1", {0, 1, 2, 3, 4, 5, 6, 7});
    page("KNOBS 2", {8, 9, 10, 11, 12, 13, 14, 15});
    page("EQ", {16, 17, 18, 19, 20, 21, 22, 23});
    if (group != 1) page("LFO", {24, 25, 32, 33, 34, 35, 36, 37});
    if (group == 0) page("ARP", {26, 27, 28, 29, 30, 31, -1, -1});
    page("SONG", {38, 39, 40, 41, -1, -1, -1, -1});
    return v;
}
inline Layout NewLayout(const std::string& name) {
    Layout l; l.name = Clean(name);
    for (int g = 0; g < kGroups; ++g) l.groups[static_cast<size_t>(g)] = StandardPages(g);
    return l;
}

// The pages FUNC goes round (indexes into the group's pages, top to bottom, hidden ones left out).
inline std::vector<int> Ring(const Layout& l, int group) {
    std::vector<int> r;
    const auto& pages = l.groups[static_cast<size_t>(std::clamp(group, 0, kGroups - 1))];
    for (size_t i = 0; i < pages.size(); ++i) if (!pages[i].hidden && !pages[i].func) r.push_back(static_cast<int>(i));
    return r;
}
// The pages FUNC goes round (sem 2026-12-10: other knobs than the arrows'), top to bottom, hidden ones left out.
inline std::vector<int> FuncRing(const Layout& l, int group) {
    std::vector<int> r;
    const auto& pages = l.groups[static_cast<size_t>(std::clamp(group, 0, kGroups - 1))];
    for (size_t i = 0; i < pages.size(); ++i) if (!pages[i].hidden && pages[i].func) r.push_back(static_cast<int>(i));
    return r;
}

// Edits (the window): a knob taken from the list, two knobs swapped (also between pages), a page moved up / down.
inline void Assign(Page& p, int knob, int slot) {
    if (knob < 0 || knob >= kKnobs) return;
    Cell& c = p.cells[static_cast<size_t>(knob)];
    c.slot = ValidSlot(slot) ? slot : -1;
    c.name.clear();   // a new job: the program's name until the person types one
}
inline void Swap(std::vector<Page>& pages, int pageA, int knobA, int pageB, int knobB) {
    const int n = static_cast<int>(pages.size());
    if (pageA < 0 || pageA >= n || pageB < 0 || pageB >= n || knobA < 0 || knobA >= kKnobs || knobB < 0 || knobB >= kKnobs) return;
    std::swap(pages[static_cast<size_t>(pageA)].cells[static_cast<size_t>(knobA)], pages[static_cast<size_t>(pageB)].cells[static_cast<size_t>(knobB)]);
}
template <class P> inline bool MovePage(std::vector<P>& pages, int from, int to) {
    const int n = static_cast<int>(pages.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
    P p = pages[static_cast<size_t>(from)];
    pages.erase(pages.begin() + from);
    pages.insert(pages.begin() + to, p);
    return true;
}

struct Layouts {
    std::vector<Layout> list;
    int current = -1;   // -1 = STANDARD (the program's own ring)
    // sem 2026-12-21 (approved mockup launchkey_op1_style, op1_style_4knobs): only knobs 1-4 turn the page (its 8 knobs as two halves
    // of 4, FUNC / the arrows step through the halves), knob 8 = the selected instrument's volume, knobs 5-7 do nothing: what the
    // hardware groovebox will have (4 encoders + VOL). Off = all 8 knobs as before.
    bool fourKnobs = false;   // read from the file: no line = on (sem's choice); no file = on (main.cpp)

    bool Active() const { return current >= 0 && current < static_cast<int>(list.size()); }
    const Layout* Cur() const { return Active() ? &list[static_cast<size_t>(current)] : nullptr; }
    Layout* Cur() { return Active() ? &list[static_cast<size_t>(current)] : nullptr; }

    //   current <n>
    //   knobs4 <1 / 0>   (no line = 1)
    //   layout <name>
    //   page <group> <hidden: 1 hidden, 2 a FUNC page> <name> <slot,slot,...x8> <name|name|...x8>     (tab separated)
    //   padpage <hidden> <seq: 1 SEQ, 2 SAMPLES> <name>
    //   pad <0..15> <kind> <arg> <hold> <colour> <name>                         (only pads with a job or a colour)
    std::string Serialize() const {
        std::ostringstream o;
        o << "# TR-Brick Launchkey knob pages (Settings > MIDI Map... > KNOB PAGES)\n";
        o << "current\t" << current << "\n";
        o << "knobs4\t" << (fourKnobs ? 1 : 0) << "\n";
        for (const Layout& l : list) {
            o << "layout\t" << (l.name.empty() ? std::string("LAYOUT") : l.name) << "\n";   // never an empty field (review of #126)
            for (int g = 0; g < kGroups; ++g)
                for (const Page& p : l.groups[static_cast<size_t>(g)]) {
                    o << "page\t" << g << "\t" << (p.func ? 2 : p.hidden ? 1 : 0) << "\t" << p.name << "\t";
                    for (int i = 0; i < kKnobs; ++i) o << (i ? "," : "") << p.cells[static_cast<size_t>(i)].slot;
                    o << "\t";
                    for (int i = 0; i < kKnobs; ++i) o << (i ? "|" : "") << p.cells[static_cast<size_t>(i)].name;
                    o << "\n";
                }
            for (const PadPage& pp : l.padPages) {
                o << "padpage\t" << (pp.hidden ? 1 : 0) << "\t" << (pp.seq ? 1 : pp.samples ? 2 : 0) << "\t" << pp.name << "\n";   // 2 = the SAMPLES page
                if (pp.seq) continue;
                for (int i = 0; i < kPads; ++i) {
                    const Pad& pd = pp.pads[static_cast<size_t>(i)];
                    if (pd.kind == PadKind::None && pd.colour == 0) continue;
                    o << "pad\t" << i << "\t" << static_cast<int>(pd.kind) << "\t" << pd.arg << "\t" << (pd.hold ? 1 : 0) << "\t" << pd.colour << "\t" << pd.name << "\n";
                }
            }
        }
        return o.str();
    }
    // CHORD 2 (sem, 2026-12-14): pad pages copied from the program's own before CHORD 2 had a pad keep their bottom row of instruments
    // (BASS .. SAMPLER on pads 1-5, pad 6 free, or CHORD 2 on pad 6) - that row becomes BASS .. CHORD, CHORD 2, SAMPLER like the
    // program's own. A row the person changed in any other way is left alone.
    static void MoveChord2Pad(PadPage& pp) {
        for (PadKind k : {PadKind::Select, PadKind::Mute, PadKind::Solo}) {
            bool row = true;
            for (int i = 0; i < 5; ++i) { const Pad& p = pp.pads[static_cast<size_t>(8 + i)]; if (p.kind != k || p.arg != 6 + i) row = false; }
            const Pad six = pp.pads[13];
            const bool instr = six.kind == PadKind::Select || six.kind == PadKind::Mute || six.kind == PadKind::Solo;
            if (!row || (instr && !(six.kind == k && six.arg == kChord2TrackIndex))) continue;
            // sem 2026-12-21: another job on pad 6 (his LIVE page had DROP there) moves out of the way instead of keeping CHORD 2 off the
            // page: to a free pad (bottom 7 / 8 first, then top 7 / 8, then any), else in place of NEXT RISER, else of NEXT FILL.
            if (six.kind != PadKind::None && !instr) {
                int to = -1;
                for (int i : {14, 15, 6, 7}) if (to < 0 && pp.pads[static_cast<size_t>(i)].kind == PadKind::None) to = i;
                for (int i = 0; i < kPads && to < 0; ++i) if (i != 13 && pp.pads[static_cast<size_t>(i)].kind == PadKind::None) to = i;
                for (PadKind r : {PadKind::NextRiser, PadKind::NextFill})
                    for (int i = 0; i < kPads && to < 0; ++i) if (pp.pads[static_cast<size_t>(i)].kind == r) to = i;
                if (to < 0) continue;   // a full page with nothing to give up: left alone
                pp.pads[static_cast<size_t>(to)] = six;
                pp.pads[13] = Pad();
            }
            // Each instrument keeps its pad's colour / name: the sampler's goes with it to pad 6, CHORD 2's (if it had pad 6) to pad 5.
            const Pad smp = pp.pads[12];
            Pad c2 = pp.pads[13].kind == k ? pp.pads[13] : MakePad(k, kChord2TrackIndex);
            c2.arg = kChord2TrackIndex;
            pp.pads[12] = c2; pp.pads[13] = smp;
        }
    }
    // sem 2026-12-21: pages copied from the program's own while top 7 / 8 were REC MIDI / LFO and bottom 7 the preset list (all four
    // pads 7 / 8 still exactly so) become like the program's own now: top 8 the preset list, top 7 and bottom 7 free. The preset
    // list pad keeps its colour / name. A page changed there in any way is left alone.
    static void MovePresetListPad(PadPage& pp) {
        if (pp.seq || pp.samples) return;
        const Pad &rec = pp.pads[6], &lfo = pp.pads[7], &list = pp.pads[14], &next = pp.pads[15];
        if (rec.kind != PadKind::RecMidi || lfo.kind != PadKind::Lfo || list.kind != PadKind::PresetList || next.kind != PadKind::NextSound) return;
        const Pad moved = list;
        pp.pads[6] = Pad(); pp.pads[14] = Pad(); pp.pads[7] = moved;
    }
    void Parse(const std::string& text) {
        list.clear(); current = -1; fourKnobs = true;
        std::istringstream in(text);
        std::string line;
        int cur = -1;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f;
            { std::string x; std::istringstream ls(line); while (std::getline(ls, x, '\t')) f.push_back(x); }
            if (f.empty()) continue;
            if (f[0] == "current" && f.size() >= 2) cur = std::atoi(f[1].c_str());
            else if (f[0] == "knobs4" && f.size() >= 2) fourKnobs = f[1] != "0";
            else if (f[0] == "layout" && static_cast<int>(list.size()) < kMaxLayouts) {
                Layout l; l.name = f.size() >= 2 ? Clean(f[1]) : std::string();
                if (l.name.empty()) l.name = "LAYOUT";
                list.push_back(l);
            }
            else if (f[0] == "page" && f.size() >= 5 && !list.empty()) {
                const int g = std::atoi(f[1].c_str());
                if (g < 0 || g >= kGroups) continue;
                auto& pages = list.back().groups[static_cast<size_t>(g)];
                if (static_cast<int>(pages.size()) >= kMaxPages) continue;
                Page p; p.hidden = f[2] == "1"; p.func = f[2] == "2"; p.name = Clean(f[3]);   // 2 = a FUNC page
                { std::string x; std::istringstream ss(f[4]); int i = 0;
                  while (std::getline(ss, x, ',') && i < kKnobs) { const int s = std::atoi(x.c_str()); p.cells[static_cast<size_t>(i++)].slot = ValidSlot(s) ? s : -1; } }
                if (f.size() >= 6) { std::string x; std::istringstream ss(f[5]); int i = 0;
                  while (std::getline(ss, x, '|') && i < kKnobs) p.cells[static_cast<size_t>(i++)].name = Clean(x); }
                pages.push_back(p);
            }
            else if (f[0] == "padpage" && f.size() >= 3 && !list.empty() && static_cast<int>(list.back().padPages.size()) < kMaxPadPages) {
                PadPage pp; pp.hidden = f[1] == "1"; pp.seq = f[2] == "1"; pp.samples = f[2] == "2"; pp.name = f.size() >= 4 ? Clean(f[3]) : std::string();
                list.back().padPages.push_back(pp);
            }
            else if (f[0] == "pad" && f.size() >= 6 && !list.empty() && !list.back().padPages.empty()) {
                PadPage& pp = list.back().padPages.back();
                const int i = std::atoi(f[1].c_str()), kind = std::atoi(f[2].c_str());
                if (pp.seq || i < 0 || i >= kPads || kind < 0 || kind >= static_cast<int>(PadKind::Count)) continue;
                Pad pd = MakePad(static_cast<PadKind>(kind), std::atoi(f[3].c_str()));
                pd.hold = f[4] == "1" && PadCanHold(pd.kind);
                pd.colour = std::clamp(std::atoi(f[5].c_str()), 0, kPadColours);
                if (f.size() >= 7) pd.name = Clean(f[6]);
                pp.pads[static_cast<size_t>(i)] = pd;
            }
        }
        for (Layout& l : list)   // a group with no pages (an old or broken file) gets the program's own
            for (int g = 0; g < kGroups; ++g) if (l.groups[static_cast<size_t>(g)].empty()) l.groups[static_cast<size_t>(g)] = StandardPages(g);
        for (Layout& l : list) for (PadPage& pp : l.padPages) { MoveChord2Pad(pp); MovePresetListPad(pp); }
        current = cur >= 0 && cur < static_cast<int>(list.size()) ? cur : -1;
    }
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
        if (!f) { list.clear(); current = -1; return false; }
        std::stringstream ss; ss << f.rdbuf();
        Parse(ss.str());
        return true;
    }
};

struct State {
    Layouts layouts;
    bool dirty = false;   // saved by the main loop
    int version = 0;      // bumped on every change: the Launchkey draws its screen again
};
inline State& G() { static State s; return s; }

} // namespace t8::lklayout
