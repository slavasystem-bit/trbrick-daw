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

constexpr int kGroups = 3;        // 0 synths + chord, 1 the six drums, 2 the sampler
constexpr int kMaxPages = 8;
constexpr int kMaxLayouts = 8;
constexpr int kKnobs = 8;
constexpr int kBaseSlots = 42;    // = lkscreens::kSeqSlot0: the knob slots of the program's own pages
constexpr int kMoreSlot0 = 53, kMoreSlots = 16;   // = lkscreens::kMoreSlot0 / kMoreSlots
constexpr int kSlotCount = kMoreSlot0 + kMoreSlots;   // slot numbers below this; ValidSlot says which a page can hold
inline bool ValidSlot(int s) { return (s >= 0 && s < kBaseSlots) || (s >= kMoreSlot0 && s < kSlotCount); }
constexpr int kNameMax = 12;      // letters of a knob or page name

inline const char* GroupName(int g) { return g == 1 ? "DRUMS" : g == 2 ? "SAMPLER" : "SYNTHS + CHORD"; }

struct Cell {
    int slot = -1;        // -1 = empty
    std::string name;     // empty = the program's / the screen editor's name
    bool operator==(const Cell& o) const { return slot == o.slot && name == o.name; }
};
struct Page {
    std::string name;
    bool hidden = false;  // FUNC skips it
    std::array<Cell, kKnobs> cells{};
    bool operator==(const Page& o) const { return name == o.name && hidden == o.hidden && cells == o.cells; }
};
struct Layout {
    std::string name;
    std::array<std::vector<Page>, kGroups> groups;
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
    for (size_t i = 0; i < pages.size(); ++i) if (!pages[i].hidden) r.push_back(static_cast<int>(i));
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
inline bool MovePage(std::vector<Page>& pages, int from, int to) {
    const int n = static_cast<int>(pages.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
    Page p = pages[static_cast<size_t>(from)];
    pages.erase(pages.begin() + from);
    pages.insert(pages.begin() + to, p);
    return true;
}

struct Layouts {
    std::vector<Layout> list;
    int current = -1;   // -1 = STANDARD (the program's own ring)

    bool Active() const { return current >= 0 && current < static_cast<int>(list.size()); }
    const Layout* Cur() const { return Active() ? &list[static_cast<size_t>(current)] : nullptr; }
    Layout* Cur() { return Active() ? &list[static_cast<size_t>(current)] : nullptr; }

    //   current <n>
    //   layout <name>
    //   page <group> <hidden> <name> <slot,slot,...x8> <name|name|...x8>     (tab separated)
    std::string Serialize() const {
        std::ostringstream o;
        o << "# TR-Brick Launchkey knob pages (Settings > MIDI Map... > KNOB PAGES)\n";
        o << "current\t" << current << "\n";
        for (const Layout& l : list) {
            o << "layout\t" << (l.name.empty() ? std::string("LAYOUT") : l.name) << "\n";   // never an empty field (review of #126)
            for (int g = 0; g < kGroups; ++g)
                for (const Page& p : l.groups[static_cast<size_t>(g)]) {
                    o << "page\t" << g << "\t" << (p.hidden ? 1 : 0) << "\t" << p.name << "\t";
                    for (int i = 0; i < kKnobs; ++i) o << (i ? "," : "") << p.cells[static_cast<size_t>(i)].slot;
                    o << "\t";
                    for (int i = 0; i < kKnobs; ++i) o << (i ? "|" : "") << p.cells[static_cast<size_t>(i)].name;
                    o << "\n";
                }
        }
        return o.str();
    }
    void Parse(const std::string& text) {
        list.clear(); current = -1;
        std::istringstream in(text);
        std::string line;
        int cur = -1;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f;
            { std::string x; std::istringstream ls(line); while (std::getline(ls, x, '\t')) f.push_back(x); }
            if (f.empty()) continue;
            if (f[0] == "current" && f.size() >= 2) cur = std::atoi(f[1].c_str());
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
                Page p; p.hidden = f[2] == "1"; p.name = Clean(f[3]);
                { std::string x; std::istringstream ss(f[4]); int i = 0;
                  while (std::getline(ss, x, ',') && i < kKnobs) { const int s = std::atoi(x.c_str()); p.cells[static_cast<size_t>(i++)].slot = ValidSlot(s) ? s : -1; } }
                if (f.size() >= 6) { std::string x; std::istringstream ss(f[5]); int i = 0;
                  while (std::getline(ss, x, '|') && i < kKnobs) p.cells[static_cast<size_t>(i++)].name = Clean(x); }
                pages.push_back(p);
            }
        }
        for (Layout& l : list)   // a group with no pages (an old or broken file) gets the program's own
            for (int g = 0; g < kGroups; ++g) if (l.groups[static_cast<size_t>(g)].empty()) l.groups[static_cast<size_t>(g)] = StandardPages(g);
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
