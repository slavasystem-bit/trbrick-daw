#pragma once
// The Launchkey screen editor (approved mockup mockups/launchkey_screen_editor/, 2026-12-07): the person changes what the
// Launchkey's screen shows, in Settings > MIDI Map... > SCREEN.
//
//   - the screen at rest (one per pad page: instruments, LIVE, scenes + chords): three text lines with words the program fills in
//     ({INSTRUMENT}, {BPM}, ...). An empty screen = the program's own text.
//   - each knob slot (the two knob pages, the EQ, Shift + knob 3 / 4): the name on the screen, the picture (AUTO = the program's
//     own curve, TEXT ONLY, BIG NUMBER, BAR, MY DRAWING = the person's 128 x 64 dots), how long a picture stays (a moment of N seconds, or until something else), and for
//     which instruments (all, synths, drums + sampler).
//   - while the window is open the chosen screen is shown on the device too (State::preview), so a change is seen at once.
//   - the person's, on this Mac, for every project: Library/launchkey_screens/screens.txt and knob_NN.pbm (a drawing, a plain
//     PBM picture any image program opens), all written safely.
//
// Rules here, no ImGui (t8_selftest tests them). Screen thread only. LaunchkeyDaw.h asks this file at three places: the rest text
// (Rest), the knob picture (Picture / NameFor) and how long a picture holds (HoldSeconds).
#include "app/LaunchkeyBitmap.h"
#include "core/FileSafety.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace t8::lkscreens {

constexpr int kRestPages = 3;    // the pad pages: instruments, LIVE mutes, scenes + chords
// The knob slots: two knob pages of 8, the EQ (16-23), LFO RATE / DEPTH (24, 25), ARP (26-31), the LFO page's knobs 3-8 (32-37),
// SONG (38-41) = lk's slot numbers; then the SEQ pad page's knobs (42-52: 8 of the step, 3 of the instrument with FUNC), which
// take only a name (their screen is the SEQ overview). 2026-12-09: every knob page is in the editor (sem).
// 53-68: the MORE jobs only a person's own knob page holds (master, delay, reverb, more synth knobs; sem 2026-12-09).
constexpr int kSeqSlot0 = 42, kSeqSlots = 11;
constexpr int kMoreSlot0 = kSeqSlot0 + kSeqSlots, kMoreSlots = 35;   // 86, 87 (the last): the ARP page's STEPS (format 25) and ROTATE (format 26)
constexpr int kSlots = kMoreSlot0 + kMoreSlots;
inline bool IsSeqSlot(int s) { return s >= kSeqSlot0 && s < kSeqSlot0 + kSeqSlots; }
inline bool IsMoreSlot(int s) { return s >= kMoreSlot0 && s < kSlots; }
// The program's own names of the SEQ knobs (the short names of the SEQ overview).
inline const char* SeqName(int i) {
    static const char* k[kSeqSlots] = {"TRK", "PAGE", "VEL", "ACC", "RTCH", "PROB", "COND", "TIE", "HUM", "SWNG", "LEN"};
    return k[std::clamp(i, 0, kSeqSlots - 1)];
}
constexpr int kLineMax = 16;     // letters on one line of the Launchkey's text screen
constexpr int kNameMax = 12;     // letters of a knob name on a picture's top line (the value needs the rest)

// The words the program fills in. In a line they are written {WORD}.
inline const std::vector<std::string>& TokenNames() {
    static const std::vector<std::string> k = {"INSTRUMENT", "ENGINE", "SCENE", "SCENE NAME", "KEY", "BPM", "BAR", "PLAY",
                                               "FILL", "RISER", "MUTED", "CHORD"};
    return k;
}
struct Tokens { std::array<std::string, 12> v; };   // in the order of TokenNames()

// The program's own rest screens written with the same words (what the editor shows before the person changes anything).
inline std::array<std::string, 3> StandardRest(int page) {
    if (page == 1) return {"LIVE  {MUTED} MUTED", "FILL {FILL}", "RISER {RISER}"};
    if (page == 2) return {"PADS: SCN+CHORD", "TOP  SCENE > {SCENE}", "LOW  CHORD > {CHORD}"};
    return {"{INSTRUMENT} {ENGINE}", "SCENE {SCENE} {SCENE NAME}", "{BPM} BPM {PLAY}"};
}

// Upper case, ASCII only (the screen has no Cyrillic: such a letter becomes ?), at most `max` letters.
inline std::string ScreenText(const std::string& in, size_t max) {
    std::string o;
    for (size_t i = 0; i < in.size() && o.size() < max; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c >= 0x80) {   // one ? for a whole UTF-8 letter
            o += '?';
            while (i + 1 < in.size() && (static_cast<unsigned char>(in[i + 1]) & 0xC0) == 0x80) ++i;
        } else if (c >= 0x20) {
            o += static_cast<char>(std::toupper(c));
        }
    }
    return o;
}

// A line with its words filled in. An unknown {WORD} stays as it is written.
inline std::string Expand(const std::string& line, const Tokens& t, size_t max = kLineMax) {
    std::string o;
    const auto& names = TokenNames();
    for (size_t i = 0; i < line.size();) {
        bool hit = false;
        if (line[i] == '{') {
            const size_t e = line.find('}', i);
            if (e != std::string::npos) {
                std::string w = ScreenText(line.substr(i + 1, e - i - 1), 32);
                for (size_t n = 0; n < names.size(); ++n)
                    if (w == names[n]) { o += t.v[n]; i = e + 1; hit = true; break; }
            }
        }
        if (!hit) o += line[i++];
    }
    return ScreenText(o, max);
}

enum class Pic : int { Auto = 0, Text, BigNumber, Bar, Drawing };
constexpr int kPicKinds = 5;
inline const char* PicName(Pic p) {
    switch (p) { case Pic::Text: return "TEXT ONLY"; case Pic::BigNumber: return "BIG NUMBER"; case Pic::Bar: return "BAR"; case Pic::Drawing: return "MY DRAWING"; default: return "AUTO"; }
}
enum class Group : int { All = 0, Synths, Drums };   // Synths = the synths and the chord; Drums = the six drums and the sampler
inline const char* GroupName(Group g) { return g == Group::Synths ? "SYNTHS" : g == Group::Drums ? "DRUMS + SAMPLER" : "ALL"; }

struct KnobScreen {
    std::string name;        // empty = the program's own name
    Pic pic = Pic::Auto;
    float hold = 0.0f;       // seconds a picture stays; 0 = until something else (the program's own way)
    Group group = Group::All;
    int drawMode = 0;        // MY DRAWING: 0 = the name and value on top, 1 = a value bar at the bottom, 2 = just the drawing
    bool Changed() const { return !name.empty() || pic != Pic::Auto || hold > 0.0f; }
    bool For(bool drumOrSampler) const { return group == Group::All || (group == Group::Drums) == drumOrSampler; }
};
struct RestScreen {
    std::array<std::string, 3> lines;   // all empty = the program's own text
    bool Changed() const { return !lines[0].empty() || !lines[1].empty() || !lines[2].empty(); }
};

class Screens {
public:
    std::array<RestScreen, kRestPages> rest{};
    std::array<KnobScreen, kSlots> knobs{};
    std::vector<lk::Bitmap> drawing = std::vector<lk::Bitmap>(kSlots);   // MY DRAWING of each knob slot (kept when another picture is chosen); on the heap: 69 x 8 KB

    int Count() const {
        int n = 0;
        for (const RestScreen& r : rest) if (r.Changed()) ++n;
        for (const KnobScreen& k : knobs) if (k.Changed()) ++n;
        return n;
    }
    void ResetAll() { rest = {}; knobs = {}; for (lk::Bitmap& b : drawing) b.Clear(); }

    // A drawing as a plain PBM (P1) picture, and back. A broken file gives an empty drawing.
    static std::string ToPbm(const lk::Bitmap& b) {
        std::string o = "P1\n# TR-Brick Launchkey drawing\n128 64\n";
        for (int y = 0; y < lk::kScreenH; ++y) {
            for (int x = 0; x < lk::kScreenW; ++x) o += b.Get(x, y) ? '1' : '0';
            o += '\n';
        }
        return o;
    }
    static lk::Bitmap FromPbm(const std::string& text) {
        lk::Bitmap b;
        std::string body;   // the digits after the header, comments dropped
        int fields = 0;     // P1, width, height
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            if (const size_t c = line.find('#'); c != std::string::npos) line.resize(c);
            std::istringstream ls(line);
            std::string tok;
            while (ls >> tok) {
                if (fields == 0) { if (tok != "P1") return b; ++fields; }
                else if (fields == 1) { if (tok != "128") return b; ++fields; }
                else if (fields == 2) { if (tok != "64") return b; ++fields; }
                else body += tok;
            }
        }
        for (size_t i = 0; i < body.size() && i < static_cast<size_t>(lk::kScreenW * lk::kScreenH); ++i)
            if (body[i] == '1') b.Set(static_cast<int>(i) % lk::kScreenW, static_cast<int>(i) / lk::kScreenW);
        return b;
    }
    static std::string DrawingPath(const std::string& dir, int slot) {
        char b[32];
        std::snprintf(b, sizeof b, "/knob_%02d.pbm", slot);
        return dir + b;
    }

    // ---- the file: a header line, then one tab-separated line per changed screen ----
    //   rest <page> <line1> <line2> <line3>
    //   knob <slot> <name> <pic> <hold> <group>
    std::string Serialize() const {
        std::string out = "# TR-Brick Launchkey screens (Settings > MIDI Map... > SCREEN). {WORD} = filled in by the program.\n";
        for (int p = 0; p < kRestPages; ++p) {
            const RestScreen& r = rest[static_cast<size_t>(p)];
            if (!r.Changed()) continue;
            out += "rest\t" + std::to_string(p) + "\t" + Clean(r.lines[0]) + "\t" + Clean(r.lines[1]) + "\t" + Clean(r.lines[2]) + "\n";
        }
        for (int s = 0; s < kSlots; ++s) {
            const KnobScreen& k = knobs[static_cast<size_t>(s)];
            if (!k.Changed()) continue;
            char hold[16];
            std::snprintf(hold, sizeof hold, "%.1f", static_cast<double>(k.hold));
            out += "knob\t" + std::to_string(s) + "\t" + Clean(k.name) + "\t" + std::to_string(static_cast<int>(k.pic)) + "\t" + hold + "\t" +
                   std::to_string(static_cast<int>(k.group)) + "\t" + std::to_string(k.drawMode) + "\n";
        }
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
            for (size_t a = 0;;) {
                const size_t t = line.find('\t', a);
                f.push_back(line.substr(a, t == std::string::npos ? std::string::npos : t - a));
                if (t == std::string::npos) break;
                a = t + 1;
            }
            if (f[0] == "rest" && f.size() >= 5) {
                const int p = std::atoi(f[1].c_str());
                if (p < 0 || p >= kRestPages) continue;
                for (int i = 0; i < 3; ++i) rest[static_cast<size_t>(p)].lines[static_cast<size_t>(i)] = ScreenText(f[static_cast<size_t>(2 + i)], 64);
            } else if (f[0] == "knob" && f.size() >= 6) {
                const int s = std::atoi(f[1].c_str());
                if (s < 0 || s >= kSlots) continue;
                KnobScreen& k = knobs[static_cast<size_t>(s)];
                k.name = ScreenText(f[2], kNameMax);
                k.pic = static_cast<Pic>(std::clamp(std::atoi(f[3].c_str()), 0, kPicKinds - 1));
                k.hold = std::clamp(static_cast<float>(std::atof(f[4].c_str())), 0.0f, 30.0f);
                k.group = static_cast<Group>(std::clamp(std::atoi(f[5].c_str()), 0, 2));
                k.drawMode = f.size() >= 7 ? std::clamp(std::atoi(f[6].c_str()), 0, 2) : 0;
            }
        }
    }
    // Library/launchkey_screens/screens.txt: a crash or a power cut leaves the old file or the new one, never half of it.
    bool Save(const std::string& dir) const {
        ::mkdir(dir.c_str(), 0755);
        bool ok = WriteSafely(dir + "/screens.txt", Serialize());
        for (int s = 0; s < kSlots; ++s) {   // a drawing per file; an empty one has none
            const lk::Bitmap& b = drawing[static_cast<size_t>(s)];
            if (b.Count() > 0) ok = WriteSafely(DrawingPath(dir, s), ToPbm(b)) && ok;
            else std::remove(DrawingPath(dir, s).c_str());
        }
        return ok;
    }
    bool Load(const std::string& dir) {
        std::ifstream f(dir + "/screens.txt", std::ios::binary);
        if (!f) { ResetAll(); return false; }
        std::stringstream ss; ss << f.rdbuf();
        Parse(ss.str());
        for (int s = 0; s < kSlots; ++s) {
            std::ifstream d(DrawingPath(dir, s), std::ios::binary);
            if (!d) continue;
            std::stringstream ds; ds << d.rdbuf();
            drawing[static_cast<size_t>(s)] = FromPbm(ds.str());
        }
        return true;
    }

private:
    // A crash or a power cut leaves the old file or the new one, never half of it.
    static bool WriteSafely(const std::string& path, const std::string& text) {
        const std::string tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f << text;
            f.flush();
            if (!f) return false;
        }
        FlushFileToDisk(tmp);
        if (std::rename(tmp.c_str(), path.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
        FlushDirOf(path);
        return true;
    }
    static std::string Clean(const std::string& s) {
        std::string o = s;
        for (char& c : o) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return o;
    }
};

// What the window wants to see on the device while it is open (LaunchkeyDaw::Update sends it).
struct Preview {
    bool on = false;
    bool knob = false;   // false = the rest screen of pad page `index`, true = the picture / text of knob slot `index`
    int index = 0;
    bool operator==(const Preview& o) const { return on == o.on && knob == o.knob && index == o.index; }
};

struct State {
    Screens screens;
    Preview preview;
    bool dirty = false;      // save at the end of the frame (main.cpp)
    int version = 0;         // +1 on every change: the device preview is sent again
};
inline State& G() { static State s; return s; }

// ---- the three places LaunchkeyDaw.h asks ----

// The rest screen of pad page `page`: the person's lines (filled in) instead of the program's, when they changed it.
inline void Rest(const State& g, int page, const Tokens& t, std::string& l1, std::string& l2, std::string& l3) {
    if (page < 0 || page >= kRestPages) return;
    const RestScreen& r = g.screens.rest[static_cast<size_t>(page)];
    if (!r.Changed()) return;
    l1 = Expand(r.lines[0], t); l2 = Expand(r.lines[1], t); l3 = Expand(r.lines[2], t);
}
// The name of knob slot `slot` on the screen (the person's, or `standard`).
inline std::string NameFor(const State& g, int slot, bool drumOrSampler, const std::string& standard) {
    if (slot < 0 || slot >= kSlots) return standard;
    const KnobScreen& k = g.screens.knobs[static_cast<size_t>(slot)];
    return (k.For(drumOrSampler) && !k.name.empty()) ? k.name : standard;
}
// Seconds the picture of knob `slot` stays, 0 = until something else.
inline float HoldSeconds(const State& g, int slot, bool drumOrSampler) {
    if (slot < 0 || slot >= kSlots) return 0.0f;
    const KnobScreen& k = g.screens.knobs[static_cast<size_t>(slot)];
    return k.For(drumOrSampler) ? k.hold : 0.0f;
}

// Big letters (each pixel of the 5x7 font as a `scale` x `scale` block).
inline void DrawBig(lk::Bitmap& bm, int x, int y, const std::string& s, int scale) {
    for (char c : s) {
        const uint8_t* gl = lk::Glyph(c);
        for (int r = 0; r < 7; ++r)
            for (int col = 0; col < 5; ++col)
                if (gl[r] & (0x10 >> col)) bm.Fill(x + col * scale, y + r * scale, x + col * scale + scale - 1, y + r * scale + scale - 1);
        x += lk::kCharW * scale;
    }
}
// The person's picture of knob `slot`: -1 = theirs is AUTO (the program draws its own, `name` on top), 0 = TEXT ONLY (no picture,
// the knob's text screen), 1 = drawn into `bm`.
inline int Picture(const State& g, int slot, bool drumOrSampler, const std::string& name, const std::string& text, float norm, lk::Bitmap& bm) {
    if (slot < 0 || slot >= kSlots) return -1;
    const KnobScreen& k = g.screens.knobs[static_cast<size_t>(slot)];
    if (!k.For(drumOrSampler) || k.pic == Pic::Auto) return -1;
    if (k.pic == Pic::Text) return 0;
    const std::string v = ScreenText(text, 14);
    if (k.pic == Pic::Drawing) {   // the person's dots; the value moves on top of them (the drawing itself stays still)
        bm = g.screens.drawing[static_cast<size_t>(slot)];
        if (k.drawMode == 0) {
            for (int y = 0; y < lk::kPicTop - 1; ++y) for (int x = 0; x < lk::kScreenW; ++x) bm.Put(x, y, false);
            lk::DrawHeader(bm, name, v);
        } else if (k.drawMode == 1) {
            for (int y = lk::kScreenH - 8; y < lk::kScreenH; ++y) for (int x = 0; x < lk::kScreenW; ++x) bm.Put(x, y, false);
            bm.Rect(0, lk::kScreenH - 7, lk::kScreenW - 1, lk::kScreenH - 1);
            const int w = static_cast<int>(std::clamp(norm, 0.0f, 1.0f) * (lk::kScreenW - 5));
            if (w > 0) bm.Fill(2, lk::kScreenH - 5, 2 + w, lk::kScreenH - 3);
        }
        return 1;
    }
    bm.Clear();
    if (k.pic == Pic::Bar) {
        lk::DrawHeader(bm, name, v);
        lk::DrawBar(bm, norm);
        return 1;
    }
    // BIG NUMBER: the name on top, the value as large as fits
    lk::DrawText(bm, 0, 0, name.substr(0, 21));
    std::string big = ScreenText(v, 10);
    int scale = 4;
    while (scale > 1 && lk::TextWidth(big) * scale > lk::kScreenW) --scale;
    const int w = lk::TextWidth(big) * scale, h = 7 * scale;
    DrawBig(bm, std::max(0, (lk::kScreenW - w) / 2), 12 + std::max(0, (52 - h) / 2), big, scale);
    return 1;
}

} // namespace t8::lkscreens
