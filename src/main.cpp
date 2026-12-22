// trbrick_daw_desktop: the Mac mouse+keyboard DAW. One borderless ImGui shell
// fills the window; the LIVE screen (header, scenes+chain, sequencer + mixer /
// piano roll, context block, random/kit + live) is the whole performance
// surface. Keyboard shortcuts live in ui_desktop/Shortcuts.cpp.
#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "core/AudioEngine.h"
#include "core/Sequencer.h"
#include "core/Persistence.h"
#include "core/SampleLibrary.h"
#include "app/AppState.h"
#include "app/AudioSettings.h"
#include "app/MidiKeyTarget.h"
#include "app/LaunchkeyDaw.h"
#include "app/MidiMap.h"
#include "app/WorkflowLog.h"
#include "platform/AudioOut.h"
#include "platform/MidiInput.h"
#include "platform/ScreenKeyboard.h"
#include "ui_desktop/DesktopTheme.h"
#include "ui_desktop/Shell.h"
#include "ui_desktop/HeaderPanel.h"
#include "ui_desktop/MenuBar.h"
#include "ui_desktop/ChainPanel.h"
#include "ui_desktop/ChordLabPanel.h"
#include "ui_desktop/BricksPanel.h"
#include "ui_desktop/SequencerPanel.h"
#include "ui_desktop/MixerPanel.h"
#include "ui_desktop/MixLabPanel.h"
#include "ui_desktop/LanePanel.h"
#include "ui_desktop/GroovePanel.h"
#include "ui_desktop/PianoRollPanel.h"
#include "ui_desktop/ContextPanel.h"
#include "ui_desktop/SoundPanel.h"
#include "ui_desktop/BottomPanel.h"
#include "ui_desktop/LiveLayout.h"
#include "ui_desktop/Shortcuts.h"
#include "ui_desktop/MixerSync.h"
#include "ui_desktop/InfoLine.h"
#include "ui_desktop/HelpScreen.h"
#include "ui_desktop/DocumentDialogs.h"
#include "ui_desktop/TouchKeyboard.h"
#include "imgui_internal.h"
#include "AppBootstrap.h" // FileExists/IsDir/CurrentDir/ChdirToProjectRoot/AudioCallback

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <mutex>
#include <algorithm>
#include <fstream>

using namespace t8;
using namespace t8::desktop;

namespace {
// Launchkey: the keys play the selected instrument on CoreMIDI's thread (app/MidiKeys.h, part 1); the pads, knobs and buttons of
// the DAW port wait in a ring for the screen thread (app/LaunchkeyDaw.h, part 2).
struct MidiContext {
    MidiKeyPlayer keys;
    MidiParser keysParser;     // only CoreMIDI's thread touches the two parsers
    MidiParser dawParser;
    MidiMsgRing dawRing;       // CoreMIDI's thread writes, the screen reads
    MidiMsgRing keysCcRing;    // CC messages of the keys port the keys do not use: written in the status line (finding the buttons' numbers)
    MidiMsgRing keysNoteRing;  // the keys' note-ons, also for the screen: the SEQ pad page (a held step pad + a key = that step's note)
    std::atomic<int> pitch{-1};   // the pitch strip's latest value (0..16383), -1 = no new one; the screen takes it
    AudioEngine* engine = nullptr;
    SceneMutex* scene = nullptr;
};
void OnMidiBytes(void* ctx, midi::PortKind kind, const uint8_t* bytes, int len) {
    MidiContext* m = static_cast<MidiContext*>(ctx);
    if (kind == midi::PortKind::Daw) { m->dawParser.Feed(bytes, len, [m](const MidiMsg& msg) { m->dawRing.Push(msg); }); return; }
    if (kind != midi::PortKind::Keys) return;
    m->keysParser.Feed(bytes, len, [m](const MidiMsg& msg) {
        if (msg.Type() == 0xE0) { m->pitch.store(msg.d1 | (msg.d2 << 7), std::memory_order_relaxed); return; }   // the screen reads it
        if (msg.Type() == 0xB0 && (msg.d2 > 0 || msg.d1 == lk::kArpCc) && msg.d1 != 1 && msg.d1 != 64 && msg.d1 < 120) m->keysCcRing.Push(msg);   // not mod / sustain / mode
        if (msg.Type() == 0x90 && msg.d2 > 0) m->keysNoteRing.Push(msg);   // lock-free, full = dropped (the keys still play)
        m->keys.OnMessage(msg, *m->engine, *m->scene);
    });
}
} // namespace

int main(int argc, char** argv) {
    ChdirToProjectRoot(argv[0]);

    // v44.14: the user's files live in Documents/TR-Brick (Projects, Recordings), not next to the program. Older versions kept
    // them in the program folder: copy them over once (nothing is deleted there).
    userdirs::EnsureDirs();
    {   // U8c: beats, synth presets and favourites move into Documents/TR-Brick/Library
        const userdirs::LibraryMigration lm = userdirs::MigrateLibrary(".");
        if (lm.ran && lm.beats + lm.presets + lm.favorites > 0)
            std::fprintf(stderr, "Copied to %s: %d beats, %d synth presets, %d favourite lists.\n", userdirs::LibraryDir().c_str(), lm.beats, lm.presets, lm.favorites);
    }
    {
        const userdirs::MigrationResult mig = userdirs::MigrateLegacy(".");
        if (mig.ran && mig.projects + mig.recordings + mig.backups > 0)
            std::fprintf(stderr, "Copied earlier files to %s: %d projects, %d recordings/exports, %d backups.\n",
                         userdirs::Root().c_str(), mig.projects, mig.recordings, mig.backups);
    }

    std::string projectPath;
    std::string kitFolder = "kits/acid_v2";
    bool kitFolderExplicit = false;
    bool projectExplicit = false;
    bool fullscreen = false;   // --fullscreen: the whole screen, no window frame (the Raspberry Pi's touch display, tools/pi/)
    int layoutArg = -1;        // --touch / --desktop: the layout for this run (else the one remembered in ui_settings.cfg)
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--project" && i + 1 < argc) { projectPath = argv[++i]; projectExplicit = true; }
        else if (a == "--kit" && i + 1 < argc) { kitFolder = argv[++i]; kitFolderExplicit = true; }
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--touch") layoutArg = 1;
        else if (a == "--desktop") layoutArg = 0;
    }

#if defined(__linux__)
    // Under Wayland (the Pi's desktop) the window is a Wayland one, not an X11 one through XWayland: with a fractional desktop scale
    // (sem's Pi: 125 %) the compositor stretched the X11 window's picture (blurry); a Wayland window is drawn at the screen's
    // own pixels (fractional-scale protocol, SDL 2.28+). TRB_X11=1 or SDL_VIDEODRIVER keeps the old way; if Wayland fails: X11.
    const bool tryWayland = std::getenv("WAYLAND_DISPLAY") && !std::getenv("SDL_VIDEODRIVER") && !std::getenv("TRB_X11");
    if (tryWayland) SDL_SetHint(SDL_HINT_VIDEODRIVER, "wayland");
#else
    const bool tryWayland = false;
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        bool ok = false;
        if (tryWayland) {
            std::fprintf(stderr, "SDL_Init on Wayland failed (%s): trying X11\n", SDL_GetError());
            SDL_SetHint(SDL_HINT_VIDEODRIVER, "x11");
            ok = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) == 0;
        }
        if (!ok) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
    }
    std::fprintf(stderr, "video: %s\n", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");

    // A real resizable desktop window.
    //
    // Sharpness (HiDPI / Retina): the whole UI is rendered at `uiScale`x into an
    // offscreen texture (ImGui rasterises glyphs at that density too) and that
    // texture is then stretched over the window's real drawable. This keeps the
    // layout correct whatever SDL reports about the backing scale (an earlier
    // attempt that trusted io.DisplayFramebufferScale drew the UI at half size
    // in a corner on one Mac): the UI always fills the window, and text is
    // crisp as long as uiScale >= the real backing scale. Default 2 on macOS
    // (Retina), otherwise the reported pixel/point ratio (>=1). Override with
    // --scale N / T8_SCALE=N (1..4; 1 = old soft behaviour, fastest).
    int uiScaleArg = 0;
    if (const char* es = std::getenv("T8_SCALE")) uiScaleArg = std::atoi(es);
    for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--scale") uiScaleArg = std::atoi(argv[i + 1]);
    SDL_WindowFlags windowFlags = static_cast<SDL_WindowFlags>(
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI | (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    int winX = SDL_WINDOWPOS_CENTERED, winY = SDL_WINDOWPOS_CENTERED, winW = 1440, winH = 900;
    if (SDL_Rect db{}; fullscreen && SDL_GetDisplayBounds(0, &db) == 0 && db.w > 0 && db.h > 0) { winX = db.x; winY = db.y; winW = db.w; winH = db.h; }   // no window bigger than the screen first
    SDL_Window* window = SDL_CreateWindow("TR-Brick DAW", winX, winY, winW, winH, windowFlags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 800, 520);
    SDL_Renderer* sdlRenderer = SDL_CreateRenderer(window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!sdlRenderer) sdlRenderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!sdlRenderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    {
        int ww = 0, wh = 0, pw = 0, ph = 0, wpw = 0, wph = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        SDL_GetRendererOutputSize(sdlRenderer, &pw, &ph);
#if SDL_VERSION_ATLEAST(2, 26, 0)
        SDL_GetWindowSizeInPixels(window, &wpw, &wph);
#endif
        std::fprintf(stderr, "window %dx%d points, renderer output %dx%d, window pixels %dx%d \n",
                     ww, wh, pw, ph, wpw, wph);
    }

    float uiScale = 1.0f;   // real pixels per window point (a whole number, except a fractional Wayland scale such as the Pi's 125 %)
    {
        int ww = 0, wh = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        SDL_GetRendererOutputSize(sdlRenderer, &pw, &ph);
        float ratio = (ww > 0) ? static_cast<float>(pw) / ww : 1.0f;
        // a whole-number backing scale rounds up (Retina = 2); a fractional one (Wayland 1.25) is used as it is, so the target
        // is exactly the window's pixels and nothing is stretched
        const bool whole = std::fabs(ratio - std::round(ratio)) < 0.01f;
        uiScale = whole || ratio < 1.0f ? std::max(1.0f, std::ceil(ratio - 0.01f)) : ratio;
#ifdef __APPLE__
        uiScale = std::max(uiScale, 2.0f);
#endif
        if (uiScaleArg >= 1) uiScale = static_cast<float>(uiScaleArg);
        uiScale = std::min(uiScale, 4.0f);
        std::fprintf(stderr, "UI render scale %.2fx (offscreen target, stretched to the window)\n", static_cast<double>(uiScale));
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    SDL_Texture* uiTarget = nullptr;
    int uiTargetW = 0, uiTargetH = 0;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Keyboard navigation is deliberately OFF: the LIVE screen gives the
    // arrow keys a job of their own (LEFT / RIGHT select a parameter, UP /
    // DOWN change it -- see ContextPanel), and ImGui's own focus navigation
    // would otherwise move a highlight around the widgets at the same time.
    // No docking anymore (see this file's top comment) -- the shell is one
    // fixed-layout window, not user-rearrangeable panels, so there's
    // nothing meaningful for imgui.ini to persist between runs. Leaving it
    // off also means a stale .ini from the old dockable-windows layout
    // can't resurrect itself and confuse a rebuild.
    io.IniFilename = nullptr;

    DesktopFonts fonts = LoadDesktopFonts(io);
    ApplyDarkDawTheme(ImGui::GetStyle());

    ImGui_ImplSDL2_InitForSDLRenderer(window, sdlRenderer);
    ImGui_ImplSDLRenderer2_Init(sdlRenderer);

    // ---- engine/project/kit setup ----------------------------------------
    AppState app;
    bool hasDetailSetting = false;
    std::string lastProject;   // v44.14: the project that was open when the program was closed
    {   // remembered interface size (View > Interface Size)
        std::ifstream cf("ui_settings.cfg");
        std::string line;
        while (std::getline(cf, line)) {
            if (line.rfind("zoom=", 0) == 0) app.uiZoomIdx = std::clamp(std::atoi(line.c_str() + 5), 0, AppState::kNumUiZoom - 1);
            if (line.rfind("detail=", 0) == 0) { app.detailOpen = std::atoi(line.c_str() + 7) != 0; hasDetailSetting = true; }
            if (line.rfind("nextbar=", 0) == 0) app.quantizeSwitches = std::atoi(line.c_str() + 8) != 0;   // v44.54
            if (line.rfind("pitchrange=", 0) == 0) app.pitchRange16 = std::atoi(line.c_str() + 11) >= 16;   // v44.57 (the fader itself is not saved)
            if (line.rfind("lastproject=", 0) == 0) lastProject = line.substr(12);
            if (line.rfind("clickopen=", 0) == 0) app.clickOpens = std::atoi(line.c_str() + 10) != 0;   // v44.59: CLICK: LAUNCH | OPEN of the SCENES row
            if (line.rfind("decks=", 0) == 0) app.liveDecks = std::atoi(line.c_str() + 6) != 0;   // LIVE, VIEW: ONE | DECKS
            if (line.rfind("audiobuf=", 0) == 0) app.audioBufferChoice = audiosettings::ValidBuffer(std::atoi(line.c_str() + 9));   // N1: Settings > Audio
            if (line.rfind("audioout=", 0) == 0) app.audioOutputChoice = line.substr(9);
            if (line.rfind("layout=", 0) == 0) app.touchLayout = line.substr(7) == "touch";   // E3: View > Touch Layout
        }
    }
    if (layoutArg >= 0) app.touchLayout = layoutArg == 1;
    // v44.8: the very first launch of this version starts with the instrument block folded and the starter groove in scene 1
    // (a blank project only); the choice is remembered in ui_settings.cfg.
    const bool firstRunSettings = !hasDetailSetting;
    if (firstRunSettings) app.detailOpen = false;
    // v44.14: with no --project the program continues with the last open project (before, every start was a blank project that
    // silently overwrote project.t8proj); a first start gets a new "Untitled" in the Projects folder.
    if (!projectExplicit) {
        const std::string migrated = userdirs::ProjectsDir() + "/project.t8proj";
        if (!lastProject.empty() && FileExists(lastProject)) { projectPath = lastProject; projectExplicit = true; }   // also an Untitled that was never saved
        else if (FileExists(migrated)) { projectPath = migrated; projectExplicit = true; }
        else projectPath = userdirs::UntitledPath();   // U8b: a new project is Untitled (service folder) until it is saved with a name
    }
    std::string savedProject = lastProject;   // differs on the first frame when the setting is missing or stale, so it gets written
    int savedZoomIdx = app.uiZoomIdx;
    bool savedTouch = app.touchLayout;
    bool savedDetail = app.detailOpen;
    bool savedNextBar = app.quantizeSwitches;
    bool savedClickOpens = app.clickOpens;
    int savedAudioBuf = app.audioBufferChoice;
    std::string savedAudioOut = app.audioOutputChoice;
    auto writeUiSettings = [&]() {
        std::ofstream cf("ui_settings.cfg", std::ios::trunc);
        cf << "zoom=" << app.uiZoomIdx << "\ndetail=" << (app.detailOpen ? 1 : 0) << "\nnextbar=" << (app.quantizeSwitches ? 1 : 0) << "\npitchrange=" << (app.pitchRange16 ? 16 : 8) << "\nclickopen=" << (app.clickOpens ? 1 : 0) << "\ndecks=" << (app.liveDecks ? 1 : 0) << "\naudiobuf=" << app.audioBufferChoice << "\naudioout=" << app.audioOutputChoice << "\nlayout=" << (app.touchLayout ? "touch" : "desktop") << "\nlastproject=" << app.projectPath << "\n";
    };
    if (firstRunSettings) writeUiSettings();
    bool minimizedByUs = false;   // Wayland does not say when a window is minimized: set by our Minimize, cleared when it comes back
    float uiZoom = 1.0f;   // layout zoom of the previous frame (mouse positions are divided by it)
    app.projectPath = projectPath;
    if (projectExplicit && FileExists(projectPath)) {
        if (!LoadProject(app.project, projectPath)) {
            // DATA-2: say it on screen (the dialog offers the newest dated copy) and go on with a new Untitled project, so that Cmd+S
            // can never write an empty project where the damaged file was (it is kept as <name>.t8proj.corrupt).
            std::fprintf(stderr, "Failed to load %s, starting a new Untitled project\n", projectPath.c_str());
            app.NoteLoadFailed(projectPath);
            app.project = Project{};
            app.project.name = "Untitled";
            app.project.kitFolder = kitFolder;
            projectPath = userdirs::UntitledPath();
            std::remove(projectPath.c_str());
            app.projectPath = projectPath;
            projectExplicit = false;
        } else {
            app.docNewerFormat = LastLoadNewerFormat();   // DATA-1: Cmd+S saves a copy instead of writing over a newer file
            app.NoteLoadResult(projectPath);
            if (!LastLoadNote().empty()) { app.SetStatus(LastLoadNote()); app.statusMessageTimer = 8.0f; }
        }
        if (kitFolderExplicit) app.project.kitFolder = kitFolder;
    } else {
        app.project.kitFolder = kitFolder;
    }
    // U8b: an Untitled that was left in the service folder has never been saved (it counts as edited); for a named project a
    // recovery copy newer than the file means the last session ended with unsaved changes: the dialog asks what to do.
    const bool resumedUntitled = projectExplicit && FileExists(projectPath) && userdirs::IsUntitledPath(projectPath);
    if (!userdirs::IsUntitledPath(projectPath)) {
        const std::string rec = userdirs::RecoveryPathFor(projectPath);
        struct stat rs{}, ps{};
        if (::stat(rec.c_str(), &rs) == 0) {
            if (::stat(projectPath.c_str(), &ps) != 0 || rs.st_mtime > ps.st_mtime) app.docRecoverPath = rec;
            else std::remove(rec.c_str());   // older than the saved file: nothing to recover
        }
    }

    // Open the audio device FIRST, letting it pick its own sample rate (44.1 / 48 kHz ...),
    // and run the whole engine at that rate -- no resampling by SDL, no pitch / tempo drift.
    // The device starts paused; it is un-paused after the engine is set up (below).
    // N1 (LIVE-5 / LIVE-6): the output and the buffer size come from Settings > Audio (default: the system output, 128 frames =
    // ~2.9 ms at 44.1 kHz, a tight live feel). A chosen output that is not plugged in falls back to the system default.
    auto refreshAudioOutputs = [&]() {
        app.audioOutputs = audioout::NativeOutput::ListOutputs();   // Linux: the ALSA sound cards themselves
        if (!app.audioOutputs.empty()) return;
        const int n = SDL_GetNumAudioDevices(0);
        for (int i = 0; i < n; ++i) if (const char* nm = SDL_GetAudioDeviceName(i, 0)) app.audioOutputs.emplace_back(nm);
    };
    // On the Mac the sound goes straight to CoreAudio (platform/AudioOut.h): SDL's audio queue kept ~35 ms of buffers, so a MIDI
    // key was heard that late. On Linux (the Raspberry Pi) it goes straight to the ALSA card. audioDev is then kNativeAudioDev;
    // SDL is used only when the native output cannot be opened.
    audioout::NativeOutput nativeOut;
    constexpr SDL_AudioDeviceID kNativeAudioDev = 0xFFFFFFFFu;   // SDL numbers its devices from 2 and never reaches this
    auto openAudio = [&](int freq, int allowedChanges, SDL_AudioSpec& have) -> SDL_AudioDeviceID {
        refreshAudioOutputs();
        {
            const std::string want = audiosettings::OutputToOpen(app.audioOutputChoice, app.audioOutputs);
            const int frames = audiosettings::ValidBuffer(app.audioBufferChoice);
            const int rate = (allowedChanges & SDL_AUDIO_ALLOW_FREQUENCY_CHANGE) ? 0 : freq;   // 0 = the device's own rate
            bool ok = !want.empty() && nativeOut.Open(want, rate, frames, AudioCallback, &app);
            app.audioOpenedName = ok ? want : std::string();
            if (!ok) ok = nativeOut.Open(std::string(), rate, frames, AudioCallback, &app);
            if (ok) {
                app.audioOnFallback = !app.audioOutputChoice.empty() && app.audioOpenedName.empty();
                have = SDL_AudioSpec{};
                have.freq = nativeOut.Rate(); have.format = AUDIO_F32SYS; have.channels = 2;
                have.samples = static_cast<Uint16>(std::clamp(nativeOut.Frames(), 1, 65535));
                app.audioOpenedRate = have.freq;
                app.audioOpenedFrames = have.samples;
                app.audioDirect.store(true, std::memory_order_relaxed);
                return kNativeAudioDev;
            }
        }
        app.audioDirect.store(false, std::memory_order_relaxed);   // SDL's queue absorbs a late buffer: the longer wait is fine
        SDL_AudioSpec want{};
        want.freq = freq; want.format = AUDIO_F32SYS; want.channels = 2;
        want.samples = static_cast<Uint16>(audiosettings::ValidBuffer(app.audioBufferChoice));
        want.callback = AudioCallback; want.userdata = &app;
        const std::string name = audiosettings::OutputToOpen(app.audioOutputChoice, app.audioOutputs);
        SDL_AudioDeviceID dev = 0;
        if (!name.empty()) dev = SDL_OpenAudioDevice(name.c_str(), 0, &want, &have, allowedChanges);
        app.audioOpenedName = dev != 0 ? name : std::string();
        if (dev == 0) dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, allowedChanges);
        app.audioOnFallback = !app.audioOutputChoice.empty() && app.audioOpenedName.empty();
        app.audioOpenedRate = dev != 0 ? have.freq : 0;
        app.audioOpenedFrames = dev != 0 ? have.samples : 0;
        return dev;
    };
    auto startAudio = [&](SDL_AudioDeviceID dev) { if (dev == kNativeAudioDev) nativeOut.Start(); else if (dev != 0) SDL_PauseAudioDevice(dev, 0); };
    auto closeAudio = [&](SDL_AudioDeviceID dev) { if (dev == kNativeAudioDev) nativeOut.Close(); else if (dev != 0) SDL_CloseAudioDevice(dev); };
    auto audioPlaying = [&](SDL_AudioDeviceID dev) { return dev == kNativeAudioDev ? nativeOut.Running() : dev != 0 && SDL_GetAudioDeviceStatus(dev) == SDL_AUDIO_PLAYING; };
    SDL_AudioSpec have{};
    SDL_AudioDeviceID audioDev = openAudio(kSampleRate, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE, have);
    int engineRate = kSampleRate;
    if (audioDev == 0) {
        std::fprintf(stderr, "SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        // Keep running headless (UI still works, just silent) rather than
        // bailing out entirely -- handy when testing without a sound card.
    } else {
        if (have.freq >= 8000 && have.freq <= 192000) engineRate = have.freq;
        if (engineRate != kSampleRate) std::fprintf(stderr, "Audio device runs at %d Hz -- engine follows it.\n", engineRate);
        if (app.audioOnFallback) app.SetStatus("AUDIO: CHOSEN OUTPUT NOT AVAILABLE, PLAYING ON THE SYSTEM OUTPUT");
    }

    SyncLibraryKits(SamplesRoot(), "kits");   // v44.51: kit folders from <samples>/Kits/ appear in the kit list (copied, never changed)
    app.engine.Init(engineRate);
    app.recorder.Init(engineRate);
    int loadedSlots = app.engine.GetKit()->LoadFromFolder(app.KitDiskPath(app.project.kitFolder), engineRate);   // C4b (e): a project kit is beside the project file
    if (loadedSlots < kNumDrumTracks) {
        std::fprintf(stderr,
            "WARNING: only %d/%d drum samples loaded from \"%s\" -- drums will be silent.\n"
            "  (Current directory: %s)\n  Check that \"%s\" exists and has kick.wav/snare.wav/"
            "clap.wav/chh.wav/ohh.wav/perc.wav, or pass an explicit --kit /full/path/to/kits/808.\n",
            loadedSlots, kNumDrumTracks, app.project.kitFolder.c_str(), CurrentDir().c_str(),
            app.project.kitFolder.c_str());
    }
    int loadedRisers = app.engine.Risers().LoadFromFolder("kits/risers", engineRate);
    if (loadedRisers < RiserPlayer::kMaxRisers) {
        std::fprintf(stderr, "NOTE: only %d/%d riser samples loaded from \"kits/risers\".\n",
                      loadedRisers, RiserPlayer::kMaxRisers);
    }
    app.StartSound();   // patches, samples, kick and kit of the played scene (the sequencer is given the engine first)
    if (firstRunSettings && !(projectExplicit && FileExists(projectPath)) && app.CurrentPatternIsEmpty()) {
        ApplyStarterGroove(app.CurrentPattern(), app.StepTrack(app.CurrentPattern(), kChordTrackIndex));   // v44.8 first launch: something to hear at once
        app.SyncMixer(app.CurrentPattern());
        // v44.9: the seed is already the first brick of the track (4 bars). DATA-7: the brick is a COPY of scene 1 in a brick slot of
        // its own (as every thrown brick is since v44.22); before, it pointed at scene 1 itself, so editing the track changed the jam.
        uint16_t mm = 0; StepParams spr;
        const int slot = app.CopySceneToBrickSlot(0, true, &mm, &spr);
        app.project.songChain[0] = ChainStep{slot >= 0 ? slot : 0, 4};
        app.project.songChain[0].muteMask = mm;
        app.project.songChain[0].params = spr;
        app.project.songChainLength = 1;
    }
    if (resumedUntitled) app.MarkUnsaved(); else app.MarkSaved();   // U8b: what the document is compared with from now on
    app.sequencer.SetSongFollowsEdit(false); // desktop LIVE: the chain moves playback only, the editor stays where the user put it
    app.shifter.Start();  // Sample KEY: the shifted copies are made on a thread of their own
    app.drumShifter.Start();   // ... and those of the drum tracks on another (a long sample copy never holds a drum KEY up)
    app.loader.Start();   // N1: from here on samples, kits and folder scans are read off the scene lock (the first sound above is already loaded)

    // The audio device was opened above (paused); only now start the callback.
    startAudio(audioDev);

    // v44.3 audio recovery. After the laptop sleeps (or the output device changes: headphones, a display's speakers, Bluetooth)
    // the old device can go dead while the sequencer keeps counting, so the playhead moves and nothing is heard. The watchdog
    // below reopens the device (at the engine's own rate, SDL converts if the new device differs) and clears the effect state.
    auto restartAudio = [&](const char* why) {
        std::fprintf(stderr, "Restarting audio (%s)\n", why);
        closeAudio(audioDev); audioDev = 0;
        const bool wasFallback = app.audioOnFallback;
        SDL_AudioSpec h2{};
        audioDev = openAudio(engineRate, 0, h2);   // at the engine's own rate: SDL converts if the new device differs
        app.engine.ResetDsp();
        if (audioDev != 0) {
            startAudio(audioDev);
            if (app.audioOnFallback) app.SetStatus("AUDIO: CHOSEN OUTPUT NOT AVAILABLE, PLAYING ON THE SYSTEM OUTPUT");
            else if (wasFallback && !app.audioOpenedName.empty()) app.SetStatus("AUDIO: BACK ON " + app.audioOpenedName);
            else app.SetStatus("AUDIO RESTARTED");
        }
        else app.SetStatus("AUDIO: NO OUTPUT DEVICE FOUND");
    };
    unsigned lastBlocks = app.engine.GetMixer().audioBlocks.load();
    double stallTimer = 0.0, deviceChangeTimer = -1.0, audioRetryTimer = 0.0, chosenBackTimer = 0.0;
    bool chosenWasListed = true;   // see "the chosen output is back" below
    unsigned blocksAtDeviceChange = 0;

    ShellPanels shell;   // every panel of the screen (src/ui_desktop/Shell.h)

    // Launchkey part 1: MIDI keys. Started after the sound, so the first key always finds an engine and a scene.
    MidiContext midiCtx;
    midiCtx.engine = &app.engine;
    midiCtx.scene = &app.sequencer.PatternMutex();
    KeyTargetBuilder keyTargetBuilder;
    midiCtx.keys.SetSequencer(&app.sequencer);   // a chord key while the loop plays ARP / STRUM / RHYTHM goes through PLAY
    midiCtx.keys.SetRecorder(&app.noteRec);      // REC MIDI: what the keys play while it is on goes into the pattern
    midiCtx.keys.SetTarget(keyTargetBuilder.Build(app));
    midi::MidiInput midiIn;
    LaunchkeyDaw launchkey;
    const bool midiOn = midiIn.Start(&OnMidiBytes, &midiCtx);
    const std::string midiMapPath = userdirs::LibraryDir() + "/midi_map.txt";
    wflog::G().path = userdirs::LibraryDir() + "/workflow_log.txt";   // WORKFLOW LOG (MIDI Map > KNOB PAGES > LOG)
    const std::string lkScreensDir = userdirs::LibraryDir() + "/launchkey_screens";
    lkscreens::G().screens.Load(lkScreensDir);   // the screen editor: the person's Launchkey screens (no file = the program's own)
    const std::string lkLayoutsPath = userdirs::LibraryDir() + "/launchkey_layouts.txt";
    if (!lklayout::G().layouts.Load(lkLayoutsPath)) lklayout::G().layouts.fourKnobs = true;   // the person's knob pages (no file = the program's own FUNC ring, the 4-knob mode: sem 2026-12-21)
    midimap::G().map.Load(midiMapPath);   // MIDI LEARN: the person's own Launchkey knobs (no file = the Launchkey's own map)
    double midiRescanTimer = 2.0;   // the first frame looks for devices at once

    bool running = true;
    Uint64 prevCounter = SDL_GetPerformanceCounter();
    double autosaveTimer = 0.0;
    std::string titlePath;
    bool titleEdited = false;
    double folderRescanTimer = 0.0;

    while (running) {
        Uint64 nowCounter = SDL_GetPerformanceCounter();
        double dt = static_cast<double>(nowCounter - prevCounter) / SDL_GetPerformanceFrequency();
        prevCounter = nowCounter;

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (uiZoom != 1.0f) {   // the UI is laid out in zoomed units: bring mouse positions into them
                if (e.type == SDL_MOUSEMOTION) { e.motion.x = static_cast<Sint32>(e.motion.x / uiZoom); e.motion.y = static_cast<Sint32>(e.motion.y / uiZoom); }
                else if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) { e.button.x = static_cast<Sint32>(e.button.x / uiZoom); e.button.y = static_cast<Sint32>(e.button.y / uiZoom); }
            }
            // E3: a tap on the touch layout's own keyboard is the keyboard's, ImGui does not see it (no click outside a dialog)
            if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) && e.button.button == SDL_BUTTON_LEFT &&
                touchkbd::HandleButton(static_cast<float>(e.button.x), static_cast<float>(e.button.y), e.type == SDL_MOUSEBUTTONDOWN)) continue;
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_SPACE && e.key.repeat == 0) ++app.spaceDownsRaw;   // see HandleShortcuts
            if (e.type == SDL_WINDOWEVENT && (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED || e.window.event == SDL_WINDOWEVENT_RESTORED ||
                                              e.window.event == SDL_WINDOWEVENT_SHOWN || e.window.event == SDL_WINDOWEVENT_EXPOSED)) minimizedByUs = false;
            if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN) minimizedByUs = false;
            if (e.type == SDL_QUIT) app.RequestDoc(AppState::DocAction::Quit);   // U8b: asks Save / Don't Save / Cancel when something is unsaved
            // N1 (LIVE-6): a device that appears (AirPods, an HDMI screen, a USB box) no longer restarts the sound. A removed one is
            // checked after a moment, and the sound is restarted only if OUR output stopped (see the watchdog below).
            if (e.type == SDL_AUDIODEVICEREMOVED && e.adevice.iscapture == 0) { deviceChangeTimer = 0.6; blocksAtDeviceChange = app.engine.GetMixer().audioBlocks.load(); app.audioOutputsWanted = true; }
            // N1: the output chosen in Settings > Audio is plugged in again while the sound plays on the system output: go back to it.
            if (e.type == SDL_AUDIODEVICEADDED && e.adevice.iscapture == 0) {
                app.audioOutputsWanted = true;
                const char* nm = SDL_GetAudioDeviceName(static_cast<int>(e.adevice.which), 0);
                if (app.audioOnFallback && nm && app.audioOutputChoice == nm) app.audioRestartRequested = true;
            }

            if (e.type == SDL_DROPFILE && e.drop.file) {   // a WAV dropped on the window -> the selected drum track
                const std::string dropped = e.drop.file;
                SDL_free(e.drop.file);
                std::string ext = dropped.size() > 4 ? dropped.substr(dropped.size() - 4) : std::string();
                for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                std::string ext8 = dropped.size() > 7 ? dropped.substr(dropped.size() - 7) : std::string();
                for (char& c : ext8) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (ext8 == ".t8proj") app.RequestDoc(AppState::DocAction::Open, dropped);   // U8b: a project dropped on the window opens
                else if (IsSampleFileName(dropped)) {   // v44.56: .wav, .wave, .aif, .aiff, .aifc
                    const int dropTrack = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
                    const int dropTgt = AppState::SampleTargetOfTrack(dropTrack);
                    const bool synthSample = dropTgt >= 0 && app.EditedPatch(dropTgt >= kNumSynthTracks, dropTgt).engineType == SynthEngineType::Sample;   // v44.53: a synth / chord on the SAMPLE engine takes it
                    if (app.CurrentPattern().tracks[static_cast<size_t>(dropTrack)].type == TrackType::Sampler) app.AssignSampleToSampler(dropped);
                    else if (synthSample) app.AssignSampleToSampler(dropped, dropTgt);
                    else app.AssignSampleToSlot(dropped);
                }
                else app.SetStatus("DROP A .WAV OR .AIF FILE ON A DRUM TRACK OR THE SAMPLER");
            }
            if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE &&
                e.window.windowID == SDL_GetWindowID(window)) {
                app.RequestDoc(AppState::DocAction::Quit);
            }
            // Escape closes popups (ImGui); quitting is via the window close button, Cmd+Q or File > Quit.
        }

        {   // N1: a recording is closed on its own thread; its "SAVED ..." arrives here
            std::string msg, path;
            if (app.recorder.TakeResult(msg, path) || app.engine.Multitrack().TakeResult(msg, path)) {
                app.SetStatus(msg);
                if (!path.empty()) userdirs::SetLastOutput(path);
            }
        }
        app.shifter.Poll();     // Sample KEY: a finished copy is put in place (the next sync hands it to the sequencer)
        app.drumShifter.Poll();
        app.loader.Poll();      // N1: files read on the loader thread are put in place here (outside every panel's scene lock)
        app.PollSamplePick();   // v44.50: a file chosen in the native window (takes the scene lock itself, after the file is read)
        app.NoteRecFrame();     // REC MIDI: the count-in, and the notes the keys played go into the pattern (takes the scene lock)
        if (midiOn) {   // Launchkey part 1: what the keys play, and devices that come and go (no scene lock held here)
            midiCtx.keys.SetTarget(keyTargetBuilder.Build(app));
            midiRescanTimer += dt;
            const bool force = midiRescanTimer >= 2.0;
            if (force) midiRescanTimer = 0.0;
            if (midiIn.Poll(force)) {
                if (!midiIn.HasKeys()) midiCtx.keys.Panic(app.engine, app.sequencer.PatternMutex());   // a note held while unplugged stops
                if (midiIn.HasDawOut() && !launchkey.Connected()) launchkey.Connect([&midiIn](const uint8_t* b, int n) { midiIn.SendDaw(b, n); });
                else if (!midiIn.HasDawOut() && launchkey.Connected()) launchkey.Disconnect();
                const bool any = midiIn.HasKeys() || midiIn.HasDaw();
                app.SetStatus(!any ? "LAUNCHKEY DISCONNECTED" : launchkey.Connected() ? "LAUNCHKEY CONNECTED: KEYS, KNOBS, PADS AND < > WORK" : "LAUNCHKEY CONNECTED: ITS KEYS PLAY THE SELECTED INSTRUMENT");
            }
            MidiMsg dm;   // part 2: pads, knobs, buttons (each takes the scene lock itself)
            const double nowSec = static_cast<double>(SDL_GetTicks64()) / 1000.0;
            wflog::Log& wl = wflog::G();
            wl.Tick(nowSec);
            while (midiCtx.dawRing.Pop(dm)) {
                // WORKFLOW LOG (sem 2026-12-21): the press / knob, where the Launchkey was, what the program said
                std::string wlWhat, wlWhere;
                int wlKnob = -1;
                const float wlTimer = app.statusMessageTimer;
                if (wl.On()) {
                    SceneLock wlLock(app.sequencer.PatternMutex(), "WORKFLOW LOG");
                    wlWhat = LaunchkeyDaw::WorkflowWhat(dm);
                    if (dm.Type() == 0xB0 && dm.d1 >= lk::kKnobCc0 && dm.d1 < lk::kKnobCc0 + 8) wlKnob = dm.d1 - lk::kKnobCc0;
                    if (!wlWhat.empty() || wlKnob >= 0) wlWhere = launchkey.WorkflowWhere(app);
                }
                struct WlDone {
                    wflog::Log& l; AppState& a; const std::string& what; const std::string& where; int knob; int delta; float t0; double now;
                    ~WlDone() {
                        if (!l.On()) return;
                        const std::string r = a.statusMessageTimer > t0 ? a.statusMessage : std::string();
                        if (knob >= 0) l.Knob(now, knob, delta, where, r);
                        else if (!what.empty()) l.Event(now, what, where, r);
                    }
                } wlDone{wl, app, wlWhat, wlWhere, wlKnob, static_cast<int>(dm.d2) - 64, wlTimer, nowSec};
                // MIDI LEARN (app/MidiMap.h): a learned knob, or any knob while learning, goes to the program's knob instead
                // (4-knob mode: knobs 1-4 stand for the half of the page in use; knob 8 = the volume, never learned)
                if (dm.Type() == 0xB0 && dm.d1 >= lk::kKnobCc0 && dm.d1 < lk::kKnobCc0 + 8 && launchkey.LearnKnob(dm.d1 - lk::kKnobCc0) >= 0 &&
                    midimap::G().Turn(launchkey.KnobLayer(), launchkey.LearnKnob(dm.d1 - lk::kKnobCc0), static_cast<int>(dm.d2) - 64)) continue;
                // ... and a learned pad (or any pad while learning) presses the program's button
                if (dm.Type() == 0x90 && dm.d2 > 0 && LaunchkeyDaw::PadOf(dm.d1) >= 0 &&
                    midimap::G().Press(launchkey.PadLayer(), LaunchkeyDaw::PadOf(dm.d1))) continue;
                launchkey.Handle(dm, app, nowSec);
            }
            while (midiCtx.keysCcRing.Pop(dm)) {   // Mac test: which buttons send what; the Arp button may come on this port instead
                if (wl.On() && dm.Type() == 0xB0 && dm.d2 > 0 && dm.d1 != 1) {   // (not the mod strip) WORKFLOW LOG: a button that came on the keys port (sem pressed FUNC, the log had none)
                    SceneLock wlLock(app.sequencer.PatternMutex(), "WORKFLOW LOG");
                    std::string what = LaunchkeyDaw::WorkflowWhat(dm);
                    if (what.empty()) what = "CC " + std::to_string(dm.d1);
                    wl.Event(nowSec, what + " (KEYS PORT)", launchkey.WorkflowWhere(app), std::string());
                }
                if (dm.Type() == 0xB0 && dm.d1 == lk::kArpCc) launchkey.Handle(dm, app, nowSec);
                else LaunchkeyDaw::ShowUnknown(app, dm, "KEYS PORT");
            }
            while (midiCtx.keysNoteRing.Pop(dm)) launchkey.KeyNote(app, dm.d1, dm.d2);   // SEQ: a held step takes the key's note
            if (const int pv = midiCtx.pitch.exchange(-1, std::memory_order_relaxed); pv >= 0) LaunchkeyDaw::Pitch(app, pv);   // the LIVE filter
            launchkey.Update(app, nowSec);   // pad lights and the screen at rest, sent only when they change
            if (launchkey.Connected()) {     // MIDI LEARN: its notes and a learned knob's own name and value on the screen
                midimap::State& mg = midimap::G();
                auto out = [&midiIn](const lk::Bytes& b) { if (!b.empty()) midiIn.SendDaw(b.data(), static_cast<int>(b.size())); };
                if (!mg.noteTitle.empty()) {
                    out(lk::ConfigureDisplay(0x21, 0x01));   // for a moment, like the knob page's own note
                    out(lk::DisplayText(0x21, 0, mg.noteTitle));
                    out(lk::DisplayText(0x21, 1, mg.noteLine1));
                    out(lk::ShowDisplay(0x21));
                }
                if (mg.screenKnob >= 0 && nowSec - mg.screenAt < 1.5) {
                    const midimap::Binding& b = mg.map.At(mg.screenLayer, mg.screenKnob);
                    const midimap::Seen* seen = b.Empty() ? nullptr : mg.Find(b.key);
                    if (seen != nullptr && seen->text != mg.screenSent) {
                        const int target = 0x15 + mg.screenKnob;
                        out(lk::ConfigureDisplay(target, 0x01));
                        out(lk::DisplayText(target, 0, b.screen));
                        out(lk::DisplayText(target, 1, seen->text));
                        out(lk::ShowDisplay(target));
                        mg.screenSent = seen->text;
                    }
                } else if (mg.screenKnob >= 0) {
                    mg.screenKnob = -1; mg.screenSent.clear();
                }
            }
            midimap::G().noteTitle.clear();
        }
        {   // MIDI LEARN: what it has to say goes to the info line; a changed map is saved at once
            midimap::State& mg = midimap::G();
            if (!mg.message.empty()) { app.SetStatus(mg.message); mg.message.clear(); }
            if (mg.dirty) { mg.dirty = false; if (!mg.map.Save(midiMapPath)) app.SetStatus("CANNOT SAVE THE MIDI MAP (Library/midi_map.txt)"); }
            if (lkscreens::State& ls = lkscreens::G(); ls.dirty) {
                ls.dirty = false;
                if (!ls.screens.Save(lkScreensDir)) app.SetStatus("CANNOT SAVE THE LAUNCHKEY SCREENS (Library/launchkey_screens)");
            }
            if (lklayout::State& ll = lklayout::G(); ll.dirty) {
                ll.dirty = false;
                if (!ll.layouts.Save(lkLayoutsPath)) app.SetStatus("CANNOT SAVE THE LAUNCHKEY KNOB PAGES (Library/launchkey_layouts.txt)");
            }
        }
        if (app.statusMessageTimer > 0.0f) app.statusMessageTimer -= static_cast<float>(dt);
        {
            Mixer& mixer = app.engine.GetMixer();
            float hold = mixer.masterClipHold.load();
            if (hold > 0.0f) mixer.masterClipHold.store(std::max(0.0f, hold - static_cast<float>(dt)));
        }
        if (app.quitRequested) running = false;
        {   // ---- audio watchdog (v44.3) ----
            const char* why = nullptr;
            // N1 (LIVE-6): a long frame is a sleep only if the audio callback did not run through it either (a slow screen
            // frame, a project load, used to restart the device and cut the reverb tails too).
            const unsigned blocksNow = app.engine.GetMixer().audioBlocks.load();
            const int bufFrames = std::max(1, app.engine.GetMixer().audioBufferFrames.load());
            const double expectedBlocks = dt * engineRate / bufFrames;
            if (dt > 2.5 && audioDev != 0 && static_cast<double>(blocksNow - lastBlocks) < 0.25 * expectedBlocks) why = "woke up after a long pause";   // the laptop slept
            else if (app.audioRestartRequested) why = "requested";
            else if (audioDev == kNativeAudioDev && nativeOut.TakeSystemOutputChanged()) why = "the system output changed";   // AirPods, headphones: follow it, like SDL did
            else if (deviceChangeTimer >= 0.0 && (deviceChangeTimer -= dt) < 0.0) {
                deviceChangeTimer = -1.0;
                const bool stillPlaying = audioPlaying(audioDev) && app.engine.GetMixer().audioBlocks.load() != blocksAtDeviceChange;
                if (!stillPlaying) why = "output device removed";   // our output is gone: reopen the default one
            }
            else if (audioDev != 0) {
                const unsigned blocks = app.engine.GetMixer().audioBlocks.load();
                if (blocks == lastBlocks) { if ((stallTimer += dt) > 1.0) why = "the audio callback stopped"; } else stallTimer = 0.0;
                lastBlocks = blocks;
                if (!why && !audioPlaying(audioDev)) startAudio(audioDev);
            } else if ((audioRetryTimer += dt) > 3.0) { audioRetryTimer = 0.0; why = "no device yet, trying again"; }
            // Linux: the chosen card is plugged in again (SDL's "device added" names differ from ALSA's). Only a card that was missing
            // and now is listed again counts: a card that is listed but cannot be opened (PipeWire holds it, format refused) would
            // otherwise restart the sound every 3 s. The Mac lists no outputs here, so this never fires there.
            if (!app.audioOnFallback) chosenWasListed = true;
            else if (!why && (chosenBackTimer += dt) > 3.0) {
                chosenBackTimer = 0.0;
                const std::vector<std::string> outs = audioout::NativeOutput::ListOutputs();
                const bool listed = !outs.empty() && !audiosettings::OutputToOpen(app.audioOutputChoice, outs).empty();
                if (listed && !chosenWasListed) why = "the chosen output is back";
                chosenWasListed = listed;
            }
            if (why) {
                app.audioRestartRequested = false; stallTimer = 0.0; audioRetryTimer = 0.0;
                restartAudio(why);
                lastBlocks = app.engine.GetMixer().audioBlocks.load();
            }
            app.SyncSceneKits();   // v44.5.4: a scene's kit changed (picked, undone, swapped, loaded)
            if (app.engine.ConsumeDspFault()) { app.engine.ResetDsp(); app.SetStatus("AUDIO: EFFECTS RESET AFTER A BAD SIGNAL"); }
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        {
            int ww = 0, wh = 0;
            SDL_GetWindowSize(window, &ww, &wh);
            {   // interface zoom: AUTO only ever shrinks, to keep every block on a small window
                float z = AppState::kUiZoomValues[std::clamp(app.uiZoomIdx, 0, AppState::kNumUiZoom - 1)];
                if (z <= 0.0f && app.touchLayout)   // E3: the touch layout is drawn for 1024 x 576 points: AUTO enlarges it to the screen (125 % on 1280 x 720)
                    z = std::clamp(std::min(ww / AppState::kTouchW, wh / AppState::kTouchH), 0.75f, 2.0f);
                else if (z <= 0.0f) z = std::clamp(std::min(ww / 1440.0f, wh / 880.0f), 0.55f, 1.0f);   // v44.45: the header needs 1440 points (at 1400 the UNDO field was cut)
                uiZoom = z;
                io.DisplaySize = ImVec2(ww / uiZoom, wh / uiZoom);
            }
            io.DisplayFramebufferScale = ImVec2(uiScale * uiZoom, uiScale * uiZoom);
            int tw = std::max(1, static_cast<int>(std::lround(ww * uiScale))), th = std::max(1, static_cast<int>(std::lround(wh * uiScale)));
            if (!uiTarget || tw != uiTargetW || th != uiTargetH) {
                if (uiTarget) SDL_DestroyTexture(uiTarget);
                uiTarget = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_TARGET, tw, th);
                if (uiTarget) SDL_SetTextureScaleMode(uiTarget, SDL_ScaleModeLinear);
                else { uiScale = 1.0f; io.DisplayFramebufferScale = ImVec2(uiZoom, uiZoom); }   // fall back to direct drawing
                uiTargetW = tw; uiTargetH = th;
            }
        }
        ImGui::NewFrame();
        DrawAppFrame(app, shell, fonts);   // the Mac layout or the touch layout (E3)

        {   // a text field is being typed in (a project name, a search ...): the touch screen's keyboard comes up, then goes away
            static bool typing = false;
            if (ImGui::GetIO().WantTextInput != typing) {
                typing = ImGui::GetIO().WantTextInput;
                if (typing && !app.touchLayout) SDL_StartTextInput();
                if (!app.touchLayout) t8::platform::ShowScreenKeyboard(typing);   // the system keyboard: the desktop layout in a window
            }
#if defined(__linux__)
            // the touch layout types with its own keyboard: SDL's text input stays off, or on Wayland the system keyboard would
            // also come up (text-input protocol) on top of it
            if (app.touchLayout && SDL_IsTextInputActive()) SDL_StopTextInput();
#endif
            // the touch layout draws its own keyboard: the system one opens behind the full-screen window on the Pi
            touchkbd::SetVisible(app.touchLayout && typing);
            touchkbd::Draw();
        }
        ImGui::Render();
        {   // Sharp text at a zoom that is not a whole number (the Pi's 125 %): ImGui bakes the glyphs at the real pixel density, but places
            // them on whole LOGICAL points, which land between real pixels and get smeared by the texture filter. Every vertex that samples
            // a texture (glyphs, pictures) is moved to the nearest real pixel; a glyph keeps its exact size (its width is whole pixels).
            // Plain shapes (the white pixel) keep their place, so their soft edges stay as they are.
            const float px = (uiTarget ? uiScale : 1.0f) * uiZoom;
            if (std::fabs(px - std::round(px)) > 0.01f) {
                const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
                ImDrawData* dd = ImGui::GetDrawData();
                for (ImDrawList* list : dd->CmdLists)
                    for (ImDrawVert& v : list->VtxBuffer)
                        if (v.uv.x != white.x || v.uv.y != white.y) { v.pos.x = std::round(v.pos.x * px) / px; v.pos.y = std::round(v.pos.y * px) / px; }
            }
        }
        const bool hidden = minimizedByUs || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
        if (hidden) {
            // minimized: nothing is drawn and the frame does not wait for the screen (a hidden Wayland window gets no frame
            // callbacks), so the Launchkey, the transport and saving keep their pace; the sound runs on its own thread anyway
            SDL_Delay(8);
        } else if (uiTarget) {
            SDL_SetRenderTarget(sdlRenderer, uiTarget);
            SDL_SetRenderDrawColor(sdlRenderer, 21, 22, 28, 255);
            SDL_RenderClear(sdlRenderer);
            // The SDLRenderer2 backend only scales clip rects by FramebufferScale;
            // vertex positions are scaled by SDL itself, so the renderer scale
            // MUST be set (this was missing = the "half size in a corner" bug).
            SDL_RenderSetScale(sdlRenderer, uiScale * uiZoom, uiScale * uiZoom);
            ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), sdlRenderer);
            SDL_RenderSetScale(sdlRenderer, 1.0f, 1.0f);
            SDL_SetRenderTarget(sdlRenderer, nullptr);
            SDL_SetRenderDrawColor(sdlRenderer, 21, 22, 28, 255);
            SDL_RenderClear(sdlRenderer);
            SDL_RenderCopy(sdlRenderer, uiTarget, nullptr, nullptr);
        } else {
            // Offscreen target unavailable: draw straight (old behaviour).
            SDL_SetRenderDrawColor(sdlRenderer, 21, 22, 28, 255);
            SDL_RenderClear(sdlRenderer);
            ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), sdlRenderer);
        }
        if (!hidden) SDL_RenderPresent(sdlRenderer);
        if (app.minimizeRequested) { app.minimizeRequested = false; SDL_MinimizeWindow(window); minimizedByUs = true; }   // View > Minimize, the touch MENU's MINIMIZE

        if (app.projectPath != titlePath || app.edited != titleEdited) {   // the window is named after the open project (+ "Edited"); recordings take its name too
            titlePath = app.projectPath;
            titleEdited = app.edited;
            const std::string name = app.IsUntitled() ? std::string("Untitled") : userdirs::ProjectDisplayName(titlePath);
            userdirs::SetProjectName(name);
            const std::string title = name + (titleEdited ? " \xE2\x80\x94 Edited" : "") + " \xE2\x80\x94 TR-Brick";
            SDL_SetWindowTitle(window, title.c_str());
        }
        if (app.audioOutputsWanted) { app.audioOutputsWanted = false; refreshAudioOutputs(); }
        if (app.uiZoomIdx != savedZoomIdx || app.detailOpen != savedDetail || app.quantizeSwitches != savedNextBar || app.clickOpens != savedClickOpens || app.projectPath != savedProject
            || app.audioBufferChoice != savedAudioBuf || app.audioOutputChoice != savedAudioOut || app.touchLayout != savedTouch) {
            savedTouch = app.touchLayout;
            savedAudioBuf = app.audioBufferChoice;
            savedAudioOut = app.audioOutputChoice;
            savedNextBar = app.quantizeSwitches;
            savedClickOpens = app.clickOpens;
            savedZoomIdx = app.uiZoomIdx;
            savedDetail = app.detailOpen;
            savedProject = app.projectPath;
            writeUiSettings();
        }
        folderRescanTimer += dt;
        if (folderRescanTimer > 3.0) { folderRescanTimer = 0.0; app.RescanFoldersInBackground(); }   // N1 (LIVE-10): read off the scene lock
        app.TickDocument(dt);   // U8b: "Edited" = the open project differs from the saved one
        autosaveTimer += dt;
        if (autosaveTimer > 10.0) {
            autosaveTimer = 0.0;
            if (app.edited && app.docRecoverPath.empty()) app.WriteRecovery();   // never over the project file: Cmd+S does that
        }
    }
    // (no save at exit: the window close / Cmd+Q asked "Save / Don't Save / Cancel" when something was unsaved)

    launchkey.Release();   // the Launchkey back to its own mode
    midiIn.Stop();   // no MIDI callback after this
    midiCtx.keys.Panic(app.engine, app.sequencer.PatternMutex());
    closeAudio(audioDev);
    app.recorder.Shutdown();               // N1: a take still running at quit is closed properly (the file is already on disk)
    app.engine.Multitrack().Shutdown();
    app.CancelShifts();   // a copy being made stops at its next frame, so quitting does not wait for it
    app.shifter.Stop();
    app.drumShifter.Stop();
    app.loader.Stop();
    app.FlushSampleTags();                 // a sample-tags write still waiting in the loader was dropped by Stop(): write it now
    app.FlushSampleSets();                 // the same for the performance sets of the SAMPLES browser
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    if (uiTarget) SDL_DestroyTexture(uiTarget);
    SDL_DestroyRenderer(sdlRenderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
