#include "BottomPanel.h"
#include "core/Scales.h"
#include "Visual.h"
#include "LiveWidgets.h"
#include "ValueField.h"
#include "MixerSync.h"
#include "InstrumentSwitches.h"
#include "core/DrumBreaks.h"
#include "core/DrumPatterns.h"
#include "core/KitInfo.h"
#include "imgui.h"
#include "core/UserDirs.h"
#include "InfoLine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <random>
#include <string>
#include <utility>

namespace t8::desktop {

namespace {


void VSep() {
    ImGui::SameLine(0, 8);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetContentRegionAvail().y;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y), ImVec2(p.x, p.y + h), vis::kLine, 1.0f);
    ImGui::SameLine(0, 18);
}

// category of a typical beat by its name (the list has no category field)
const char* BeatCategory(const std::string& n) {
    static const char* const house[] = {"FOUR ON THE FLOOR", "HOUSE", "DEEP HOUSE", "TECH HOUSE"};
    static const char* const techno[] = {"TECHNO", "MINIMAL TECHNO", "ACID TECHNO", "DUB TECHNO", "INDUSTRIAL TECHNO", "EBM"};
    static const char* const electro[] = {"ELECTRO", "ELECTRO FUNK"};
    static const char* const breaks[] = {"BREAKS", "AMEN", "BREAKBEAT", "JUNGLE", "DRUM AND BASS", "DUBSTEP", "UK GARAGE"};
    static const char* const hiphop[] = {"HIP HOP", "TRAP", "BOOM BAP", "LO-FI HIP HOP"};
    for (const char* k : house) if (n == k) return "HOUSE";
    for (const char* k : techno) if (n == k) return "TECHNO";
    for (const char* k : electro) if (n == k) return "ELECTRO";
    for (const char* k : breaks) if (n == k) return "BREAKS";
    for (const char* k : hiphop) if (n == k) return "HIP HOP";
    return "GROOVE";   // disco, funk, afrobeat, reggaeton
}

} // namespace

void BottomPanel::Draw(AppState& app) {
    ImGui::PushID("BottomPanel");
    {   // LIVE-5: own name, so the XRUN hint tells these rows from the browser windows
        SceneLock lock(app.sequencer.PatternMutex(), "RANDOM / LIVE ROWS");
        DrawRandomKit(app);
        VSep();
        DrawLive(app);
    }
    DrawBrowsers(app);
    ImGui::PopID();
}

void BottomPanel::DrawTouch(AppState& app, int& page) {
    ImGui::PushID("BottomPanel");   // the same ids as Draw
    {   // a learned Launchkey pad whose button is on the other page brings that page up (MIDI LEARN); CHORDS is the only one of RANDOM / KIT
        midimap::State& mg = midimap::G();
        const bool wasDrawn = touchDrawnAt_ == mg.frame - 1;
        touchDrawnAt_ = mg.frame;
        ImGui::PushID("drums");
        const std::string chords = midilearn::ButtonKey(ImGui::GetID("CHORDS"));
        ImGui::PopID();
        for (const midimap::Pending& q : mg.pending) {
            const midimap::Binding* b = mg.map.BindingOf(q.key);
            if (!wasDrawn || b == nullptr || !b->button || b->area != "PERFORM" || mg.Find(q.key) != nullptr) continue;
            page = q.key == chords ? 1 : 0;
        }
    }
    {
        const std::string area = std::exchange(midilearn::C().area, std::string("PERFORM"));   // where a button learned here lives
        SceneLock lock(app.sequencer.PatternMutex(), "RANDOM / LIVE ROWS");
        if (page == 1) DrawRandomKit(app, true); else DrawLiveTouch(app);
        midilearn::C().area = area;
    }
    DrawBrowsers(app);
    ImGui::PopID();
}

// v44.26: the kit browser (and the audition) belong to every screen that has a KIT picker, not only to LIVE: the SOUND view of a drum
// on TRACK asks for it with app.kitBrowserRequest too. Called once per frame by whichever screen is shown.
void BottomPanel::DrawBrowsers(AppState& app) {
    // LIVE-5 (Mac measurement after #53: the screen held the sound 39 ms, named BROWSERS): the SAMPLES list is built here, before
    // the scene lock. Building it walks the whole library (thousands of names, genre / tag guesses, sorting) and lists samples/ on
    // disk; it reads only this thread's caches and names in the project, which only this thread changes.
    sampleBrowser_.Prepare(app);
    SceneLock lock(app.sequencer.PatternMutex(), "BROWSERS");
    ImGui::PushID("BottomPanelBrowsers");
    if (app.kitBrowserRequest) { app.kitBrowserRequest = false; OpenKitBrowser(app); }
    if (app.libraryBrowserRequest != AppState::LibTarget::None) { const auto t = app.libraryBrowserRequest; app.libraryBrowserRequest = AppState::LibTarget::None; OpenLibraryBrowser(app, t, app.libraryBrowserBrick); }
    if (app.kitAuditionRequest) { app.kitAuditionRequest = false; auditionKit_.clear(); ScheduleKitAudition(); }
    RunKitAudition(app);
    {   // the two big browser windows (they are modal popups, so they are drawn once per frame outside any group)
        const auto& kits = app.KitFolders();
        const std::string& curFolder = app.TrackKitFolder(app.project.currentPattern, app.seqCursorTrack);   // a drum with a kit of its own browses that kit
        int curKit = -1;
        for (size_t i = 0; i < kits.size(); ++i) if (kits[i] == curFolder) curKit = static_cast<int>(i);
        kitBrowser_.Draw(curKit,
            // One rule for every list of sounds (sem 2026-12-22, mockup one_look_controls): the first click puts the sound on (silently, one
            // Undo step), a double-click or Return the same and closes. Beats and styles write notes, so there a click only selects.
            [&](const ListBrowser::Item& it) { if (it.id != curKit && it.id >= 0 && it.id < static_cast<int>(kits.size())) LoadKit(app, kits[static_cast<size_t>(it.id)]); },
            [&](const ListBrowser::Item& it) { if (it.id != curKit && it.id >= 0 && it.id < static_cast<int>(kits.size())) LoadKit(app, kits[static_cast<size_t>(it.id)]); },
            [&](const ListBrowser::Item& it) {   // HEAR: the short phrase from the SELECTED kit, without loading it
                if (it.id < 0 || it.id >= static_cast<int>(kits.size())) return;
                const std::string& k = kits[static_cast<size_t>(it.id)];
                auditionKit_ = k == app.TrackKitFolder(app.project.currentPattern, app.seqCursorTrack) ? std::string() : k;
                auditionKitAsked_ = ImGui::GetTime();
                if (!auditionKit_.empty()) (void)app.KitBank(auditionKit_);   // starts reading it (loader thread)
                ScheduleKitAudition();
            });
        beatBrowser_.Draw(app.rndGenreIndex,
            [&](const ListBrowser::Item& it) { app.rndGenreIndex = it.id; },
            [&](const ListBrowser::Item& it) { app.rndGenreIndex = it.id; ApplyBeat(app, it.id); });
        sampleBrowser_.Draw(app);
        styleBrowser_.Draw(app.styleIndex,
            [&](const ListBrowser::Item& it) { app.styleIndex = it.id; },
            [&](const ListBrowser::Item& it) { app.styleIndex = it.id; app.ApplyStyle(it.id); });
    }
    ImGui::PopID();
}

void BottomPanel::LoadKit(AppState& app, const std::string& kitPath) { app.LoadKitFolder(kitPath); }

void BottomPanel::ScheduleKitAudition() {
    // kick, hat, snare, hat, kick, open hat, snare: short enough to judge a kit, long enough to hear its character
    const double t = ImGui::GetTime();
    audition_.clear();
    static const struct { double dt; int slot; float v; } seq[] = {
        {0.00, static_cast<int>(DrumSlot::Kick), 1.0f}, {0.28, static_cast<int>(DrumSlot::ClosedHat), 0.8f}, {0.42, static_cast<int>(DrumSlot::Snare), 1.0f},
        {0.56, static_cast<int>(DrumSlot::ClosedHat), 0.8f}, {0.70, static_cast<int>(DrumSlot::Kick), 1.0f}, {0.84, static_cast<int>(DrumSlot::OpenHat), 0.8f},
        {0.98, static_cast<int>(DrumSlot::Snare), 1.0f}};
    for (const auto& h : seq) audition_.push_back({t + h.dt, h.slot, h.v});
}

void BottomPanel::RunKitAudition(AppState& app) {
    if (audition_.empty()) return;
    const double now = ImGui::GetTime();
    DrumKit::BankPtr bank;
    if (!auditionKit_.empty()) {   // C4b: another kit than the sounding one: wait for its bank (at most 3 s), then play from it
        bank = app.KitBank(auditionKit_);
        if (!bank) {
            if (now - auditionKitAsked_ > 3.0) { audition_.clear(); app.SetStatus("COULD NOT READ THAT KIT IN TIME"); return; }
            const double shift = ImGui::GetIO().DeltaTime;
            for (auto& h : audition_) h.at += shift;   // the phrase starts when the kit is there
            return;
        }
    }
    for (size_t i = 0; i < audition_.size();) {
        if (audition_[i].at <= now) {
            if (bank) {
                const auto& v = bank->variants[static_cast<size_t>(std::clamp(audition_[i].slot, 0, kNumDrumTracks - 1))];
                if (!v.empty() && v[0] && v[0]->frames() >= 2) {
                    auto sd = std::make_shared<SampleData>();
                    sd->data = v[0]->data; sd->channels = std::clamp(v[0]->channels, 1, 2); sd->sampleRate = v[0]->sampleRate;
                    auditionKeep_.push_back(sd);
                    while (auditionKeep_.size() > 16) auditionKeep_.erase(auditionKeep_.begin());
                    app.engine.AuditionSample(sd, 0.8f * audition_[i].vel);
                }
            } else {
                DrumVoiceParams p;
                app.engine.TriggerDrum(static_cast<DrumSlot>(audition_[i].slot), audition_[i].vel, 0, p);
            }
            audition_.erase(audition_.begin() + static_cast<long>(i));
        } else ++i;
    }
}

void BottomPanel::OpenKitBrowser(AppState& app) {
    ListBrowser::Config cfg;
    cfg.title = "DRUM KITS";
    cfg.categories = {"CLASSIC", "ELECTRONIC", "HARD", "GROOVE", "MY KITS"};
    cfg.tags = {"SUB", "PUNCHY", "DRIVEN", "DISTORTED", "LONG", "SHORT", "CRUSHED"};
    cfg.favFile = userdirs::FavoritesDir() + "/favorites_kits.txt";
    cfg.footer = "click = put it on the drums   HEAR / Space = listen   Enter / double-click = put on, close";
    cfg.liveSelect = false;   // the arrow keys only move the selection
    std::vector<ListBrowser::Item> items;
    const auto& kits = app.KitFolders();
    int cur = -1;
    for (size_t i = 0; i < kits.size(); ++i) {
        ListBrowser::Item it; it.id = static_cast<int>(i);
        it.name = kits[i].rfind("kits/", 0) == 0 ? kits[i].substr(5) : kits[i];
        const KitInfo* ki = FindKitInfo(it.name);
        it.category = ki ? ki->category : "MY KITS";
        if (ki) it.tags = ki->tags;
        it.favKey = it.name;
        items.push_back(std::move(it));
        if (kits[i] == app.TrackKitFolder(app.project.currentPattern, app.seqCursorTrack)) cur = static_cast<int>(i);
    }
    kitBrowser_.Open(cfg, std::move(items), cur);
}

void BottomPanel::OpenLibraryBrowser(AppState& app, AppState::LibTarget target, int brick) {
    sampleBrowser_.Open(app, target, brick);   // C4b: the one SAMPLES browser
}

void BottomPanel::OpenBeatBrowser(AppState& app) {
    ListBrowser::Config cfg;
    cfg.title = "TYPICAL BEATS";
    cfg.categories = {"HOUSE", "TECHNO", "ELECTRO", "BREAKS", "HIP HOP", "GROOVE", "MY BEATS"};
    cfg.tags = {"4/4", "BROKEN", "SWING", "BUSY", "SPARSE", "LONG"};
    cfg.favFile = userdirs::FavoritesDir() + "/favorites_beats.txt";
    cfg.footer = "click = select   Enter / double-click = apply to the drum tracks, a LONG one also lengthens the scene (Undo brings it all back)";
    cfg.liveSelect = false;
    std::vector<ListBrowser::Item> items;
    {
        ListBrowser::Item r; r.id = 0; r.name = "RANDOM (ANY)"; r.category = ""; r.favKey = "random"; items.push_back(std::move(r));
    }
    const auto& pats = AllGenrePatterns();
    for (int i = 0; i < kNumGenrePatterns; ++i) {
        const GenrePattern& g = pats[static_cast<size_t>(i)];
        ListBrowser::Item it; it.id = i + 1; it.name = g.name; it.category = BeatCategory(it.name); it.favKey = it.name;
        const auto& kick = g.hitSteps[static_cast<size_t>(DrumSlot::Kick)];
        auto hasStep = [&](int st) { return std::find(kick.begin(), kick.end(), st) != kick.end(); };
        const int nb = std::max(1, g.bars);   // v44.47: busy / sparse are counted per bar, so a 4-bar pattern is not "busy" just for being long
        int hits = 0; for (const auto& v : g.hitSteps) hits += static_cast<int>(v.size());
        hits /= nb;
        const int hats = static_cast<int>(g.hitSteps[static_cast<size_t>(DrumSlot::ClosedHat)].size() + g.hitSteps[static_cast<size_t>(DrumSlot::OpenHat)].size()) / nb;
        if (hasStep(0) && hasStep(4) && hasStep(8) && hasStep(12)) it.tags.push_back("4/4"); else it.tags.push_back("BROKEN");
        if (g.swing > 0.02f) it.tags.push_back("SWING");
        if (hats >= 12) it.tags.push_back("BUSY");
        if (hits <= 14) it.tags.push_back("SPARSE");
        if (nb > 1) it.tags.push_back("LONG");
        items.push_back(std::move(it));
    }
    const auto& customs = app.CustomPatternNamesCached();
    for (size_t i = 0; i < customs.size(); ++i) {
        ListBrowser::Item it; it.id = 1 + kNumGenrePatterns + static_cast<int>(i); it.name = customs[i]; it.category = "MY BEATS"; it.favKey = "my:" + customs[i];
        items.push_back(std::move(it));
    }
    beatBrowser_.Open(cfg, std::move(items), app.rndGenreIndex);
}

void BottomPanel::OpenStyleBrowser(AppState& app) {
    ListBrowser::Config cfg;
    cfg.title = "STYLES";
    cfg.categories = {"HOUSE", "TECHNO", "ELECTRO", "BREAKS", "HIP HOP", "MY STYLES"};
    cfg.tags = {"LAID BACK", "DRIVING", "DARK", "SWUNG", "SLOW", "FAST"};
    cfg.favFile = userdirs::FavoritesDir() + "/favorites_styles.txt";
    cfg.footer = "click = select   Enter / double-click = apply with the parts below (one Undo step)";
    cfg.liveSelect = false;
    cfg.detailH = 136.0f;
    cfg.detail = [this, &app](int id, float w) { DrawStyleDetail(app, id, w); };
    std::vector<ListBrowser::Item> items;
    const auto& styles = AllStyles();
    for (int i = 0; i < static_cast<int>(styles.size()); ++i) {
        const StyleDef& sd = styles[static_cast<size_t>(i)];
        ListBrowser::Item it; it.id = i; it.name = sd.name; it.category = sd.category; it.favKey = sd.name;
        it.tags.push_back(std::to_string(sd.bpm));
        const int gi = FindGenrePatternIndex(sd.pattern);
        const int bars = gi >= 0 ? std::max(1, AllGenrePatterns()[static_cast<size_t>(gi)].bars) : 1;
        it.tags.push_back(std::to_string(bars) + (bars == 1 ? " BAR" : " BARS"));
        std::string t = sd.tags;
        for (size_t pos = 0; !t.empty();) { pos = t.find('|'); it.tags.push_back(t.substr(0, pos)); if (pos == std::string::npos) break; t = t.substr(pos + 1); }
        items.push_back(std::move(it));
    }
    styleBrowser_.Open(cfg, std::move(items), app.styleIndex);
}

// The strip under the style cards: the four part switches and, next to each, what APPLY writes for the selected style.
void BottomPanel::DrawStyleDetail(AppState& app, int styleId, float width) {
    const auto& styles = AllStyles();
    if (styleId < 0 || styleId >= static_cast<int>(styles.size())) { ImGui::TextDisabled("Pick a style."); return; }
    const StyleDef& sd = styles[static_cast<size_t>(styleId)];
    const int gi = FindGenrePatternIndex(sd.pattern);
    const GenrePattern* gp = gi >= 0 ? &AllGenrePatterns()[static_cast<size_t>(gi)] : nullptr;
    const int bars = gp ? std::max(1, gp->bars) : 1;
    const int pi = FindProgressionIndex(sd.progression);
    ImGui::TextColored(vis::kHeadingV, "%s", sd.name);
    ImGui::SameLine(0, 8);
    ImGui::TextDisabled("WHAT APPLY DOES  -  %d BPM, %d %s (%d steps).  Parts switched off are not touched.", sd.bpm, bars, bars == 1 ? "bar" : "bars", bars * 16);
    struct Row { const char* chip; bool* flag; const char* tip; std::string text; };
    char b1[200], b2[200], b3[240], b4[100];
    std::snprintf(b1, sizeof b1, "%s beat%s%s, kit %s%s%s", sd.pattern, gp ? (", swing " + std::to_string(static_cast<int>(gp->swing * 100.0f + 0.5f)) + "%").c_str() : "", "",
                  sd.kit[0] == 'k' ? sd.kit + 5 : sd.kit, sd.groove[0] ? ", groove " : "", sd.groove);
    std::snprintf(b2, sizeof b2, "bass %s, synth 2 %s, synth 3 %s, chord %s", sd.bass, sd.syn2, sd.syn3, sd.chord);
    std::snprintf(b3, sizeof b3, "chords %s, one per %d beat%s; bass line of %d notes per bar; in your KEY and SCALE (%s %s now), the key is never changed", pi >= 0 ? AllChordProgressions()[static_cast<size_t>(pi)].name : "-",
                  sd.chordBeats, sd.chordBeats == 1 ? "" : "s", static_cast<int>(sd.bassLine.size()), kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)], kScaleNames[std::clamp(app.project.randomizerScale, 0, kNumScales - 1)]);
    std::snprintf(b4, sizeof b4, "%d BPM (this scene: %d)", sd.bpm, static_cast<int>(app.CurrentPattern().bpm + 0.5f));
    Row rows[4] = {
        {"BEAT", &app.styleBeat, "BEAT: the drum rhythm with its swing, the groove (baked into the steps), the kit and the scene length (it grows to the typical length, never shrinks).", b1},
        {"SOUND", &app.styleSound, "SOUND: the presets of bass, synth 2, synth 3 and chord.", b2},
        {"NOTES", &app.styleNotes, "NOTES: a bass line and a chord progression, written in the key and scale you have set.", b3},
        {"TEMPO", &app.styleTempo, "TEMPO: the BPM of the style. Off by default, so a style never changes the tempo of a set by surprise.", b4},
    };
    for (int i = 0; i < 4; ++i) {
        ImGui::PushID(i);
        if (ToggleButton(rows[i].chip, *rows[i].flag, ImVec2(64, 20), ToggleTab())) *rows[i].flag = !*rows[i].flag;
        if (ImGui::IsItemHovered()) Hint("%s", rows[i].tip);
        ImGui::SameLine(0, 10);
        ImGui::AlignTextToFramePadding();
        if (*rows[i].flag) ImGui::TextUnformatted(rows[i].text.c_str()); else ImGui::TextDisabled("%s", rows[i].text.c_str());
        ImGui::PopID();
    }
    (void)width;
}

void BottomPanel::ApplyBeat(AppState& app, int idx) {
    const auto& customNames = app.CustomPatternNamesCached();
    if (idx <= 0) {
        std::uniform_int_distribution<int> pick(0, kNumGenrePatterns - 1);
        app.ApplyGenrePattern(pick(AppState::RngEngine()));
    } else if (idx - 1 < kNumGenrePatterns) {
        app.ApplyGenrePattern(idx - 1);
    } else {
        const int ci = idx - 1 - kNumGenrePatterns;
        if (ci >= 0 && ci < static_cast<int>(customNames.size())) app.ApplyCustomPattern(customNames[static_cast<size_t>(ci)]);
    }
}

// ===========================================================================
// RANDOM / KIT
// ===========================================================================

void BottomPanel::DrawRandomKit(AppState& app, bool big) {
    // `big` (touch): the same four rows, each a finger high
    const ImVec2 pad0 = ImGui::GetStyle().FramePadding, spacing0 = ImGui::GetStyle().ItemSpacing;
    const float rowGap = big ? 14.0f : spacing0.y;
    const float btnH = big ? std::clamp((ImGui::GetContentRegionAvail().y - 3.0f * rowGap - 2.0f) / 4.0f, 34.0f, 58.0f) : 24.0f;
    const float rowH = big ? btnH : btnH - 2.0f, chipH = big ? btnH : btnH - 6.0f;
    const float labelW = big ? 54.0f : 40.0f, arrowW = big ? 40.0f : 24.0f, nameW = big ? 162.0f : 120.0f, chipW = big ? 56.0f : 36.0f, chipGap = big ? 8.0f : 3.0f;
    const float applyW = big ? 84.0f : 50.0f, allW = big ? 84.0f : 40.0f, saveW = big ? 76.0f : 44.0f, clearW = big ? 146.0f : 104.0f, clearGap = big ? 32.0f : 8.0f;
    const float colW = big ? 111.0f : 68.0f, colGap = big ? 10.0f : 6.0f, gap = big ? 4.0f : 3.0f, applyGap = big ? 12.0f : 6.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(pad0.x, big ? (btnH - ImGui::GetFontSize()) * 0.5f : pad0.y));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing0.x, rowGap));
    auto popupLook = [&] { ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad0); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, spacing0); };   // the windows opened here keep their own sizes
    auto afterLabel = [&](float x0) { if (big) { ImGui::SameLine(); ImGui::SetCursorPosX(x0 + labelW); } else ImGui::SameLine(x0 + labelW); };   // big: in line with the B S N T row
    ImGui::BeginGroup();
    if (!big) ImGui::TextColored(vis::kHeadingV, "RANDOM / KIT");

    // ---- column A: style, kit and typical beat (each a name button that opens a big browser) ----
    ImGui::BeginGroup();
    ImVec2 styleChipsEnd(0, 0);
    {   // v44.49: STYLE = beat + kit + groove + sound + bass line + chords (+ tempo) of one genre, as ONE undo step; B S N T say which parts
        const auto& styles = AllStyles();
        const int ns = static_cast<int>(styles.size());
        app.styleIndex = std::clamp(app.styleIndex, 0, ns - 1);
        const float x0 = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("STYLE");
        afterLabel(x0);
        if (ArrowKey("##<stylePrev", ImGuiDir_Left, ImVec2(arrowW, rowH))) app.styleIndex = (app.styleIndex - 1 + ns) % ns;
        ImGui::SameLine(0, gap);
        if (NameButton("##styleOpen", nameW, styles[static_cast<size_t>(app.styleIndex)].name, ImU32(vis::kAccent))) OpenStyleBrowser(app);
        if (ImGui::IsItemHovered()) Hint("Open the style browser: a whole style (beat, kit, groove, sound, bass line, chords) in one place. Nothing changes until APPLY.");
        ImGui::SameLine(0, gap);
        if (ArrowKey("##>styleNext", ImGuiDir_Right, ImVec2(arrowW, rowH))) app.styleIndex = (app.styleIndex + 1) % ns;
        ImGui::SameLine(0, applyGap);
        if (ImGui::Button("APPLY##style", ImVec2(applyW, rowH))) app.ApplyStyle(app.styleIndex);
        if (ImGui::IsItemHovered()) Hint("Write the style into this scene with the parts that are lit (B S N T). One Undo step brings everything back.");
        ImGui::SetCursorPosX(x0 + labelW);
        struct Chip { const char* label; bool* flag; const char* tip; };
        const Chip chips[4] = {
            {"B", &app.styleBeat, "BEAT: drums, swing, groove, kit and the scene length of the style"},
            {"S", &app.styleSound, "SOUND: presets of bass, synth 2, synth 3 and chord"},
            {"N", &app.styleNotes, "NOTES: bass line and chords, in your KEY and SCALE (the key is never changed)"},
            {"T", &app.styleTempo, "TEMPO: the BPM of the style (off by default)"},
        };
        for (int i = 0; i < 4; ++i) {
            if (i > 0) ImGui::SameLine(0, chipGap);
            ImGui::PushID(i);
            if (ToggleButton(chips[i].label, *chips[i].flag, ImVec2(chipW, chipH), ToggleTab())) *chips[i].flag = !*chips[i].flag;
            if (ImGui::IsItemHovered()) Hint("%s", chips[i].tip);
            ImGui::PopID();
            styleChipsEnd = ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y);
        }
    }
    {
        const float x0 = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("KIT");
        afterLabel(x0);
        const auto& kits = app.KitFolders();
        if (kits.empty()) {
            ImGui::TextDisabled("(no kit folders)");
        } else {
            const int n = static_cast<int>(kits.size());
            // the picker follows the kit that is actually loaded (new project, opened project)
            const std::string& playing = app.SceneKitFolder(app.project.currentPattern);
            const bool inProject = IsProjectKit(playing);   // C4b (e): the project's own copy of a kit (samples/kits/...)
            for (int i = 0; i < n; ++i) if (kits[static_cast<size_t>(i)] == playing || (inProject && KitShortName(kits[static_cast<size_t>(i)]) == KitShortName(playing))) { app.menuKitIndex = i; break; }
            const int cur = std::clamp(app.menuKitIndex, 0, n - 1);
            const std::string shortName = KitShortName(inProject ? playing : kits[static_cast<size_t>(cur)]);
            const std::string name = inProject ? shortName + " (PROJECT)" : shortName;
            const KitInfo* ki = FindKitInfo(shortName);
            if (ArrowKey("##<kitPrev", ImGuiDir_Left, ImVec2(arrowW, rowH))) LoadKit(app, kits[static_cast<size_t>((cur - 1 + n) % n)]);
            ImGui::SameLine(0, gap);
            if (NameButton("##kitOpen", nameW, name, ki ? ImU32(vis::kAccent) : ImU32(vis::kTextDim))) OpenKitBrowser(app);
            if (ImGui::IsItemHovered()) Hint("Open the kit browser (categories, search, favorites; click = select, Enter / double-click = load)");
            ImGui::SameLine(0, gap);
            if (ArrowKey("##>kitNext", ImGuiDir_Right, ImVec2(arrowW, rowH))) LoadKit(app, kits[static_cast<size_t>((cur + 1) % n)]);
            ImGui::SameLine(0, big ? applyGap : gap);
            if (ImGui::Button("=ALL##kitScenes", ImVec2(allW, rowH))) app.SetKitAllScenes(app.SceneKitFolder(app.project.currentPattern));
            if (ImGui::IsItemHovered()) Hint("The kit belongs to the scene you are editing.\n=ALL: use this scene's kit in every scene.");
        }
    }
    {
        const auto& customNames = app.CustomPatternNamesCached();
        const int patCount = 1 + kNumGenrePatterns + static_cast<int>(customNames.size());
        if (app.rndGenreIndex >= patCount) app.rndGenreIndex = patCount - 1;
        std::string label = app.rndGenreIndex <= 0 ? "RANDOM"
            : (app.rndGenreIndex - 1 < kNumGenrePatterns ? AllGenrePatterns()[static_cast<size_t>(app.rndGenreIndex - 1)].name
                                                           : customNames[static_cast<size_t>(app.rndGenreIndex - 1 - kNumGenrePatterns)] + " (SAVED)");
        const float x0 = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("BEAT");
        afterLabel(x0);
        if (ArrowKey("##<beatPrev", ImGuiDir_Left, ImVec2(arrowW, rowH))) app.rndGenreIndex = (app.rndGenreIndex - 1 + patCount) % patCount;
        ImGui::SameLine(0, gap);
        if (NameButton("##beatOpen", nameW, label, app.rndGenreIndex <= 0 ? ImU32(vis::kTextDim) : ImU32(vis::kTeal))) OpenBeatBrowser(app);
        if (ImGui::IsItemHovered()) Hint("Open the beat browser (categories, search, favorites; Enter or double-click applies)");
        ImGui::SameLine(0, gap);
        if (ArrowKey("##>beatNext", ImGuiDir_Right, ImVec2(arrowW, rowH))) app.rndGenreIndex = (app.rndGenreIndex + 1) % patCount;
        ImGui::SameLine(0, applyGap);
        if (ImGui::Button("APPLY", ImVec2(applyW, rowH))) ApplyBeat(app, app.rndGenreIndex);
        if (ImGui::IsItemHovered()) Hint("Replace the drum tracks with the browsed typical beat");
        ImGui::SameLine(0, big ? 8.0f : 4.0f);
        static char patName[48] = "";
        if (ImGui::Button("SAVE", ImVec2(saveW, rowH))) { patName[0] = '\0'; ImGui::OpenPopup("BeatSaveName"); }
        if (ImGui::IsItemHovered()) Hint("Save the current drum beat under a name (it joins the BEAT list)");
        popupLook();
        if (NamePrompt("BeatSaveName", patName, sizeof(patName), "BEAT NAME")) app.SaveCurrentAsCustomPattern(patName);
        ImGui::PopStyleVar(2);
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));
    ImGui::SetCursorScreenPos(ImVec2(styleChipsEnd.x + clearGap, styleChipsEnd.y));   // v44.49: beside the B S N T chips (the panel has no room for a row of its own)
    if (ImGui::Button("CLEAR ALL", ImVec2(clearW, chipH))) { app.ClearPattern(); app.SetStatus("SCENE CLEARED (ALL INSTRUMENTS)"); }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) Hint("Clear every track of this scene (Undo brings it back)");
    ImGui::EndGroup();

    if (big) { ImGui::SameLine(); ImGui::SetCursorPosX(std::max(500.0f, ImGui::GetContentRegionMax().x - 4.0f * colW - 3.0f * colGap)); } else ImGui::SameLine(0, 12);

    // ---- columns B..: one per part: RANDOM / SIMPLE-COMPLEX / CLEAR ----------
    // melodic parts get a fourth button, OCT: the octaves the randomizer may use (a set; opens a small window above the button)
    auto octLabel = [](unsigned mask) {
        int lo = -1, hi = -1, n = 0;
        for (int o = 0; o <= kMaxRndOctave; ++o) if ((mask >> o) & 1u) { if (lo < 0) lo = o; hi = o; ++n; }
        char b[24];
        if (n == 0) std::snprintf(b, sizeof b, "OCT -");
        else if (n == hi - lo + 1) { if (lo == hi) std::snprintf(b, sizeof b, "OCT %d", lo); else std::snprintf(b, sizeof b, "OCT %d-%d", lo, hi); }
        else std::snprintf(b, sizeof b, "OCT %d+%d..", lo, n - 1);   // a gap: first octave and how many more
        return std::string(b);
    };
    auto NoteName = [](int n) { return std::string(kKeyNames[((n % 12) + 12) % 12]) + std::to_string(n / 12 - 1); };
    auto column = [&](const char* id, const char* title, int melodicIndex, bool* complexFlag,
                      auto&& onRandom, auto&& onClear) {
        ImGui::PushID(id);
        ImGui::BeginGroup();
        if (ImGui::Button(title, ImVec2(colW, btnH))) onRandom();
        if (melodicIndex >= 0) {
            // v44.4: the density button cycles SIMPLE -> COMPLEX -> RHYTHM (a figure with a chosen number of notes per bar; set up under OCT)
            int& mode = app.rndDensityMode[melodicIndex];
            mode = std::clamp(mode, 0, 2);
            static const char* kModeLabel[3] = {"SIMPLE", "COMPLEX", "RHYTHM"};
            const bool rhythm = mode == 2;   // TEST-5: the click below changes `mode`; push and pop must follow the same value
            if (rhythm) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.36f, 0.10f, 1.0f));
            if (ImGui::Button(kModeLabel[mode], ImVec2(colW, rowH))) mode = (mode + 1) % 3;
            if (rhythm) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) Hint("What RANDOM writes on this part:\nSIMPLE / COMPLEX = a melody (fewer / more notes)\nRHYTHM = a rhythmic figure with a chosen number of notes per bar, even one (a bass line).\nSet it up in the OCT window. Click to switch.");
        } else if (complexFlag != nullptr) {
            if (ImGui::Button(*complexFlag ? "COMPLEX" : "SIMPLE", ImVec2(colW, rowH))) *complexFlag = !*complexFlag;
        } else if (std::string(id) == "drums") {
            // melody randomizers: follow the chords (chord tones on strong beats) or just the key
            if (ToggleButton("CHORDS", app.rndChordAware, ImVec2(colW, rowH))) app.rndChordAware = !app.rndChordAware;
            if (ImGui::IsItemHovered()) Hint("Melody randomizers (BASS / SYNTH 2 / SYNTH 3):\nCHORDS lit = chord tones of the sounding chord on the strong beats (bass: the root)\nCHORDS off = any note of the key / scale");
        } else {
            ImGui::Dummy(ImVec2(colW, rowH));
        }
        if (melodicIndex >= 0) {
            uint8_t& mask = app.project.rndOctaves[static_cast<size_t>(melodicIndex)];
            const std::string lab = octLabel(mask) + "##oct";
            if (ImGui::Button(lab.c_str(), ImVec2(colW, rowH))) ImGui::OpenPopup("OctPopup");
            const ImVec2 bmin = ImGui::GetItemRectMin();
            if (ImGui::IsItemHovered()) Hint("Octaves this part may use when you press RANDOM.\nClick to choose (several octaves, with gaps if you like).");
            // touch: these buttons stand at the right edge of the screen, so the window is pinned there and opens to the left
            if (big) ImGui::SetNextWindowPos(ImVec2(ImGui::GetMainViewport()->WorkPos.x + ImGui::GetMainViewport()->WorkSize.x - 8.0f, bmin.y - 6.0f), ImGuiCond_Appearing, ImVec2(1.0f, 1.0f));
            else ImGui::SetNextWindowPos(ImVec2(bmin.x, bmin.y - 6.0f), ImGuiCond_Appearing, ImVec2(0.0f, 1.0f));
            popupLook();
            if (ImGui::BeginPopup("OctPopup")) {
                static const char* kPartName[3] = {"BASS", "SYNTH 2", "SYNTH 3"};
                ImGui::TextColored(vis::kHeadingV, "%s  -  RANDOM OCTAVES", kPartName[melodicIndex]);
                const ImVec2 cell(40.0f, 46.0f);
                for (int o = 0; o <= kMaxRndOctave; ++o) {
                    if (o > 0) ImGui::SameLine(0, 4);
                    ImGui::PushID(o);
                    const bool on = (mask >> o) & 1u;
                    char b[16]; std::snprintf(b, sizeof b, "%d\nC%d", o, o);
                    if (ToggleButton(b, on, cell, ToggleTab())) {
                        const uint8_t nm = static_cast<uint8_t>(mask ^ (1u << o));
                        if (nm != 0) mask = nm;   // at least one octave stays on
                    }
                    if (ImGui::IsItemHovered()) Hint("Octave %d: C%d - B%d (MIDI %d - %d)", o, o, o, 12 * o + 12, 12 * o + 23);
                    ImGui::PopID();
                }
                static const struct { const char* label; int lo, hi; } kPre[] = {{"LOW 1-2", 1, 2}, {"MID 3-4", 3, 4}, {"HIGH 4-6", 4, 6}, {"WIDE 2-5", 2, 5}};
                for (int k = 0; k < 4; ++k) {
                    if (k > 0) ImGui::SameLine(0, 4);
                    if (ImGui::Button(kPre[k].label, ImVec2(74.0f, 0))) mask = static_cast<uint8_t>(OctaveMaskRange(kPre[k].lo, kPre[k].hi));
                }
                const std::vector<int> notes = BuildScaleNotesMask(app.project.randomizerKeyRoot, app.project.randomizerScale, mask);
                if (!notes.empty())
                    ImGui::TextDisabled("%d notes of %s %s, from %s to %s", static_cast<int>(notes.size()), kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)],
                                        kScaleNames[std::clamp(app.project.randomizerScale, 0, kNumScales - 1)], NoteName(notes.front()).c_str(), NoteName(notes.back()).c_str());
                ImGui::TextDisabled("Used by the next RANDOM press. Saved with the project.");
                // ---- RHYTHM settings (v44.4): used when the mode button says RHYTHM -------------------------------------
                ImGui::Separator();
                ImGui::TextColored(vis::kHeadingV, "RHYTHM  -  notes per bar, pitch, length");
                RhythmRnd& rh = app.project.rndRhythm[static_cast<size_t>(melodicIndex)];
                int mn = rh.minNotes, mx = rh.maxNotes;
                ImGui::TextUnformatted("NOTES PER BAR"); ImGui::SameLine(0, 8);
                {
                    float f = static_cast<float>(mn);
                    ValueSpec sp; sp.lo = 1.0f; sp.hi = static_cast<float>(kRhythmMaxNotes); sp.step = 0.1f; sp.wheel = 1.0f; sp.def = 1.0f; sp.integer = true; sp.fmt = "min %.0f";
                    if (ValueField("##rmin", &f, sp, 62).changed) { rh.minNotes = static_cast<uint8_t>(f); rh = NormalizeRhythm(rh); if (rh.maxNotes < rh.minNotes) rh.maxNotes = rh.minNotes; }
                    ImGui::SameLine(0, 4);
                    f = static_cast<float>(mx); sp.fmt = "max %.0f";
                    if (ValueField("##rmax", &f, sp, 62).changed) { rh.maxNotes = static_cast<uint8_t>(f); rh = NormalizeRhythm(rh); }
                }
                if (ImGui::IsItemHovered()) Hint("Every bar gets a number of notes between min and max (1 = a single note per bar).");
                ImGui::TextUnformatted("PITCH        "); ImGui::SameLine(0, 8);
                for (int k = 0; k < kRhythmPitchCount; ++k) {
                    if (k > 0) ImGui::SameLine(0, 4);
                    ImGui::PushID(100 + k);
                    if (ToggleButton(RhythmPitchName(static_cast<RhythmPitch>(k)), static_cast<int>(rh.pitch) == k, ImVec2(70, 0), ToggleTab())) rh.pitch = static_cast<RhythmPitch>(k);
                    ImGui::PopID();
                }
                if (ImGui::IsItemHovered()) Hint("ROOT = the key's root (mostly its lowest octave)\nROOT+5TH = root, now and then the fifth\nCHORD = the sounding chord (bass: its root), the key root where there is no chord\nSCALE = any note of the key / scale, a small walk");
                ImGui::TextUnformatted("LENGTH       "); ImGui::SameLine(0, 8);
                for (int k = 0; k < kRhythmLenCount; ++k) {
                    if (k > 0) ImGui::SameLine(0, 4);
                    ImGui::PushID(200 + k);
                    if (ToggleButton(RhythmLenName(static_cast<RhythmLen>(k)), static_cast<int>(rh.length) == k, ImVec2(70, 0), ToggleTab())) rh.length = static_cast<RhythmLen>(k);
                    ImGui::PopID();
                }
                if (ImGui::IsItemHovered()) Hint("SHORT = one step, HELD = until the next note, MIX = anything in between");
                if (ToggleButton("FIRST ON THE ONE", rh.onTheOne, ImVec2(140, 0), ToggleTab())) rh.onTheOne = !rh.onTheOne;
                ImGui::SameLine(0, 4);
                if (ToggleButton("SAME EVERY BAR", rh.sameEveryBar, ImVec2(130, 0), ToggleTab())) rh.sameEveryBar = !rh.sameEveryBar;
                if (ImGui::IsItemHovered()) Hint("ON: one bar is drawn and repeated through the scene.\nOFF: every bar gets a figure of its own.");
                ImGui::SameLine(0, 10);
                if (ImGui::Button("ROLL", ImVec2(60, 0))) { app.rndDensityMode[melodicIndex] = 2; app.RandomizeRhythm(melodicIndex); }
                if (ImGui::IsItemHovered()) Hint("Switch this part to RHYTHM and write a figure now");
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(2);
        } else {
            ImGui::Dummy(ImVec2(colW, rowH));
        }
        if (ImGui::Button("CLEAR", ImVec2(colW, rowH))) onClear();
        ImGui::EndGroup();
        ImGui::PopID();
    };
    column("drums", "DRUMS", -1, nullptr,
           [&] { app.RandomizeDrums(); app.SetStatus("RANDOMIZED DRUMS" + app.lastGridBack); },
           [&] { app.ClearAllDrums(); app.SetStatus("ALL DRUMS CLEARED"); });
    static const char* kMel[3] = {"BASS", "SYNTH 2", "SYNTH 3"};
    for (int i = 0; i < 3; ++i) {
        ImGui::SameLine(0, colGap);
        column(kMel[i], kMel[i], i, nullptr,
               [&, i] { app.RandomizeMelodicMode(i, app.rndDensityMode[i]); if (app.rndDensityMode[i] < 2) app.SetStatus(std::string("RANDOMIZED ") + kMel[i]); },
               [&, i] { app.ClearSynth(i); app.SetStatus(std::string(kMel[i]) + " CLEARED"); });
    }
    // C2 part 3b: no CHORD column here any more: chords are built in CHORD LAB (the instrument block keeps RANDOM and CLEAR)
    ImGui::EndGroup();
    ImGui::PopStyleVar(2);
}

// ===========================================================================
// LIVE
// ===========================================================================

// The performance mute pads: a 4 x 2 grid right next to the filter pad. Red = muted. DROP (amber) mutes everything except the
// kick and the bass and brings the rest back on the second press.
// v44.48: the instrument switches of LIVE. Ten bars (the same icons and colours as WHO PLAYS and the sequencer): click = mute, the S under
// a bar = solo; the group buttons (ALL DRUMS, DRUMS, HATS, DROP, MUTE ALL, ALL ON) stand to the right of them. All of it goes through
// AppState::Sw*(-1, ...), the flags of the edited scene: the same ones the M and S of the sequencer write.
void BottomPanel::DrawMutePads(AppState& app) {
    using namespace instrument_switches;
    constexpr int brick = -1;
    constexpr float bh = 68.0f;   // pad 84 = bars 68 + 3 + the S row 13
    // v44.58: while a scene launch waits for its boundary, these switches mean the scene that is COMING: a kick muted now is muted from its
    // first beat, and the scene that plays is not touched (see AppState::ArmedScene)
    AppState::ArmScope arm(app, app.ArmedScene());
    ImGui::BeginGroup();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int scene = app.project.currentPattern;
    const bool anySolo = app.SwAnySolo(brick);
    for (int t = 0; t < kNumTracks; ++t) {
        const ImVec2 p0(o.x + TrackDisplayPos(t) * (kBarW + kBarGap), o.y), p1(p0.x + kBarW, p0.y + bh);
        const bool has = app.TrackHasNotes(scene, t), muted = app.SwMuted(brick, t), solo = app.SwSolo(brick, t);
        const bool silenced = anySolo && !solo;
        ImGui::PushID(t);
        ImGui::SetCursorScreenPos(p0);
        if (ImGui::InvisibleButton("##bar", ImVec2(kBarW, bh))) app.LiveSwitch(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t));   // v44.54: NEXT BAR may queue it
        const bool hov = ImGui::IsItemHovered();
        if (app.SwQueued(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t))) PendingOutline(p0, p1);
        DrawBar(dl, t, p0, p1, has, muted, silenced);
        if (hov) dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), vis::kLineHi, 3.0f);
        if (hov) Hint("%s: %s.  Click = mute / unmute.  S under the bar = solo.", TrackNameShort(t), StateWord(has, muted, silenced, solo));
        if (SoloCell("##solo", ImVec2(p0.x, p1.y + 3.0f), solo, !has)) app.LiveSwitch(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t));
        if (app.SwQueued(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t))) PendingOutline(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::IsItemHovered()) Hint("%s solo: only this instrument plays. Press again to bring the others back.", TrackNameShort(t));
        ImGui::PopID();
    }
    DrawGroups(app, brick, ImVec2(o.x + StripWidth() + 10.0f, o.y), 62.0f, 26.0f, 3.0f);
    constexpr float kMineW = 70.0f;   // the performer's own mute buttons, a third column
    const ImVec2 mine(o.x + StripWidth() + 10.0f + 2 * 62.0f + 2 * 3.0f, o.y);
    DrawLiveGroupsAt(app, [&](int slot, int) { return ImVec2(mine.x, mine.y + slot * 29.0f); }, kMineW, 26.0f);
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(StripWidth() + 10.0f + 2 * 62.0f + 2 * 3.0f + kMineW, bh + 3.0f + kSoloH));
    ImGui::EndGroup();
}

// Puts control `i` of a row where it belongs and returns its size: from the table of the touch layout, else (the Mac) `mac` after the one before.
// The height of a list follows the frame padding, so the table sets that too (the caller pushed it and pops it).
static ImVec2 PutSlot(const ImVec2* at, const ImVec2* size, int i, ImVec2 mac, float gap) {
    if (at == nullptr) { if (i > 0) ImGui::SameLine(0, gap); return mac; }
    ImGui::SetCursorScreenPos(*at);
    ImGui::GetStyle().FramePadding.y = std::max(0.0f, (size->y - ImGui::GetFontSize()) * 0.5f);
    return *size;
}

void BottomPanel::DrawNextBar(AppState& app, ImVec2 size) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 0.0f));
    if (ToggleButton("NEXT BAR", app.quantizeSwitches, size)) {
        app.quantizeSwitches = !app.quantizeSwitches;
        app.SetStatus(app.quantizeSwitches ? "NEXT BAR ON: MUTE, SOLO AND GROUPS WAIT FOR THE NEXT BAR" : "NEXT BAR OFF: MUTE, SOLO AND GROUPS ACT AT ONCE");
    }
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) Hint("NEXT BAR: mute, solo and the group buttons wait for the next bar line (like a fill) instead of acting at once.\nA waiting button pulses; click it again to cancel. Off = real time.  (STUTTER and scenes keep their own timing.)");
}

// The master filter: left / right = high-pass, up / down = low-pass.
void BottomPanel::DrawFilterPad(AppState& app, ImVec2 size) {
    auto& mixer = app.engine.GetMixer();
    ImGui::InvisibleButton("xy", size);
    bool dragging = ImGui::IsItemActive();
    ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, vis::kInset, 8.0f);
    dl->AddRect(p0, p1, vis::kLineHi, 8.0f);
    ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dl->AddLine(ImVec2(mid.x, p0.y), ImVec2(mid.x, p1.y), vis::kCellHover, 1.0f);
    dl->AddLine(ImVec2(p0.x, mid.y), ImVec2(p1.x, mid.y), vis::kCellHover, 1.0f);
    if (dragging) {
        ImVec2 m = ImGui::GetIO().MousePos;
        app.SetMasterHpfAmount(std::clamp((m.x - p0.x) / size.x, 0.0f, 1.0f));
        app.SetMasterLpfAmount(std::clamp((m.y - p0.y) / size.y, 0.0f, 1.0f));
    }
    const float inset = 9.0f; // keep the dot (and its ring) inside the pad even at the corners
    ImVec2 dot(p0.x + inset + mixer.masterHpfAmount * (size.x - 2 * inset), p0.y + inset + mixer.masterLpfAmount * (size.y - 2 * inset));
    dl->AddCircleFilled(dot, 6.0f, vis::kAccent);
    dl->AddCircle(dot, 10.0f, vis::kAccentDim, 0, 2.0f);
    if (dragging || ImGui::IsItemHovered()) Hint("FILTER XY  HPF %.0f%%  LPF %.0f%%", mixer.masterHpfAmount * 100.0f, mixer.masterLpfAmount * 100.0f);
}

// STUTTER | DENS
void BottomPanel::DrawStutter(AppState& app, const Slot* slots) {
    auto& mixer = app.engine.GetMixer();
    auto put = [&](int i, ImVec2 mac) { return PutSlot(slots ? &slots[i].at : nullptr, slots ? &slots[i].size : nullptr, i, mac, 4.0f); };
    if (ToggleButton("STUTTER", mixer.repeaterWantOn, put(0, ImVec2(70, 24)))) app.ToggleRepeater();
    if (mixer.repeaterWantOn != mixer.repeaterOn) {   // armed: waits for the next step / beat on the grid
        float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 10.0f);
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(255, 255, 255, static_cast<int>(90 + 140 * pulse)), 4.0f, 0, 2.0f);
    }
    if (ImGui::IsItemHovered()) Hint("Beat repeat of the master output.\nOn / off lands on the next step (next beat for windows of 4+ steps) so the loop stays on the grid.");
    {
        // Density = how long a slice of the master the stutter loops, in steps
        // (1/16 ... 1 step = glitch, 2 / 4 / 6 / 8 steps = beat-repeat).
        char dens[24];
        std::snprintf(dens, sizeof(dens), "DENS %s", kRepeaterDensities[std::clamp(mixer.repeaterWantDensity, 0, kNumRepeaterDensities - 1)].label);
        ImGui::SetNextItemWidth(put(1, ImVec2(84, 0)).x);
        if (ChoiceBegin("##dens", dens, ImGuiComboFlags_HeightLargest)) {
            for (int k = 0; k < kNumRepeaterDensities; ++k) {
                int idx = kRepeaterDensityDisplayOrder[k];
                char item[32];
                std::snprintf(item, sizeof(item), "%s%s", kRepeaterDensities[idx].label, idx >= 5 ? "  steps" : (idx == 0 ? "  step" : "  step"));
                if (ImGui::Selectable(item, mixer.repeaterWantDensity == idx)) {
                    mixer.repeaterWantDensity = idx;
                    app.SetStatus(std::string("STUTTER DENSITY: ") + kRepeaterDensities[idx].label);
                }
            }
            ChoiceEnd();
        }
        if (ImGui::IsItemHovered()) Hint("Stutter density: length of the looped slice in steps\n(fractions of a step = glitchy, 2 / 4 / 6 / 8 = beat repeat)");
    }
}

// rows 2 + 3: FILL and RISER. Built for playing: < > step to the next / previous sound in one click, the name opens the list (where
// your own samples are added before the show). FILL: BEAT = a generated one-bar drum break, SMPL = one of your own fill samples for
// the length beside it (drums silent meanwhile). Smaller type so both rows fit next to the mute buttons at 1440 points.
void BottomPanel::DrawFillRow(AppState& app, const Slot* slots) {
    auto put = [&](int i, ImVec2 mac) { return PutSlot(slots ? &slots[i].at : nullptr, slots ? &slots[i].size : nullptr, i, mac, 2.0f); };
    const auto& breaks = AllDrumBreaks();
    if (ToggleButton(app.liveFillSampleMode ? "SMPL##fillMode" : "BEAT##fillMode", app.liveFillSampleMode, put(0, ImVec2(34, 22)), ToggleTab()))
        app.liveFillSampleMode = !app.liveFillSampleMode;
    if (ImGui::IsItemHovered()) Hint("What FILL plays: BEAT = a generated one-bar drum break, SMPL = one of your own samples. Click to switch.");
    const auto& mine = app.project.liveFillSamples;
    const int nMine = static_cast<int>(mine.size());
    auto step = [&](int dir) {
        if (app.liveFillSampleMode) app.StepLiveFill(dir);
        else { const int n = kNumDrumBreaks + 1; app.rndBreakIndex = ((std::clamp(app.rndBreakIndex, 0, n - 1) + dir) % n + n) % n; }   // 0 = RANDOM
    };
    if (ArrowKey("##<fillPrev", ImGuiDir_Left, put(1, ImVec2(14, 22)))) step(-1);
    if (ImGui::IsItemHovered()) Hint(app.liveFillSampleMode ? "The previous of your fill samples" : "The previous drum break (RANDOM comes before the first)");
    ImGui::SetNextItemWidth(put(2, ImVec2(72, 0)).x);
    if (app.liveFillSampleMode) {
        const std::string cur = nMine ? app.LiveFillPicked() : std::string("CHOOSE...");
        if (ChoiceBegin("##fillSmp", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
            ImGui::TextDisabled("MY FILLS (THIS PROJECT)");
            int removeAt = -1;
            for (int i = 0; i < nMine; ++i) {
                ImGui::PushID(i);
                const bool missing = app.SampleMissing(mine[static_cast<size_t>(i)]);
                if (missing) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.35f, 0.3f, 1.0f));
                if (ImGui::Selectable(mine[static_cast<size_t>(i)].c_str(), i == app.liveFillPick)) app.PickLiveFill(i);
                if (missing) ImGui::PopStyleColor();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) removeAt = i;
                if (ImGui::IsItemHovered()) Hint(missing ? "This file is not in the project's samples/ folder any more. Right-click = take it out of the list." : "Click = play this one on FILL.  Right-click = take it out of the list (the file stays).");
                ImGui::PopID();
            }
            if (nMine == 0) ImGui::TextDisabled("  none yet");
            ImGui::Separator();
            if (ImGui::Selectable("+ ADD A SAMPLE...")) app.OpenLibrary(AppState::LibTarget::LiveFill);
            if (ImGui::IsItemHovered()) Hint("Choose from this project's samples, MY LIBRARY or Finder (a file from outside is copied into the project).");
            ChoiceEnd();
            if (removeAt >= 0) app.RemoveLiveFillSample(removeAt);
        }
        if (ImGui::IsItemHovered()) Hint("%s", nMine ? (cur + ": your fill sample. Click for the list (add / take out).").c_str() : "No fill samples yet: click to add one.");
    } else {
        const std::string cur = app.rndBreakIndex <= 0 ? "RANDOM" : breaks[std::min<int>(app.rndBreakIndex - 1, breaks.size() - 1)].name;
        if (ChoiceBegin("##fill", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable("RANDOM", app.rndBreakIndex <= 0)) app.rndBreakIndex = 0;
            for (int i = 0; i < kNumDrumBreaks; ++i) {
                if (ImGui::Selectable(breaks[i].name, app.rndBreakIndex == i + 1)) app.rndBreakIndex = i + 1;
            }
            ChoiceEnd();
        }
        if (ImGui::IsItemHovered()) Hint("%s", (cur + ": the drum break FILL plays. Click for the list.").c_str());
    }
    if (ArrowKey("##>fillNext", ImGuiDir_Right, put(3, ImVec2(14, 22)))) step(1);
    if (ImGui::IsItemHovered()) Hint(app.liveFillSampleMode ? "The next of your fill samples" : "The next drum break");
    ImGui::BeginDisabled(!app.liveFillSampleMode);   // a drum break is always one bar
    ImGui::SetNextItemWidth(put(4, ImVec2(46, 0)).x);
    const int li = app.liveFillSampleMode ? std::clamp(app.liveFillLenIdx, 0, Sequencer::kNumLiveFillLens - 1) : 3;
    static const char* const kLenShort[Sequencer::kNumLiveFillLens] = {"1/2 B", "1 BEAT", "2 BEATS", "1 BAR", "2 BARS"};
    if (ChoiceBegin("##fillLen", kLenShort[li], ImGuiComboFlags_NoArrowButton)) {
        for (int i = 0; i < Sequencer::kNumLiveFillLens; ++i) if (ImGui::Selectable(AppState::kLiveFillLenLabel[i], i == li)) app.liveFillLenIdx = i;
        ChoiceEnd();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(app.liveFillSampleMode ? "How long the fill sample plays (fitted to the project tempo; cut there with a short fade). The drums are silent for this time."
                                                                                              : "A drum break is always one bar. SMPL fills can be 1/2 beat to 2 bars.");
    const bool pending = app.LiveFillPending();
    const bool active = app.LiveFillActive();
    const char* lbl = pending ? "QUEUED###FILL" : active ? "PLAYING###FILL" : "FILL###FILL";
    if (ToggleButton(lbl, pending || active, put(5, ImVec2(46, 22)), TogglePlaying())) {
        if (pending) app.CancelLiveFill(); else app.ArmLiveFill();
    }
    if (ImGui::IsItemHovered()) Hint(pending ? "Queued for the next bar - click to cancel"
                                             : app.liveFillSampleMode ? "Play the chosen fill sample from the next bar" : "Queue the selected one-bar drum break at the next bar");
}

// RISER  < name > | drop bar | trigger
void BottomPanel::DrawRiserRow(AppState& app, const Slot* slots) {
    auto put = [&](int i, ImVec2 mac) { return PutSlot(slots ? &slots[i].at : nullptr, slots ? &slots[i].size : nullptr, i, mac, 2.0f); };
    if (ArrowKey("##<riserPrev", ImGuiDir_Left, put(0, ImVec2(14, 22)))) app.StepLiveRiser(-1);
    if (ImGui::IsItemHovered()) Hint("The previous riser (RANDOM comes before the first)");
    const int ri = app.rndRiserIndex - 1;
    const bool valid = ri >= 0 && ri < RiserPlayer::kMaxSounds && !app.engine.Risers().NameAt(ri).empty();
    const std::string cur = app.rndRiserIndex <= 0 ? "RANDOM" : valid ? app.engine.Risers().NameAt(ri) : "(NOT LOADED)";
    ImGui::SetNextItemWidth(put(1, ImVec2(72, 0)).x);
    if (ChoiceBegin("##riser", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("RANDOM", app.rndRiserIndex <= 0)) app.PickLiveRiser(0);
        const std::vector<int> list = app.LiveRiserList();
        bool mineHdr = false;
        ImGui::TextDisabled("READY-MADE");
        for (int idx : list) {
            if (idx >= RiserPlayer::kFirstUser && !mineHdr) { mineHdr = true; ImGui::TextDisabled("MINE (THIS PROJECT)"); }
            ImGui::PushID(idx);
            if (ImGui::Selectable(app.engine.Risers().NameAt(idx).c_str(), app.rndRiserIndex == idx + 1)) app.PickLiveRiser(idx + 1);
            ImGui::PopID();
        }
        if (!mineHdr) { ImGui::TextDisabled("MINE (THIS PROJECT)"); ImGui::TextDisabled("  none yet"); }
        ImGui::Separator();
        if (ImGui::Selectable("+ ADD A SAMPLE...##riserAdd")) app.OpenLibrary(AppState::LibTarget::LiveRiser);
        if (ImGui::IsItemHovered()) Hint("Choose from MY LIBRARY or Finder: the file is copied into the project's transitions and its peak lands on the DROP bar.");
        ChoiceEnd();
    }
    if (ImGui::IsItemHovered()) Hint("%s", (cur + ": the riser. Click for the list (built-in, MINE, + ADD A SAMPLE...).").c_str());
    if (ArrowKey("##>riserNext", ImGuiDir_Right, put(2, ImVec2(14, 22)))) app.StepLiveRiser(1);
    if (ImGui::IsItemHovered()) Hint("The next riser");
    {
        static const char* const kDropLbl[4] = {"1 BAR", "2 BARS", "4 BARS", "8 BARS"};   // v44.48: the word DROP is in the hint
        ImGui::SetNextItemWidth(put(3, ImVec2(46, 0)).x);
        if (ChoiceBegin("##riserdrop", kDropLbl[std::clamp(app.riserDropIdx, 0, 3)], ImGuiComboFlags_NoArrowButton)) {
            for (int i = 0; i < 4; ++i) if (ImGui::Selectable(kDropLbl[i], i == app.riserDropIdx)) app.riserDropIdx = i;
            ChoiceEnd();
        }
        if (ImGui::IsItemHovered()) Hint("DROP: the riser's peak lands exactly on this bar line.\n1 BAR = the next bar line (at least half a second away).");
    }
    bool pending = app.sequencer.IsRiserPending();
    bool active = app.engine.Risers().AnyActive();
    const char* lbl = pending ? "QUEUED###RISER" : active ? "PLAYING###RISER" : "RISER###RISER";
    if (ToggleButton(lbl, pending || active, put(4, ImVec2(46, 22)), TogglePlaying())) {
        if (pending) app.CancelPendingRiser(); else app.TriggerRiser();
    }
    if (ImGui::IsItemHovered()) Hint(pending ? "Waiting for its start - click to cancel"
                                                          : "Build to the drop: the riser starts so that its peak lands on the chosen bar line");
}

void BottomPanel::DrawLive(AppState& app) {
    ImGui::BeginGroup();
    ImGui::TextColored(vis::kHeadingV, "LIVE");
    if (app.DecksActive()) {   // LIVE decks: the switches below always play deck A
        ImGui::SameLine(0, 10);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(0.37f, 0.82f, 0.48f, 1.0f), "DECK A");
        if (ImGui::IsItemHovered()) Hint("In the DECKS view mute, solo, the groups, FILL, RISER and STUTTER always play deck A (the scene that plays now), also while deck B is edited.");
        ImGui::SameLine(0, 10);
    } else if (const int armed = app.ArmedScene(); armed >= 0) {   // v44.58: the switches below are for the scene that is coming
        ImGui::SameLine(0, 10);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.45f, 1.0f), "NEXT: SCENE %02d", armed + 1);
        if (ImGui::IsItemHovered()) Hint("A scene is waiting for its launch: mute, solo and the group buttons below set THAT scene, and sound from its first beat. The scene that plays now is not touched.");
        ImGui::SameLine(0, 10);
    }
    // v44.54: NEXT BAR - lit: a click on a bar, an S or a group button waits and takes effect on the next bar line (like a FILL);
    // off: it acts at once. A waiting button pulses; a second click on it cancels it.
    ImGui::SameLine(0, 14);
    DrawNextBar(app, ImVec2(74, 16));

    ImGui::BeginGroup();
    DrawFilterPad(app, ImVec2(84.0f, 84.0f));   // v44.48: 92 -> 84 so the instrument bars and their group buttons fit next to it
    ImGui::EndGroup();
    ImGui::SameLine(0, 10);
    DrawMutePads(app);
    ImGui::SameLine(0, 10);

    ImGui::BeginGroup();
    DrawStutter(app, nullptr);   // v44.48: MUTE ALL moved to the group buttons next to the instrument bars
    ImGui::PushFont(nullptr, 11.0f);   // smaller type so both rows fit next to the mute buttons at 1440 points
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 4.0f));
    DrawFillRow(app, nullptr);
    DrawRiserRow(app, nullptr);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::EndGroup();
    ImGui::EndGroup();
}

// The LIVE page of PERFORM: a pad with a name per instrument (tap = mute, S under it = solo), the group buttons under them, the filter in the
// middle, NEXT BAR / STUTTER / FILL / RISER at the right.
void BottomPanel::DrawLiveTouch(AppState& app) {
    using namespace instrument_switches;
    constexpr int brick = -1;
    const ImVec2 o = ImGui::GetCursorScreenPos(), room(ImGui::GetContentRegionAvail().x, std::max(230.0f, ImGui::GetContentRegionAvail().y));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float leftW = std::floor(room.x * 0.54f), rightW = 252.0f, gap = 7.0f;
    const int armed = app.ArmedScene();
    {
        // while a scene launch waits, the switches mean the scene that is coming (as on the Mac, see DrawMutePads)
        AppState::ArmScope arm(app, armed);
        const int half = kNumTracks / 2, scene = app.project.currentPattern;
        const float groupsH = 56.0f, soloH = 27.0f, blockH = (room.y - groupsH - 12.0f) * 0.5f, padH = blockH - soloH - 4.0f - 8.0f, padW = (leftW - (half - 1) * gap) / half;
        const bool anySolo = app.SwAnySolo(brick);
        ImGui::PushFont(nullptr, 14.0f);
        for (int t = 0; t < kNumTracks; ++t) {
            const int pos = TrackDisplayPos(t);
            const ImVec2 p0(o.x + (pos % half) * (padW + gap), o.y + (pos / half) * blockH), p1(p0.x + padW, p0.y + padH);
            const bool has = app.TrackHasNotes(scene, t), muted = app.SwMuted(brick, t), solo = app.SwSolo(brick, t), silenced = anySolo && !solo;
            char name[16];
            std::snprintf(name, sizeof name, "%.8s", TrackDisplayName(app.CurrentPattern().tracks[static_cast<size_t>(t)]).c_str());
            ImGui::PushID(t);
            ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##bar", ImVec2(padW, padH))) app.LiveSwitch(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t));
            const bool hov = ImGui::IsItemHovered();
            DrawBar(dl, t, p0, p1, has, muted, silenced, name);
            if (hov) dl->AddRect(p0, p1, vis::kLineHi, 3.0f);
            if (app.SwQueued(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t))) PendingOutline(p0, p1);
            if (hov) Hint("%s: %s.  Tap = mute / unmute.  S under the pad = solo.", name, StateWord(has, muted, silenced, solo));
            if (SoloCell("##solo", ImVec2(p0.x, p1.y + 4.0f), solo, !has, ImVec2(padW, soloH))) app.LiveSwitch(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t));
            if (app.SwQueued(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t))) PendingOutline(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            if (ImGui::IsItemHovered()) Hint("%s solo: only this instrument plays. Press again to bring the others back.", name);
            ImGui::PopID();
        }
        ImGui::PopFont();
        // the groups in one row; with a button of the performer's own there are two rows, so every name still fits
        const int n = 6 + LiveGroupsShown(app.project), cols = n <= 7 ? n : 5;
        const float gy = o.y + room.y - groupsH, bw = (leftW - (cols - 1) * 6.0f) / cols, bh = n <= 7 ? groupsH : (groupsH - 4.0f) * 0.5f;
        auto at = [&](int k) { return ImVec2(o.x + (k % cols) * (bw + 6.0f), gy + (k / cols) * (bh + 4.0f)); };
        static constexpr int kPlace[6] = {1, 2, 3, 4, 0, 5};   // MUTE ALL first
        DrawGroupsAt(app, brick, [&](int i) { return at(kPlace[i]); }, bw, bh, n <= 7 ? 12.0f : 13.0f);
        DrawLiveGroupsAt(app, [&](int, int shown) { return at(6 + shown); }, bw, bh, n <= 7 ? 12.0f : 13.0f);
    }

    const float rx = o.x + room.x - rightW, fx = o.x + leftW + 16.0f;
    const ImVec2 filter(std::max(90.0f, rx - 14.0f - fx), room.y);
    ImGui::SetCursorScreenPos(ImVec2(fx, o.y));
    DrawFilterPad(app, filter);
    dl->AddText(ImVec2(fx + 8.0f, o.y + room.y - ImGui::GetTextLineHeight() - 6.0f), vis::kTextDim, "FILTER");

    // the right column: heights in the proportions of the mockup, whatever room there is
    const float k = (room.y - 5.0f * 6.0f) / 242.0f;
    const float hNext = 34.0f * k, hGo = 44.0f * k, hName = 38.0f * k;
    float y = o.y;
    const float nextW = armed >= 0 ? 110.0f : rightW;
    ImGui::SetCursorScreenPos(ImVec2(rx, y));
    DrawNextBar(app, ImVec2(nextW, hNext));
    if (armed >= 0) {
        char t[32]; std::snprintf(t, sizeof t, "NEXT: SCENE %02d", armed + 1);
        ImGui::SetCursorScreenPos(ImVec2(rx + nextW + 10.0f, y + (hNext - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextColored(vis::kOnV, "%s", t);
        if (ImGui::IsItemHovered()) Hint("A scene is waiting for its launch: mute, solo and the group buttons set THAT scene, and sound from its first beat. The scene that plays now is not touched.");
    }
    y += hNext + 6.0f;
    const float goW = 116.0f, x2 = rx + goW + 8.0f, w2 = rightW - goW - 8.0f, arrow = 40.0f;
    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f));
    const Slot stutter[2] = {{ImVec2(rx, y), ImVec2(goW, hGo)}, {ImVec2(x2, y), ImVec2(w2, hGo)}};
    DrawStutter(app, stutter);
    y += hGo + 6.0f;
    auto name = [&](float ny, int i) {   // < name >
        const float x = i == 0 ? rx : i == 1 ? rx + arrow + 4.0f : rx + rightW - arrow;
        return Slot{ImVec2(x, ny), ImVec2(i == 1 ? rightW - 2.0f * arrow - 8.0f : arrow, hName)};
    };
    const float ny1 = y + hGo + 4.0f;
    const Slot fill[6] = {{ImVec2(x2, y), ImVec2(52.0f, hGo)}, name(ny1, 0), name(ny1, 1), name(ny1, 2), {ImVec2(x2 + 58.0f, y), ImVec2(w2 - 58.0f, hGo)}, {ImVec2(rx, y), ImVec2(goW, hGo)}};
    DrawFillRow(app, fill);
    y = ny1 + hName + 8.0f;
    const float ny2 = y + hGo + 4.0f;
    const Slot riser[5] = {name(ny2, 0), name(ny2, 1), name(ny2, 2), {ImVec2(x2, y), ImVec2(w2, hGo)}, {ImVec2(rx, y), ImVec2(goW, hGo)}};
    DrawRiserRow(app, riser);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(room);
}

} // namespace t8::desktop
