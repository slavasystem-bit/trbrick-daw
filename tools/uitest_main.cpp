// t8_uitest (audit v44.58 TEST-5): runs the REAL screen of the program with no window and clicks around in it.
//
// Before, the "UI tests" only searched the source code for text, so a panel could crash on the second click while every test was
// green (that is how the CHORD LAB crash of v44.44-45 got through). This test draws real frames with the very same function the
// program uses (DrawAppFrame, src/ui_desktop/Shell.cpp), with the same panels, the same AppState and the real sound engine
// (one buffer of audio is rendered after every frame, as the sound card would ask for it).
//
//   1. TOUR: every tab, every tool (MIX LAB, CHORD LAB, MASTER FX), every track selected, NOTES / SOUND / MIX on TRACK, the groove
//      window, the help screen, an empty and a filled track, playing and stopped, at three window sizes.
//      TOUCH TOUR: every page of the touch layout (TouchShell.cpp) at the size it is drawn for, every sound tab of every instrument:
//      labels fit, and every control is on the screen or can be scrolled to.
//   2. SWEEP: in 11 screen setups every control with a label is pressed once (the setup is made again before each press).
//   3. MONKEY: random clicks, double clicks, right clicks, drags, the wheel and keys (with and without Cmd / Shift / Option) all
//      over the screen, a few hundred frames per seed.
//
// It fails on: a crash (the process dies, CI shows it), any ImGui assertion (kept on here even in Release, see uitest_imconfig.h:
// unbalanced Begin/End, Push/Pop, ID clashes ...), the scene lock not held where the scene is changed, a NaN in the audio.
// The test is run by tools/run_tests.sh in a throw-away folder; HOME points into it and PATH is emptied, so a click on "Reveal in
// Finder" or "Choose folder" cannot open anything on the machine and every file the program writes stays in that folder.
//
//   t8_uitest [--seeds N] [--frames N]     (default 6 seeds x 500 frames)
#include "imgui.h"
#include "imgui_internal.h"
#include "AppBootstrap.h"
#include "core/Persistence.h"
#include "core/SampleLibrary.h"
#include "ui_desktop/PresetBrowser.h"
#include "ui_desktop/Shell.h"
#include "ui_desktop/SynthSync.h"
#include "ui_desktop/Visual.h"
#include "app/MidiMap.h"
#include "app/LaunchkeyDaw.h"

#include <functional>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <chrono>
#include <thread>
#include <vector>

using namespace t8;
using namespace t8::desktop;

namespace {
std::string g_phase = "start";
int g_frame = 0;
}

// ---- ImGui test-engine hooks: every control drawn in the current frame, with its rectangle and label ----
namespace {
struct SeenControl { ImGuiID id = 0; ImRect bb; std::string label; float textW = 0.0f; float fontPx = 0.0f; ImGuiItemStatusFlags flags = 0; ImGuiID window = 0; };
std::vector<SeenControl> g_seen;        // this frame
std::vector<SeenControl> g_lastFrame;   // the frame before (what is on screen now)
}
void ImGuiTestEngineHook_ItemAdd(ImGuiContext*, ImGuiID id, const ImRect& bb, const ImGuiLastItemData*) {
    if (id != 0) { SeenControl c{id, bb, std::string()}; if (ImGuiWindow* w = ImGui::GetCurrentWindowRead()) c.window = w->ID; g_seen.push_back(c); }
}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext*, ImGuiID id, const char* label, ImGuiItemStatusFlags flags) {
    if (!label) return;
    for (auto it = g_seen.rbegin(); it != g_seen.rend(); ++it) if (it->id == id) {
        it->label = label; it->flags = flags;
        it->textW = ImGui::CalcTextSize(label, nullptr, true).x;   // the visible part (before ##), in the font this control is drawn with
        it->fontPx = ImGui::GetFontSize();
        return;
    }
}
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) { return nullptr; }

void T8UiAssertFailed(const char* expr, const char* file, int line) {
    std::fprintf(stderr, "\nUITEST FAIL: ImGui assertion `%s` (%s:%d)\n  while: %s, frame %d\n", expr, file, line, g_phase.c_str(), g_frame);
    std::fflush(stderr);
    std::_Exit(3);
}

namespace {

struct Runner {
    Runner(AppState& a, ShellPanels& p, const DesktopFonts& f) : app(a), panels(p), fonts(f) {}
    AppState& app;
    ShellPanels& panels;
    DesktopFonts fonts;
    ImVec2 size{1440.0f, 900.0f};
    int lockMisses = 0, badAudio = 0, frames = 0, spaceFails = 0, learnFails = 0;
    int clicks = 0, clicksOnItems = 0, swept = 0;   // how many clicks landed on a button / field / grid cell (the test must really press things)
    std::vector<ImGuiID> pressed;        // every control that became active at least once
    std::vector<float> audio;

    // No renderer: the font textures are "uploaded" by marking them ready, the way a backend would after copying them.
    static void FakeTextures() {
        for (ImTextureData* tex : ImGui::GetPlatformIO().Textures) {
            if (tex->Status == ImTextureStatus_WantCreate) { tex->SetTexID(static_cast<ImTextureID>(1)); tex->SetStatus(ImTextureStatus_OK); }
            else if (tex->Status == ImTextureStatus_WantUpdates) tex->SetStatus(ImTextureStatus_OK);
            else if (tex->Status == ImTextureStatus_WantDestroy) { tex->SetTexID(ImTextureID_Invalid); tex->SetStatus(ImTextureStatus_Destroyed); }
        }
    }

    // One frame in the order of main.cpp: what arrived from the loader, the screen, then one buffer of sound.
    void Frame() {
        ++g_frame; ++frames;
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = size;
        io.DeltaTime = 1.0f / 60.0f;
        std::string msg, path;
        if (app.recorder.TakeResult(msg, path) || app.engine.Multitrack().TakeResult(msg, path)) app.SetStatus(msg);
        app.loader.Poll();
        app.PollSamplePick();
        if (app.statusMessageTimer > 0.0f) app.statusMessageTimer -= io.DeltaTime;
        app.SyncSceneKits();
        if (app.engine.ConsumeDspFault()) app.engine.ResetDsp();
        app.quitRequested = false;   // Cmd+Q / File > Quit only stop the program's loop; here the test goes on

        g_seen.clear();
        t8::desktop::vis::g_cutLabels = 0;   // the C5 fit check looks at the frame drawn now only
        ImGui::GetCurrentContext()->TestEngineHookItems = true;
        ImGui::NewFrame();
        DrawAppFrame(app, panels, fonts);   // the Mac or the touch layout, like the program
        ImGui::Render();
        g_lastFrame.swap(g_seen);
        if (const ImGuiID id = ImGui::GetCurrentContext()->ActiveId; id != 0 && std::find(pressed.begin(), pressed.end(), id) == pressed.end()) pressed.push_back(id);
        FakeTextures();
        app.TickDocument(io.DeltaTime);

        const int n = std::max(64, app.engine.SampleRate() / 60);
        audio.assign(static_cast<size_t>(n) * 2, 0.0f);
        AudioCallback(&app, reinterpret_cast<Uint8*>(audio.data()), n * 2 * static_cast<int>(sizeof(float)));
        for (float v : audio) if (!std::isfinite(v)) { ++badAudio; std::fprintf(stderr, "UITEST FAIL: NaN / inf in the audio while: %s, frame %d\n", g_phase.c_str(), g_frame); break; }

        const int miss = app.sequencer.SceneLockViolations();
        if (miss > 0) {
            ++lockMisses;
            std::fprintf(stderr, "UITEST FAIL: the scene was changed without the scene lock while: %s, frame %d\n", g_phase.c_str(), g_frame);
            app.sequencer.ResetSceneLockViolations();
        }
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }

    // ---- input, as the SDL backend would send it ----
    static void Mods(bool cmd, bool shift, bool alt) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, cmd);
        io.AddKeyEvent(ImGuiMod_Shift, shift);
        io.AddKeyEvent(ImGuiMod_Alt, alt);
    }
    void Key(ImGuiKey k, bool cmd = false, bool shift = false, bool alt = false) {
        ImGuiIO& io = ImGui::GetIO();
        Mods(cmd, shift, alt);
        io.AddKeyEvent(k, true);
        Frame();
        io.AddKeyEvent(k, false);
        Mods(false, false, false);
        Frame();
    }
    void Click(ImVec2 at, int button = 0, bool twice = false) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(at.x, at.y);
        Frame();
        ++clicks;
        if (ImGui::GetCurrentContext()->HoveredId != 0) ++clicksOnItems;
        for (int i = 0; i < (twice ? 2 : 1); ++i) {
            io.AddMouseButtonEvent(button, true); Frame();
            io.AddMouseButtonEvent(button, false); Frame();
        }
    }
    void Drag(ImVec2 from, ImVec2 to, int steps) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(from.x, from.y); Frame();
        io.AddMouseButtonEvent(0, true); Frame();
        for (int i = 1; i <= steps; ++i) {
            const float t = static_cast<float>(i) / steps;
            io.AddMousePosEvent(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            Frame();
        }
        io.AddMouseButtonEvent(0, false); Frame();
    }
    // Leaves no popup, text box, tool or help screen open (Esc twice, then a click on an empty spot of the tab row).
    void Calm() {
        Key(ImGuiKey_Escape);
        Key(ImGuiKey_Escape);
        app.helpOpen = false;
    }
};

// C5 (person's rule: everything fits, nothing overlaps): on the frame drawn now, every button-like control must show its whole
// label at no less than vis::kMinTextPt, and no two labelled controls of the same window may cover each other.
struct FitReport { std::vector<std::string> seen; int problems = 0; };
FitReport g_fit;
void CheckFit(const char* where) {
    auto note = [&](const std::string& msg) {
        if (std::find(g_fit.seen.begin(), g_fit.seen.end(), msg) != g_fit.seen.end()) return;
        g_fit.seen.push_back(msg); ++g_fit.problems;
        std::fprintf(stderr, "UITEST FAIL: %s  (%s)\n", msg.c_str(), where);
    };
    auto visible = [](const SeenControl& c) { const size_t h = c.label.find("##"); return c.label.substr(0, h); };
    std::vector<const SeenControl*> labelled;
    for (const SeenControl& c : g_lastFrame) {
        const std::string v = visible(c);
        if (v.empty() || v.find_first_not_of(' ') == std::string::npos || v == "cell" /* a step of the grid: no text is drawn */ || c.bb.GetWidth() < 1.0f || c.bb.GetHeight() < 1.0f) continue;
        // checkboxes, sliders, drags, inputs and tree nodes draw their label beside the frame: only plain buttons are measured
        if (c.flags & (ImGuiItemStatusFlags_Checkable | ImGuiItemStatusFlags_Openable | ImGuiItemStatusFlags_Inputable)) continue;
        labelled.push_back(&c);
        if (c.fontPx > 0.0f && c.fontPx + 0.01f < t8::desktop::vis::kMinTextPt) note("text below the minimum size: \"" + v + "\"");
        if (c.textW > c.bb.GetWidth() + 1.0f && c.bb.GetHeight() < 60.0f) note("label does not fit its button: \"" + v + "\"");
    }
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {   // the instrument panel and MASTER FX scroll only on a small window
        if (!w->WasActive || !w->ScrollbarY) continue;
        const std::string n = w->Name;
        if (n.find("/ContextChild") != std::string::npos || n.find("/MasterFxChild") != std::string::npos)
            note("a scrollbar appeared in " + n.substr(n.rfind('/') + 1, n.find('_', n.rfind('/')) - n.rfind('/') - 1) + " (something no longer fits)");
    }
    if (t8::desktop::vis::g_cutLabels > 0) {
        note(std::string("cell label cut even at the minimum size: \"") + t8::desktop::vis::g_lastCutLabel + "\"");
        t8::desktop::vis::g_cutLabels = 0;
    }
    for (size_t i = 0; i < labelled.size(); ++i)
        for (size_t j = i + 1; j < labelled.size(); ++j) {
            const SeenControl& a = *labelled[i]; const SeenControl& b = *labelled[j];
            if (a.window != b.window) continue;
            const float ox = std::min(a.bb.Max.x, b.bb.Max.x) - std::max(a.bb.Min.x, b.bb.Min.x);
            const float oy = std::min(a.bb.Max.y, b.bb.Max.y) - std::max(a.bb.Min.y, b.bb.Min.y);
            if (ox > 2.0f && oy > 2.0f) note("controls overlap: \"" + visible(a) + "\" and \"" + visible(b) + "\"");
        }
}

// A control that lies outside its window where nothing can bring it into view: the person never sees it (the DRIVE knob of MASTER FX
// on the 7-inch screen, 2026-12). Off by more than 15 % of its size counts.
void CheckReachable(const char* where, const ImVec2& screen) {
    for (const SeenControl& c : g_lastFrame) {
        const float w = c.bb.GetWidth(), h = c.bb.GetHeight();
        ImGuiWindow* win = ImGui::FindWindowByID(c.window);
        if (w < 2.0f || h < 2.0f || !win || win->IsFallbackWindow) continue;
        if (c.id == ImGui::GetWindowScrollbarID(win, ImGuiAxis_X) || c.id == ImGui::GetWindowScrollbarID(win, ImGuiAxis_Y)) continue;   // the bars lie at the edge by nature
        ImRect clip(ImVec2(0.0f, 0.0f), screen);
        bool canX = false, canY = false;
        for (ImGuiWindow* q = win; q; q = q->ParentWindow) {
            if (!(q->Flags & ImGuiWindowFlags_MenuBar)) clip.ClipWith(q->InnerClipRect);   // a menu bar lies outside the inner rectangle
            canY = canY || (q->ScrollMax.y > 0.0f && !(q->Flags & ImGuiWindowFlags_NoScrollWithMouse));
            canX = canX || (q->ScrollMax.x > 0.0f && (q->Flags & ImGuiWindowFlags_HorizontalScrollbar));
            if (!(q->Flags & ImGuiWindowFlags_ChildWindow)) break;
        }
        const float vx = std::max(0.0f, std::min(c.bb.Max.x, clip.Max.x) - std::max(c.bb.Min.x, clip.Min.x)) / w;
        const float vy = std::max(0.0f, std::min(c.bb.Max.y, clip.Max.y) - std::max(c.bb.Min.y, clip.Min.y)) / h;
        if ((vx > 0.85f || canX) && (vy > 0.85f || canY)) continue;
        const std::string msg = "control out of reach: \"" + c.label + "\" in " + win->Name;
        if (std::find(g_fit.seen.begin(), g_fit.seen.end(), msg) != g_fit.seen.end()) continue;
        g_fit.seen.push_back(msg); ++g_fit.problems;
        std::fprintf(stderr, "UITEST FAIL: %s, %.0f x %.0f at %.0f, %.0f, %.0f%% x %.0f%% of it on the screen  (%s)\n", msg.c_str(),
                     static_cast<double>(w), static_cast<double>(h), static_cast<double>(c.bb.Min.x), static_cast<double>(c.bb.Min.y), static_cast<double>(vx * 100.0f), static_cast<double>(vy * 100.0f), where);
    }
}

// Clicks the control `label` in the window whose name contains `window`; false = there is none on the screen.
bool Press(Runner& r, const char* label, const char* window) {
    for (const SeenControl& c : g_lastFrame) {
        const ImGuiWindow* w = ImGui::FindWindowByID(c.window);
        if (!w || !std::strstr(w->Name, window) || c.label.substr(0, c.label.find("##")) != label) continue;
        r.Click(c.bb.GetCenter());
        return true;
    }
    return false;
}

// Every tab of the one sound block, on every instrument and every engine, in the window `window`. `show` checks the page. Also: a cell
// must be on the tab where MIDI LEARN looks for it (SoundTabOfCell), or a learned knob would open the wrong tab.
int SoundTabs(Runner& r, const char* window, int firstTrack, int lastTrack, const std::function<void(const std::string&)>& show) {
    using namespace t8::desktop;
    AppState& app = r.app;
    const bool lab = std::strcmp(window, "chordsound") == 0;   // inside CHORD LAB there is no CHORDS tab
    int tabs = 0;
    for (int track = firstTrack; track <= lastTrack; ++track) {
        app.seqCursorTrack = track;
        const TrackType type = app.CurrentPattern().tracks[track].type;
        const bool chord = type == TrackType::Chord, synth = chord || type == TrackType::Synth;
        const int slot = chord ? t8::desktop::PatchIdxForTrack(track) : track - kNumDrumTracks;
        const SynthEngineType was = synth ? app.EditedPatch(chord, slot).engineType : SynthEngineType::Subtractive;
        for (int e = 0; e < (synth ? 4 : type == TrackType::Sampler ? 3 : 1); ++e) {
            const SynthEngineType eng = synth ? static_cast<SynthEngineType>(e) : SynthEngineType::Subtractive;
            if (synth) { SceneLock lock(app.sequencer.PatternMutex(), "UITEST"); app.EditedPatch(chord, slot).engineType = eng; app.PushEditedPatchToEngine(chord, slot); }
            if (type == TrackType::Sampler) { SamplerPatch sp = app.GetSampleTarget(-1); sp.mode = static_cast<uint8_t>(e); app.PutSampleTarget(-1, sp); }   // ONE-SHOT, SLICES, LOOP
            r.Frames(3);
            int here = 0;
            for (int tb = 0; tb < (chord && !lab ? kNumSoundTabs : kNumSoundTabs - 1); ++tb) {
                const std::string name = std::string("SOUND ") + TrackNameText(track) + (synth ? std::string(" ") + SynthEngineTypeName(eng) : std::string()) + " " + kSoundTabNames[tb];
                if (!Press(r, SoundTabLabel(tb, type, eng), window)) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: no tab %s in %s\n", name.c_str(), window); continue; }
                ++here;
                show(name);
                const midimap::State& mg = midimap::G();
                for (const auto& [key, seen] : mg.seen) {
                    if (seen.frame < mg.frame - 1) continue;
                    const int at = SoundTabOfCell(key, type, eng);
                    if (at < 0 && key.rfind("c:", 0) == 0 && !KeyIs(key, {"c:tvol", "c:tpan", "c:len", "c:tsw"})) {   // only OUTPUT is on no tab
                        ++g_fit.problems;
                        std::fprintf(stderr, "UITEST FAIL: MIDI LEARN does not know the tab of %s (%s)\n", key.c_str(), name.c_str());
                    }
                    if (at < 0 || at == tb) continue;
                    ++g_fit.problems;
                    std::fprintf(stderr, "UITEST FAIL: MIDI LEARN looks for %s on %s, it is on %s\n", key.c_str(), kSoundTabNames[at], name.c_str());
                }
            }
            tabs += here;
        }
        if (type == TrackType::Sampler) { SamplerPatch sp = app.GetSampleTarget(-1); sp.mode = 0; app.PutSampleTarget(-1, sp); }
        if (synth) { SceneLock lock(app.sequencer.PatternMutex(), "UITEST"); app.EditedPatch(chord, slot).engineType = was; app.PushEditedPatchToEngine(chord, slot); }
    }
    return tabs;
}

void Tour(Runner& r) {
    AppState& app = r.app;
    const ImVec2 sizes[] = {{1440.0f, 900.0f}, {800.0f, 520.0f}, {2560.0f, 1440.0f}};
    const AppState::Tool tools[] = {AppState::Tool::None, AppState::Tool::MixLab, AppState::Tool::ChordLab, AppState::Tool::MasterFx};
    for (const ImVec2& sz : sizes) {
        r.size = sz;
        for (int pass = 0; pass < 2; ++pass) {   // pass 0: the track is as the project left it; pass 1: with a brick, playing
            if (pass == 1) {
                SceneLock lock(app.sequencer.PatternMutex(), "UITEST");
                if (app.project.songChainLength == 0) app.ThrowIntoChain();
            }
            if (pass == 1 && !app.sequencer.IsPlaying()) app.sequencer.Play();
            for (int tab : {2, 1}) {
                app.uiTabRequest = tab;
                r.Frames(2);
                for (AppState::Tool t : tools) {
                    app.OpenTool(t);
                    for (int tr = 0; tr < kNumTracks; ++tr) {
                        char ph[160];
                        std::snprintf(ph, sizeof ph, "tour %gx%g %s tool %d track %d%s", sz.x, sz.y, tab == 2 ? "LIVE" : "TRACK", static_cast<int>(t), tr, pass ? " playing" : "");
                        g_phase = ph;
                        app.seqCursorTrack = tr;
                        r.Frames(2);
                        if (sz.x >= 1440.0f) CheckFit(ph);   // 1440x900 is also what a 1280x800 window lays out (AUTO zoom)
                        if (t == AppState::Tool::None && tab == 1)
                            for (int mode = 0; mode < 3; ++mode) { app.trackEditMode = mode; r.Frames(2); if (sz.x >= 1440.0f) CheckFit(ph); }
                        app.trackEditMode = 0;
                    }
                }
                app.OpenTool(AppState::Tool::None);
                g_phase = std::string("tour groove window / help / closed roll, ") + (tab == 2 ? "LIVE" : "TRACK");
                app.grooveViewOpen = true; r.Frames(3); app.grooveViewOpen = false;
                app.deskRollClosed = true; app.deskLanesClosed = true; r.Frames(3); app.deskRollClosed = false; app.deskLanesClosed = false;
                app.helpOpen = true; r.Frames(3); app.helpOpen = false;
                r.Frames(2);
            }
        }
        app.sequencer.Stop();
        r.Frames(2);
    }
    r.size = sizes[0];
    app.uiTabRequest = 2;
    r.Frames(4);
    auto show = [&](const std::string& name) { g_phase = "tour " + name; r.Frames(3); CheckFit(g_phase.c_str()); CheckReachable(g_phase.c_str(), r.size); };
    int tabs = SoundTabs(r, "ContextChild", 0, kNumTracks - 1, show);
    app.seqCursorTrack = kChordTrackIndex;
    app.OpenTool(AppState::Tool::ChordLab); r.Frames(30);
    if (Press(r, "ALL KNOBS...", "")) { tabs += SoundTabs(r, "chordsound", kChordTrackIndex, kChordTrackIndex, show); Press(r, "< BACK TO THE JAM", ""); }
    else { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: no ALL KNOBS in CHORD LAB\n"); }
    app.OpenTool(AppState::Tool::None); r.Frames(4);
    std::printf("tour: %d sound tabs\n", tabs);
    g_phase = "tour keys: tab, tools, help";
    for (ImGuiKey k : {ImGuiKey_Tab, ImGuiKey_M, ImGuiKey_M, ImGuiKey_C, ImGuiKey_Escape, ImGuiKey_F, ImGuiKey_F, ImGuiKey_Tab, ImGuiKey_Space, ImGuiKey_Space})
        r.Key(k);
}

// The first click in a list of sounds puts the sound on, a double-click does the same once and closes (one_look_controls).
void FirstClick(Runner& r) {
    AppState& app = r.app;
    auto fail = [&](bool ok, const char* what) { if (!ok) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: first click: %s\n", what); } };
    auto open = [&]() { for (const ImGuiPopupData& pd : ImGui::GetCurrentContext()->OpenPopupStack) if (pd.Window && pd.Window->Active) return true; return false; };
    auto items = [&](const char* label) { std::vector<ImVec2> v; for (const SeenControl& c : g_lastFrame) if (c.label == label) v.push_back(c.bb.GetCenter()); return v; };
    g_phase = "first click: kits";
    app.uiTabRequest = 2; app.OpenTool(AppState::Tool::None); app.seqCursorTrack = 0; r.Frames(3);
    auto kit = [&]() { return app.TrackKitFolder(app.project.currentPattern, 0); };
    app.kitBrowserRequest = true; r.Frames(5);
    std::vector<ImVec2> cards = items("##card");
    fail(cards.size() > 4, "no cards in the kit browser");
    if (cards.size() > 4) {
        std::string was = kit(); size_t undo = app.undoStack.size();
        const size_t a = app.KitFolders()[1] == was ? 2 : 1;
        r.Click(cards[a]); r.Frames(30);
        fail(kit() != was && app.undoStack.size() == undo + 1 && open(), "a click on a kit loads it in one Undo step and the window stays");
        was = kit(); undo = app.undoStack.size();
        r.Click(cards[a + 1], 0, true); r.Frames(30);
        fail(kit() != was && app.undoStack.size() == undo + 1 && !open(), "a double-click loads the kit once and closes");
    }
    r.Calm();
    g_phase = "first click: samples of the kit";
    app.OpenLibrary(AppState::LibTarget::Drum); r.Frames(8);
    const std::vector<ImVec2> sources = items("##r");   // THIS KIT is the first source
    if (!sources.empty()) r.Click(sources[0]);
    r.Frames(8);
    std::vector<ImVec2> rows = items("##row");
    for (int i = 0; i < 200 && rows.size() < 2; ++i) {   // the kit is read on the loader thread
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        r.Frame();
        rows = items("##row");
    }
    if (rows.size() >= 2) {
        const auto variant = [&]() { return static_cast<int>(app.CurrentPattern().tracks[0].defaultVariant); };
        size_t undo = app.undoStack.size();
        r.Click(rows[1]); r.Frames(30);
        const int v = variant();
        fail(app.undoStack.size() == undo + 1 && open(), "a click on a sample of the kit takes it in one Undo step and the window stays");
        { SceneLock lock(app.sequencer.PatternMutex(), "UITEST"); app.Undo(); }
        r.Frames(30);
        fail(variant() != v, "Undo takes the sample back");
        r.Click(rows[1]); r.Frames(30);
        fail(variant() == v, "after an Undo a click on the same sample takes it again");
        undo = app.undoStack.size();
        r.Click(rows[0], 0, true); r.Frames(30);
        fail(variant() != v && app.undoStack.size() == undo + 1 && !open(), "a double-click takes the sample once and closes");
    } else fail(false, "fewer than two samples listed for the kick of the kit");
    r.Calm();
}

// The touch layout (7-inch screen, 1024 x 576 points): every tab and page, every instrument on SOUND with every sound tab.
void TouchTour(Runner& r) {
    AppState& app = r.app;
    ShellPanels::Touch& t = r.panels.touch;
    app.sequencer.Stop();
    app.touchLayout = true;
    r.size = ImVec2(1024.0f, 576.0f);
    int pages = 0;
    auto show = [&](const std::string& name) {
        g_phase = "touch tour " + name;
        r.Frames(4);
        CheckFit(g_phase.c_str());
        CheckReachable(g_phase.c_str(), r.size);
        ++pages;
    };
    auto go = [&](int tab, AppState::Tool tool) { t.tab = tab; app.OpenTool(tool); t.lastTool = static_cast<int>(tool); };
    auto press = [&](const char* label, const char* window) { return Press(r, label, window); };
    static const char* const kLive[5] = {"STEPS", "NOTES", "LANES", "PERFORM", "DECKS"};
    for (int v = 0; v < 5; ++v)
        for (int track : {0, kNumDrumTracks, kChordTrackIndex, kSamplerTrackIndex}) {
            go(0, AppState::Tool::None); t.liveView = v; app.liveDecks = v == 4; app.seqCursorTrack = track;
            show(std::string("LIVE ") + kLive[v] + " " + TrackNameText(track));
        }
    app.liveDecks = false;
    {   // PERFORM (mockup touch_perform_mixer): two pages, nothing scrolls, every pad mutes and solos; also with own groups and a scene waiting
        t.liveView = 3; t.performPage = 0;
        auto expect = [&](bool ok, const char* what) { if (!ok) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: %s: %s\n", g_phase.c_str(), what); } };
        auto fits = [&](const std::string& name) {
            show(name);
            for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
                if (w->WasActive && std::strstr(w->Name, "TouchPerform")) expect(w->ScrollMax.x <= 0.0f && w->ScrollMax.y <= 0.0f, "the page is larger than its box");
        };
        auto pads = [&](const char* label, const char* window) {
            std::vector<ImRect> v;
            for (const SeenControl& c : g_lastFrame) {
                const ImGuiWindow* w = ImGui::FindWindowByID(c.window);
                if (w && std::strstr(w->Name, window) && c.label == label) v.push_back(c.bb);
            }
            return v;
        };
        auto count = [&](bool solo) { int n = 0; for (int i = 0; i < kNumTracks; ++i) n += (solo ? app.TrackIsSolo(i) : app.TrackIsMuted(i)) ? 1 : 0; return n; };
        auto eachPad = [&](const char* mute, const char* solo, const char* window, float minH) {
            const std::vector<ImRect> m = pads(mute, window), s = pads(solo, window);
            expect(m.size() == static_cast<size_t>(kNumTracks) && s.size() == m.size(), "a mute and a solo for each of the 12 instruments");
            for (const ImRect& b : m) {
                expect(b.GetHeight() >= minH, "a mute is too low for a finger");
                const int was = count(false);
                r.Click(b.GetCenter()); r.Frames(2);
                expect(std::abs(count(false) - was) == 1, "a tap mutes or unmutes one instrument");
                r.Click(b.GetCenter()); r.Frames(2);
                expect(count(false) == was, "a second tap takes it back");
            }
            for (const ImRect& b : s) {
                const int was = count(true);
                r.Click(b.GetCenter()); r.Frames(2);
                expect(count(true) != was, "S solos the instrument");
                r.Click(b.GetCenter()); r.Frames(2);
            }
        };
        const bool nextBar = app.quantizeSwitches;
        app.quantizeSwitches = false;
        fits("PERFORM LIVE");
        eachPad("##bar", "##solo", "TouchPerform", 50.0f);
        const auto groups = app.project.liveGroups;
        for (int n = 1; n <= Project::kNumLiveGroups; ++n) {
            app.project.liveGroups[static_cast<size_t>(n - 1)].bits = static_cast<uint16_t>(3u << n);
            fits("PERFORM LIVE, own groups " + std::to_string(n));
        }
        app.project.liveGroups = groups;
        t.performPage = 1; fits("PERFORM RANDOM / KIT");
        std::vector<ImVec2> oct;
        for (const SeenControl& c : g_lastFrame) if (c.label.find("##oct") != std::string::npos) oct.push_back(c.bb.GetCenter());
        expect(oct.size() == 3, "an OCT button for BASS, SYNTH 2 and SYNTH 3");
        for (const ImVec2& at : oct) {   // its window opens inside the screen
            r.Click(at); r.Frames(4);
            const auto& open = ImGui::GetCurrentContext()->OpenPopupStack;
            const ImGuiWindow* w = open.empty() ? nullptr : open.back().Window;
            expect(w != nullptr, "OCT opens its window");
            if (w) expect(ImRect(ImVec2(0, 0), r.size).Contains(w->Rect()), "the OCT window lies inside the screen");
            show("PERFORM RANDOM / KIT, OCT");
            r.Click(ImVec2(440.0f, 500.0f)); r.Frames(2);   // a tap beside it (the info line) closes it
        }
        t.performPage = 0;
        go(3, AppState::Tool::None); t.mixView = 0; r.Frames(4);
        eachPad("M", "S", "TouchMixNames", 22.0f);
        app.quantizeSwitches = nextBar;
        // a learned Launchkey pad whose button is on the other page brings its page up and presses it
        go(0, AppState::Tool::None); t.liveView = 3; t.performPage = 0; r.Frames(4);
        midimap::State& mg = midimap::G();
        for (const SeenControl& c : g_lastFrame) if (c.label == "NEXT BAR") {
            midimap::Binding b; b.key = midilearn::ButtonKey(c.id); b.label = "NEXT BAR"; b.area = "PERFORM"; b.tab = 2;
            mg.map.BindPad(0, 0, b);
        }
        t.performPage = 1; r.Frames(4);
        mg.Press(0, 0); r.Frames(4);
        expect(t.performPage == 0 && app.quantizeSwitches != nextBar, "a learned pad opens its page and presses its button");
        app.quantizeSwitches = nextBar;
        mg.map.ResetAll();
        go(0, AppState::Tool::None); t.liveView = 0;
    }
    for (int page = 1; page < 3; ++page) { t.stepsPage = page; show("LIVE STEPS page " + std::to_string(page)); }
    t.stepsPage = 0;
    t.songSheet = true; show("SONG sheet"); t.songSheet = false;
    go(1, AppState::Tool::None);
    int tabsSeen = SoundTabs(r, "TouchContext", 0, kNumTracks - 1, show);
    app.seqCursorTrack = kChordTrackIndex;
    go(2, AppState::Tool::ChordLab); r.Frames(10); show("CHORDS");
    press("PLAY \xC2\xB7 SOUND", ""); show("CHORDS play");
    for (const char* mode : {"ARP", "STRUM", "RHYTHM", "STACK"}) { if (press(mode, "")) show(std::string("CHORDS play ") + mode); }
    if (press("ALL KNOBS...", "")) { tabsSeen += SoundTabs(r, "chordsound", kChordTrackIndex, kChordTrackIndex, show); press("< BACK TO THE JAM", ""); r.Frames(3); press("WHAT FITS", ""); }
    else { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: no ALL KNOBS in CHORDS\n"); }
    t.mixView = 0; go(3, AppState::Tool::None); show("MIXER");
    t.mixView = 1; go(3, AppState::Tool::MixLab); r.Frames(30); show("MIX LAB");
    for (const char* page : {"FIXES", "BALANCE", "WHO KEEPS", "CHANNEL"}) if (press(page, "")) show(std::string("MIX LAB ") + page);
    t.mixView = 2; go(3, AppState::Tool::MasterFx);
    for (const char* page : {"MASTER CHAIN", "DELAY  REVERB  DRIVE"}) {
        show("MASTER FX");
        if (!press(page, "TouchMasterFx")) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: no tab %s in MASTER FX\n", page); }
        show(std::string("MASTER FX ") + page);
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::strstr(w->Name, "TouchMasterFx") && w->ScrollMax.y > 0.0f) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: MASTER FX %s scrolls by %.0f\n", page, static_cast<double>(w->ScrollMax.y)); }
    }
    {   // the tab follows the turned knob: a learned one on the hidden tab (both ways), and the Launchkey's own delay
        midimap::State& mg = midimap::G();
        const auto keyOf = [&](const char* label) { for (const auto& e : mg.seen) if (e.second.label == label && mg.Find(e.first)) return e.first; return std::string(); };
        const auto expect = [&](bool ok, const char* what) { if (!ok) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: MASTER FX tabs: %s\n", what); } };
        const auto learned = [&](const std::string& key, const char* label, int delta) {
            midimap::Binding b; b.key = key; b.label = label; b.tab = 2; b.tool = static_cast<int>(AppState::Tool::MasterFx);
            mg.map.Bind(1, 2, b);
            mg.Turn(1, 2, delta); r.Frames(5);
        };
        const std::string time = keyOf("TIME");
        press("MASTER CHAIN", "TouchMasterFx"); r.Frames(3);
        const std::string ceiling = keyOf("CEILING");
        expect(time.rfind("v:", 0) == 0 && !ceiling.empty(), "DELAY TIME and CEILING can be learned, as knobs of MASTER FX");
        const int division = app.project.fx.delayDivisionIndex;
        learned(time, "TIME", division > 0 ? -1 : 1);
        expect(app.project.fx.delayDivisionIndex != division, "a learned DELAY TIME turns while MASTER CHAIN is open");
        const float db = app.project.fx.master.ceilingDb;
        learned(ceiling, "CEILING", db < -1.0f ? 3 : -3);
        expect(app.project.fx.master.ceilingDb != db, "a learned CEILING turns while the effects are open");
        LaunchkeyDaw::ShowInDaw(app, lk::kMoreSlot0 + lk::kMoreDlyTime); r.Frames(3);
        expect(mg.Find(time) != nullptr, "the Launchkey's DELAY TIME opens the tab of the effects");
        mg.map.ResetAll(); mg.pending.clear(); mg.message.clear();
    }
    go(4, AppState::Tool::None);
    for (int mode = 0; mode < 3; ++mode) { app.trackEditMode = mode; show("TRACK mode " + std::to_string(mode)); }
    app.trackEditMode = 0;
    go(5, AppState::Tool::None); show("MENU");
    t = ShellPanels::Touch{};
    app.OpenTool(AppState::Tool::None);
    app.touchLayout = false;
    r.size = ImVec2(1440.0f, 900.0f);
    r.Frames(3);
    std::printf("touch tour: %d pages, %d sound tabs\n", pages, tabsSeen);
}

// The PRESET field shows the preset the instrument sounds like in the scene that is open: another scene, a turned knob and an undo
// change it (it used to show the preset picked last, whatever the scene).
void PresetNames(Runner& r) {
    AppState& app = r.app;
    g_phase = "preset names";
    auto expect = [&](bool ok, const char* what) { if (!ok) { ++g_fit.problems; std::fprintf(stderr, "UITEST FAIL: preset name: %s\n", what); } };
    PresetBrowser b;
    const auto& all = AllSynthPresets();
    const int first = app.project.currentPattern, other = (first + 1) % kNumLiveScenes;
    SceneLock lock(app.sequencer.PatternMutex(), "UITEST");
    SynthPatch& here = app.project.patterns[static_cast<size_t>(first)].synthPatches[0];
    SynthPatch& there = app.project.patterns[static_cast<size_t>(other)].synthPatches[0];
    const SynthPatch keepHere = here, keepThere = there;
    here = all[0].patch; there = all[1].patch;
    expect(b.IndexOf(app, here, -1) == 0 && b.IndexOf(app, there, 0) == 1, "each scene shows its own preset");
    for (size_t i = 0; i < all.size(); ++i) if (b.IndexOf(app, all[i].patch, static_cast<int>(i)) != static_cast<int>(i)) expect(false, all[i].name);
    here.cutoffHz *= 1.1f;
    expect(b.IndexOf(app, here, 0) == -1, "a turned knob makes it a custom sound");
    here = keepHere; there = keepThere;
}

// Every labelled control on the screen, pressed once each, in each screen setup (TEST-5 review: random clicks alone found the
// missing scene locks only after ~60 seeds). Before each press the setup is made again, after it Esc twice closes what opened.
void Sweep(Runner& r) {
    AppState& app = r.app;
    struct Setup { const char* name; int tab; AppState::Tool tool; int mode; int track; };
    const Setup setups[] = {
        {"LIVE", 2, AppState::Tool::None, 0, 0}, {"LIVE synth", 2, AppState::Tool::None, 0, 7},
        {"LIVE MIX LAB", 2, AppState::Tool::MixLab, 0, 0}, {"LIVE CHORD LAB", 2, AppState::Tool::ChordLab, 0, 9},
        {"LIVE MASTER FX", 2, AppState::Tool::MasterFx, 0, 0},
        {"TRACK NOTES", 1, AppState::Tool::None, 0, 0}, {"TRACK NOTES synth", 1, AppState::Tool::None, 0, 7},
        {"TRACK SOUND drum", 1, AppState::Tool::None, 1, 0}, {"TRACK SOUND synth", 1, AppState::Tool::None, 1, 7},
        {"TRACK MIX", 1, AppState::Tool::None, 2, 0}, {"TRACK CHORD LAB", 1, AppState::Tool::ChordLab, 0, 9},
    };
    r.size = ImVec2(1440.0f, 900.0f);
    for (const Setup& su : setups) {
        auto setUp = [&]() {
            if (su.tab == 1 && app.project.songChainLength == 0) { SceneLock lock(app.sequencer.PatternMutex(), "UITEST"); app.ThrowIntoChain(); }
            app.helpOpen = false;
            app.uiTabRequest = su.tab;
            app.OpenTool(su.tool);
            app.trackEditMode = su.mode;
            app.seqCursorTrack = su.track;
            app.grooveViewOpen = false;
            r.Frames(2);
        };
        setUp();
        std::vector<SeenControl> controls;
        for (const SeenControl& c : g_lastFrame) {
            const std::string head = c.label.substr(0, 3);
            if (c.label.empty() || (head.compare(0, 2, "##") == 0 && head != "##<" && head != "##>" && head != "##x")) continue;   // the drawn arrows and crosses too
            if (c.bb.GetWidth() < 2.0f || c.bb.GetHeight() < 2.0f || c.bb.Max.x < 0 || c.bb.Max.y < 0 || c.bb.Min.x > r.size.x || c.bb.Min.y > r.size.y) continue;
            bool dup = false;
            for (const SeenControl& d : controls) if (d.id == c.id) dup = true;
            if (!dup) controls.push_back(c);
        }
        for (const SeenControl& c : controls) {
            const std::string shown = c.label.substr(0, c.label.find("##"));
            g_phase = std::string("sweep ") + su.name + ": press \"" + shown + "\"";
            setUp();
            const SeenControl* now = nullptr;
            for (const SeenControl& d : g_lastFrame) if (d.id == c.id) now = &d;
            if (!now) continue;   // gone after an earlier press changed the screen
            r.Click(now->bb.GetCenter());
            ++r.swept;
            r.Calm();
        }
    }
    app.OpenTool(AppState::Tool::None);
    app.trackEditMode = 0;
    r.Frames(2);
}

void Monkey(Runner& r, unsigned seed, int frames) {
    std::mt19937 rng(seed);
    r.app.touchLayout = false;   // a seed before may have pressed View > Touch Layout: each one starts on the Mac layout
    auto R = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    auto P = [&]() { return ImVec2(static_cast<float>(R(static_cast<int>(r.size.x))), static_cast<float>(R(static_cast<int>(r.size.y)))); };
    static const ImGuiKey keys[] = {
        ImGuiKey_Space, ImGuiKey_Escape, ImGuiKey_Tab, ImGuiKey_Enter, ImGuiKey_Delete, ImGuiKey_Backspace,
        ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
        ImGuiKey_A, ImGuiKey_C, ImGuiKey_D, ImGuiKey_F, ImGuiKey_M, ImGuiKey_R, ImGuiKey_V, ImGuiKey_Z, ImGuiKey_X,
        ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5, ImGuiKey_6, ImGuiKey_7, ImGuiKey_8, ImGuiKey_9, ImGuiKey_0,
        ImGuiKey_Q, ImGuiKey_W, ImGuiKey_E, ImGuiKey_T, ImGuiKey_Y, ImGuiKey_U, ImGuiKey_I, ImGuiKey_O, ImGuiKey_P,
        ImGuiKey_Slash, ImGuiKey_Minus, ImGuiKey_Equal, ImGuiKey_LeftBracket, ImGuiKey_RightBracket,
    };
    const int start = r.frames;
    int action = 0;
    while (r.frames - start < frames) {
        char ph[96];
        std::snprintf(ph, sizeof ph, "monkey seed %u action %d", seed, action++);
        g_phase = ph;
        const int a = R(100);
        if (a < 40) r.Click(P());
        else if (a < 48) r.Click(P(), 0, true);
        else if (a < 54) r.Click(P(), 1);
        else if (a < 64) { const ImVec2 f = P(); r.Drag(f, ImVec2(f.x + static_cast<float>(R(301) - 150), f.y + static_cast<float>(R(301) - 150)), 2 + R(6)); }
        else if (a < 70) { const ImVec2 at = P(); ImGui::GetIO().AddMousePosEvent(at.x, at.y); ImGui::GetIO().AddMouseWheelEvent(0.0f, static_cast<float>(R(5) - 2)); r.Frame(); }
        else if (a < 92) {
            const ImGuiKey k = keys[R(static_cast<int>(sizeof keys / sizeof keys[0]))];
            const int m = R(10);   // mostly plain keys; some with Cmd, Shift or Option
            r.Key(k, m == 7 || m == 9, m == 8 || m == 9, m == 6);
        }
        else if (a < 97) { r.app.uiTabRequest = 1 + R(2); r.Frame(); }
        else r.Calm();
        if (R(40) == 0) { r.size = ImVec2(static_cast<float>(800 + R(1761)), static_cast<float>(520 + R(921))); }   // the window is resized
    }
    r.Calm();
}

// Space = play / stop on every screen, with every tool open, after chords were played live in CHORD LAB, and when the UI missed
// the key-up of an earlier Space (urgent bug 2026-11-27: on a Mac Space stopped working after CHORD LAB).
void SpaceKey(Runner& r) {
    AppState& app = r.app;
    auto expectToggle = [&](const char* what) {
        const bool was = app.sequencer.IsPlaying();
        r.Key(ImGuiKey_Space);
        if (app.sequencer.IsPlaying() == was) { ++r.spaceFails; std::fprintf(stderr, "UITEST FAIL: Space did not %s: %s\n", was ? "stop" : "start", what); }
    };
    const AppState::Tool tools[] = {AppState::Tool::None, AppState::Tool::MixLab, AppState::Tool::ChordLab, AppState::Tool::MasterFx};
    for (int tab : {2, 1}) {
        if (tab == 1 && app.project.songChainLength == 0) { SceneLock lock(app.sequencer.PatternMutex(), "UITEST"); app.ThrowIntoChain(); }
        for (AppState::Tool t : tools) {
            char ph[96]; std::snprintf(ph, sizeof ph, "space: %s, tool %d", tab == 2 ? "LIVE" : "TRACK", static_cast<int>(t));
            g_phase = ph;
            app.uiTabRequest = tab; app.OpenTool(t); r.Frames(3);
            expectToggle(ph); r.Frames(20); expectToggle(ph);
        }
        // chords played in CHORD LAB: heard while stopped, live while the loop plays
        app.uiTabRequest = tab; app.OpenTool(AppState::Tool::ChordLab); r.Frames(3);
        g_phase = std::string("space after chords in CHORD LAB, ") + (tab == 2 ? "LIVE" : "TRACK");
        std::vector<ImVec2> chips;
        for (const SeenControl& c : g_lastFrame) if (c.label == "##chip") chips.push_back(c.bb.GetCenter());
        if (chips.empty()) { ++r.spaceFails; std::fprintf(stderr, "UITEST FAIL: no chord chips in CHORD LAB\n"); }
        for (size_t i = 0; i < chips.size() && i < 3; ++i) { r.Click(chips[i]); r.Frames(5); }
        expectToggle(g_phase.c_str());
        for (size_t i = 3; i < chips.size() && i < 6; ++i) { r.Click(chips[i]); r.Frames(30); }
        expectToggle(g_phase.c_str());
        // a right-click on a chord of the loop opens its menu; after Esc Space works again (the menu used to be opened under the
        // wrong id: it never showed and every key stayed dead)
        app.sequencer.Stop(); r.Frames(2);
        if (!chips.empty()) { r.Click(chips[0], 0, true); r.Frames(3); }   // double-click: the chord goes into the loop
        std::vector<ImVec2> blocks;
        for (const SeenControl& c : g_lastFrame) if (c.label == "##blk") blocks.push_back(c.bb.GetCenter());
        if (blocks.empty()) { ++r.spaceFails; std::fprintf(stderr, "UITEST FAIL: no chord in the CHORD LAB loop to right-click\n"); }
        else {
            g_phase = std::string("space after the right-click menu of a loop chord, ") + (tab == 2 ? "LIVE" : "TRACK");
            r.Click(blocks[0], 1); r.Frames(2);
            bool shown = false;
            for (const ImGuiPopupData& pd : ImGui::GetCurrentContext()->OpenPopupStack) if (pd.Window && pd.Window->Active) shown = true;
            if (!shown) { ++r.spaceFails; std::fprintf(stderr, "UITEST FAIL: the right-click menu of a loop chord did not show\n"); }
            r.Key(ImGuiKey_Escape); r.Frames(2);
            expectToggle(g_phase.c_str());
        }
        app.sequencer.Stop(); app.OpenTool(AppState::Tool::None); r.Frames(2);
    }
    // the key-up of a Space got lost: the UI still holds Space, the window reports a new press
    g_phase = "space after a lost key-up";
    app.uiTabRequest = 2; r.Frames(2);
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Space, true); ++app.spaceDownsRaw; r.Frame();   // starts
    r.Frames(3);
    const bool was = app.sequencer.IsPlaying();
    ++app.spaceDownsRaw; r.Frame();   // a new press, no key-up in between
    if (app.sequencer.IsPlaying() == was) { ++r.spaceFails; std::fprintf(stderr, "UITEST FAIL: Space after a lost key-up did nothing\n"); }
    io.AddKeyEvent(ImGuiKey_Space, false); r.Frame();
    app.sequencer.Stop(); r.Frames(2);
}

// MIDI LEARN (approved mockup midi_learn): a click in MIDI MAP mode picks a knob and changes nothing, a turned Launchkey knob then
// turns it through the same code a drag goes through (one undo step), and a learned knob on a hidden tab brings that tab up.
void MidiLearn(Runner& r) {
    AppState& app = r.app;
    midimap::State& mg = midimap::G();
    auto fail = [&](const char* what) { ++r.learnFails; std::fprintf(stderr, "UITEST FAIL: midi learn: %s\n", what); };
    g_phase = "midi learn";
    app.uiTabRequest = 2; app.OpenTool(AppState::Tool::None); app.seqCursorTrack = kNumDrumTracks; r.Frames(3);   // LIVE, Bass
    r.Key(ImGuiKey_M, true);
    if (!mg.on) { fail("Cmd+M did not turn MIDI MAP on"); return; }
    ImVec2 at(-1, -1);
    for (const SeenControl& c : g_lastFrame) if (c.label == "##cell" && c.bb.Min.y > 500.0f) { at = c.bb.GetCenter(); break; }   // a cell of the instrument block
    if (at.x < 0) { fail("no instrument cell on the screen"); return; }
    const size_t undoBefore = app.undoStack.size();
    r.Drag(at, ImVec2(at.x, at.y - 40.0f), 6);   // a drag in MIDI MAP mode only picks the knob
    if (mg.armed.Empty() || mg.armed.key.rfind("c:", 0) != 0) { fail("a click on a cell did not arm it"); return; }
    if (app.undoStack.size() != undoBefore) fail("a drag in MIDI MAP mode changed the value");
    const std::string key = mg.armed.key;
    const midimap::Seen* s0 = mg.Find(key);
    const std::string before = s0 ? s0->text : std::string();
    mg.Turn(0, 2, 1);   // the Launchkey's knob 3 turns: learned
    if (mg.map.At(0, 2).key != key) fail("turning a knob did not learn it");
    r.Key(ImGuiKey_Escape);
    if (mg.on) fail("Esc did not leave MIDI MAP");
    const int dir = before.find("100") != std::string::npos ? -1 : 1;
    for (int i = 0; i < 6; ++i) { mg.Turn(0, 2, dir * 2); r.Frame(); }
    r.Frames(2);
    const midimap::Seen* s1 = mg.Find(key);
    if (s1 == nullptr || s1->text == before) fail("the learned knob did not turn the cell");
    if (app.undoStack.size() != undoBefore + 1) { char b[96]; std::snprintf(b, sizeof b, "one turn should be one undo step (got %d)", static_cast<int>(app.undoStack.size() - undoBefore)); fail(b); }
    // a learned cell on another tab of the instrument block: the tab comes up and the cell turns
    // PAN stands in OUTPUT and in a four: learned on the drum's VOICE tab, it turns the bass too, and the tab stays
    app.seqCursorTrack = kNumDrumTracks; r.Frames(3);
    const float pan0 = app.EditMixer().tracks[kNumDrumTracks].pan;
    midimap::Binding pan; pan.key = "c:tpan"; pan.label = "PAN"; pan.tab = 2; pan.panelTab = "VOICE";
    mg.map.Bind(1, 1, pan);
    mg.Turn(1, 1, 3); r.Frames(4);
    if (app.EditMixer().tracks[kNumDrumTracks].pan == pan0) fail("PAN learned on a drum does not turn the bass");
    if (mg.Find("c:vpan") != nullptr) fail("the second PAN has a MIDI LEARN key of its own");
    midimap::Binding cut; cut.key = "c:p:CUTOFF"; cut.label = "CUTOFF"; cut.tab = 2; cut.panelTab = "FILTER";
    mg.map.Bind(1, 0, cut);
    mg.Turn(1, 0, -3); r.Frames(4);
    if (mg.Find("c:p:CUTOFF") == nullptr) fail("a learned cell on a hidden tab was not brought up");
    if (!mg.pending.empty()) fail("a turn still waits after its knob came up");
    mg.map.ResetAll(); mg.on = false; mg.armed = midimap::Binding{}; mg.message.clear();
    r.Calm();
}

} // namespace

int main(int argc, char** argv) {
    int seeds = 6, frames = 500;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seeds") seeds = std::max(0, std::atoi(argv[++i]));
        else if (a == "--frames") frames = std::max(10, std::atoi(argv[++i]));
    }
    // Everything the program writes (projects, recordings, settings, Library) goes into the test's own folder; with no PATH, a
    // click on "Reveal" / "Choose folder" cannot start Finder, a file dialog or any other program.
    const std::string here = CurrentDir();
    const std::string home = here + "/uitest_home";
    setenv("HOME", home.c_str(), 1);
    setenv("TRB_DATA_DIR", (home + "/Documents/TR-Brick").c_str(), 1);
    setenv("TRB_SERVICE_DIR", (home + "/service").c_str(), 1);
    setenv("PATH", (here + "/uitest_no_programs").c_str(), 1);
    userdirs::EnsureDirs();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;   // FakeTextures() plays the renderer
    io.ConfigErrorRecoveryEnableAssert = true;
    DesktopFonts fonts = LoadDesktopFonts(io);
    ApplyDarkDawTheme(ImGui::GetStyle());

    auto appPtr = std::make_unique<AppState>();   // AppState is large: not on the stack
    AppState& app = *appPtr;
    app.projectPath = userdirs::UntitledPath();
    app.project.kitFolder = "kits/acid_v2";
    app.engine.Init(kSampleRate);
    app.recorder.Init(kSampleRate);
    if (app.engine.GetKit()->LoadFromFolder(app.project.kitFolder, kSampleRate) < kNumDrumTracks)
        std::fprintf(stderr, "uitest: the kit did not load (run from the repository root, see tools/run_tests.sh)\n");
    app.engine.Risers().LoadFromFolder("kits/risers", kSampleRate);
    app.StartSound();
    app.MarkSaved();
    app.sequencer.SetSongFollowsEdit(false);
    app.loader.Start();

    ShellPanels panels;
    Runner r{app, panels, fonts};
    r.Frames(3);
    SpaceKey(r);
    MidiLearn(r);
    PresetNames(r);
    FirstClick(r);
    Tour(r);
    TouchTour(r);
    Sweep(r);
    const int tourFrames = r.frames;
    for (int s = 1; s <= seeds; ++s) Monkey(r, static_cast<unsigned>(s), frames);

    app.sequencer.Stop();
    app.recorder.Shutdown();
    app.engine.Multitrack().Shutdown();
    app.loader.Stop();
    ImGui::DestroyContext();

    std::printf("uitest: %d frames (tour + sweep %d, %d labelled controls pressed one by one; monkey %d seeds x %d), %d clicks (%d on a control), %zu different controls pressed, scene lock misses %d, bad audio blocks %d, Space failures %d\n",
                r.frames, tourFrames, r.swept, seeds, frames, r.clicks, r.clicksOnItems, r.pressed.size(), r.lockMisses, r.badAudio, r.spaceFails);
    std::printf("midi learn: %d failure(s)\n", r.learnFails);
    // a test that clicks into nothing proves nothing: at least one click in five must land on a control and many different ones must be pressed
    const bool reached = r.swept >= 100 && (seeds == 0 || (r.clicksOnItems * 5 > r.clicks && r.pressed.size() >= 50));
    if (!reached) std::printf("UITEST FAIL: the clicks did not reach the controls (is the screen drawn?)\n");
    if (app.orphanPopupsClosed > 0) std::printf("UITEST FAIL: %d popup(s) opened under one id and drawn under another (see 'closed a popup that was never drawn' above)\n", app.orphanPopupsClosed);
    const bool ok = r.learnFails == 0 && g_fit.problems == 0 && r.lockMisses == 0 && r.badAudio == 0 && r.spaceFails == 0 && app.orphanPopupsClosed == 0 && reached;
    std::printf("fit: %d problem(s) (labels cut, text below %.0f pt, overlapping controls)\n", g_fit.problems, t8::desktop::vis::kMinTextPt);
    std::printf("%s\n", ok ? "UI TEST PASSED" : "UI TEST FAILED");
    return ok ? 0 : 1;
}
