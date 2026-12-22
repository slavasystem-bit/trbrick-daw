#include "ValueField.h"
#include "MenuBar.h"
#include "InfoLine.h"
#include "Interaction.h"
#include "LiveWidgets.h"
#include "imgui.h"
#include "core/UserDirs.h"
#include "app/AudioSettings.h"
#include "app/LaunchkeyDaw.h"
#include "app/MidiMap.h"
#include "app/LaunchkeyScreens.h"
#include "LaunchkeyScreenEditor.h"
#include "Visual.h"
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <sys/stat.h>

namespace t8::desktop {

namespace {


// MenuItem with a shortcut text ("Cmd+S"), a hint for the info line and an enabled flag. Returns true when chosen.
bool Item(const char* label, const char* key, const char* hint, bool enabled = true, bool checked = false) {
    std::string sc;
    if (key && key[0]) {
        sc = key;   // "^S" -> Cmd+S, "Shift+^S" -> Shift+Cmd+S
        for (size_t at; (at = sc.find('^')) != std::string::npos;) sc.replace(at, 1, MenuBar::CmdPrefix());
    }
    const bool hit = ImGui::MenuItem(label, sc.empty() ? nullptr : sc.c_str(), checked, enabled);
    if (hint && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("%s", hint);
    return hit;
}
} // namespace

const char* MenuBar::CmdPrefix() {
#ifdef __APPLE__
    return "Cmd+";
#else
    return "Ctrl+";
#endif
}

bool MenuBar::AnyCaptureActive(AppState& app) {
    return app.engine.Multitrack().IsRecording() || app.midiCaptureActive;
}

void MenuBar::Draw(AppState& app) {
    using DA = AppState::DocAction;
    ImGui::PushFont(nullptr, touch_ ? 21.0f : 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, touch_ ? ImVec2(22, 12) : ImVec2(8, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, touch_ ? ImVec2(18, 18) : ImVec2(8, 5));   // touch: menu rows a finger high
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, touch_ ? ImVec2(16, 12) : ImGui::GetStyle().WindowPadding);
    if (ImGui::BeginMenuBar()) {
        const bool untitled = app.IsUntitled();
        const bool cap = AnyCaptureActive(app);

        // ---- File -------------------------------------------------------------------------------------------------------
        if (cap) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.38f, 0.38f, 1.0f));
        const bool fileOpen = ImGui::BeginMenu("File");
        if (cap) ImGui::PopStyleColor();
        if (fileOpen) {
            if (Item("New", "^N", "A new Untitled project. If something is unsaved you are asked first.")) app.RequestDoc(DA::New);
            if (Item("Open...", "^O", "Choose a project from the Projects folder.")) app.docOpenDialog = true;
            if (ImGui::BeginMenu("Open Recent")) {
                std::vector<std::pair<long long, std::string>> byTime;
                for (const std::string& p : app.ProjectFilesCached()) {
                    struct stat st{};
                    byTime.push_back({::stat(p.c_str(), &st) == 0 ? static_cast<long long>(st.st_mtime) : 0LL, p});
                }
                std::sort(byTime.begin(), byTime.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                if (byTime.empty()) ImGui::MenuItem("(no saved projects yet)", nullptr, false, false);
                int shown = 0;
                for (const auto& it : byTime) {
                    if (++shown > 10) break;
                    const bool active = it.second == app.projectPath;
                    if (ImGui::MenuItem(userdirs::ProjectDisplayName(it.second).c_str(), nullptr, active, !active)) app.RequestDoc(DA::Open, it.second);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("%s", it.second.c_str());
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (Item("Save", "^S", "Save into the project file. A project without a name asks for one.")) app.SaveDocument();
            if (Item("Save As...", "Shift+^S", "Write what you have now to a new project file and go on in it. The old file stays as it was saved.")) {
                app.docNameMode = AppState::NameMode::SaveAs; app.docNameOpen = true;
            }
            if (Item("Rename...", nullptr, "Give the project file another name.", !untitled)) {
                app.docNameMode = AppState::NameMode::Rename; app.docNameOpen = true;
            }
            if (Item("Duplicate...", nullptr, "Make a copy of the project under another name and go on in the copy.")) {
                app.docNameMode = AppState::NameMode::Duplicate; app.docNameOpen = true;
            }
            if (Item("Revert to Saved", nullptr, "Throw away the changes and go back to the last saved version.", !untitled && app.edited)) app.RequestDoc(DA::Revert);
            if (Item("Browse Versions...", nullptr, "Dated copies the program made by itself: look at them and bring one back.", !untitled)) openVersions_ = true;
            ImGui::Separator();
            if (ImGui::BeginMenu("Export")) {
                const bool stems = app.engine.Multitrack().IsRecording();
                if (Item("Record Stems", nullptr, "Record Kick / Snare+Clap+Perc / Hats / Bass / Synth 2 / Synth 3 / Chord / Sampler / Chord 2 as separate WAVs in one folder (written while you play) - for mixing in another program. The master recording is the REC button.",
                         true, stems)) app.SetStatus(app.engine.Multitrack().Toggle());
                const bool capNow = app.midiCaptureActive;
                if (Item("Record MIDI", nullptr, "Log every note / drum hit that plays (steps, fills, live input). Stop to get a .mid file and a text grid in Recordings.",
                         true, capNow)) app.ToggleMidiCapture();
                if (Item("Notes as Text", nullptr, "Write the edited scene's synth / chord notes as a text grid (Recordings folder).")) app.ExportCurrentPatternNotes();
                ImGui::Separator();
                if (Item("Show Recordings", nullptr, "Open the Recordings folder in Finder.")) userdirs::Reveal(userdirs::RecordingsDir());
                if (Item("Show Last File", nullptr, userdirs::LastOutput().empty() ? "Nothing was written in this session yet." : userdirs::DisplayPath(userdirs::LastOutput()).c_str(),
                         !userdirs::LastOutput().empty())) userdirs::Reveal(userdirs::LastOutput());
                ImGui::EndMenu();
            }
            if (Item("Show in Finder", nullptr, untitled ? "Not saved yet: Save gives it a name and a place in the Projects folder." : "Reveal the open project file in Finder.", !untitled))
                userdirs::Reveal(app.projectPath);
            ImGui::Separator();
            if (Item("Quit TR-Brick", "^Q", "If something is unsaved you are asked first.")) app.RequestDoc(DA::Quit);
            ImGui::EndMenu();
        }

        // ---- Edit -------------------------------------------------------------------------------------------------------
        if (ImGui::BeginMenu("Edit")) {
            const bool canUndo = app.FindApplicable(app.undoStack) >= 0;
            const bool canRedo = app.FindApplicable(app.redoStack) >= 0;
            if (Item("Undo", "^Z", "Take back the last change.", canUndo)) {
                SceneLock lock(app.sequencer.PatternMutex(), "MENU");
                app.SetStatus(app.Undo() ? app.lastUndoLabel : "NOTHING TO UNDO");
            }
            if (Item("Redo", "Shift+^Z", "Bring back what Undo took away.", canRedo)) {
                SceneLock lock(app.sequencer.PatternMutex(), "MENU");
                app.SetStatus(app.Redo() ? app.lastUndoLabel : "NOTHING TO REDO");
            }
            ImGui::Separator();
            const int tr = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            if (Item("Copy Track", "^C", "Copy the track under the cursor (the digits 1-0 or Cmd+arrows move the cursor). Over the piano roll with notes selected, Cmd+C copies the notes.")) app.CopyTrack(tr);
            if (Item("Paste Track", "^V", "Paste it onto the track under the cursor (same kind of track only).", app.hasTrackClipboard)) {
                app.PrepareClipboardKits();   // C4b (e): disk copies before the lock
                SceneLock lock(app.sequencer.PatternMutex(), "MENU");
                app.PasteTrack(tr);
            }
            if (Item("Copy Scene", "Shift+^C", "Copy the whole edited scene.")) { app.CopyPattern(); app.SetStatus("SCENE COPIED"); }
            if (Item("Paste Scene", "Shift+^V", "Replace the edited scene with the copied one (undoable).", app.hasPatternClipboard)) {
                app.PrepareClipboardKits();   // C4b (e): disk copies before the lock
                SceneLock lock(app.sequencer.PatternMutex(), "MENU");
                app.SetStatus(app.PastePattern() ? "SCENE PASTED" : "CLIPBOARD EMPTY");
            }
            ImGui::EndMenu();
        }

        // ---- View -------------------------------------------------------------------------------------------------------
        if (ImGui::BeginMenu("View")) {
            // C1 (UI-1): the two screens, then the three tools that open the same way under the header (same key or Esc closes)
            if (Item("LIVE", "Tab", "The jam screen.", true, app.ShownTab() == 2)) { app.uiTabRequest = 2; app.OpenTool(AppState::Tool::None); }
            if (Item("TRACK", "Tab", "Build the finished track from the bricks.", true, app.ShownTab() == 1)) { app.uiTabRequest = 1; app.OpenTool(AppState::Tool::None); }
            ImGui::Separator();
            if (Item("MIX LAB", "M", "Where the instruments fight for the same frequencies, and what to turn to make room.", true, app.ToolOpen(AppState::Tool::MixLab))) app.ToggleTool(AppState::Tool::MixLab);
            if (Item("CHORD LAB", "C", "Jam with chords over the running scene (on LIVE) or over the open brick (on TRACK).", true, app.ToolOpen(AppState::Tool::ChordLab))) app.ToggleTool(AppState::Tool::ChordLab);
            if (Item("MASTER FX", "F", "Project-wide delay / reverb / distortion / sidechain and the master chain.", true, app.ToolOpen(AppState::Tool::MasterFx))) app.ToggleTool(AppState::Tool::MasterFx);
            ImGui::Separator();
            if (Item("Touch Layout", nullptr, "The layout of the 7-inch touch screen: big buttons, six tabs at the bottom (LIVE, SOUND, CHORDS, MIX, TRACK, MENU). Its MENU tab switches back.", true, app.touchLayout))
                app.touchLayout = !app.touchLayout;
            if (Item("Minimize", nullptr, "Hide the window (it keeps playing); bring it back from the taskbar or the Dock.")) app.minimizeRequested = true;
            if (ImGui::BeginMenu("Interface Size")) {
                for (int z = 0; z < AppState::kNumUiZoom; ++z) {
                    char zl[24];
                    if (z == 0) std::snprintf(zl, sizeof(zl), "Auto");
                    else std::snprintf(zl, sizeof(zl), "%d%%", static_cast<int>(AppState::kUiZoomValues[z] * 100.0f + 0.5f));
                    if (ImGui::MenuItem(zl, nullptr, app.uiZoomIdx == z)) app.uiZoomIdx = z;
                    if (z == 0 && ImGui::IsItemHovered()) Hint("Auto shrinks the interface to fit a small window.");
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (Item("Gestures and Shortcuts", "F1", "All the mouse gestures and shortcuts on one screen.", true, app.helpOpen)) app.helpOpen = !app.helpOpen;
            ImGui::EndMenu();
        }

        // ---- Library ----------------------------------------------------------------------------------------------------
        if (ImGui::BeginMenu("Library")) {
            if (Item("My Beats...", nullptr, "Save the drums of the edited scene as a beat, apply, rename or delete saved beats. They also appear in the BEAT picker of RANDOM / KIT.")) openBeats_ = true;
            ImGui::Separator();
            if (Item("Rescan Samples", nullptr, "Read your sample library again (and copy new folders from Kits/ into the kit list). The library is only ever read, never changed.")) app.RescanLibrary();
            if (Item("Choose Samples Folder...", nullptr, "The folder with your own samples, sub-folders by instrument (Kicks, Snares, Hats, Fills ...). WAV and AIFF (.aif) files are listed. A folder Kits/<name>/ with kick.wav, snare.wav ... becomes a drum kit.")) app.RequestLibraryFolder();
            if (Item("Show Samples Folder in Finder", nullptr, "Where the program looks for your own samples.")) userdirs::Reveal(app.LibraryRoot());
            ImGui::Separator();
            if (Item("Show Library in Finder", nullptr, "The folder with your beats, synth presets and favourites. Copy it to take them to another computer.")) userdirs::Reveal(userdirs::LibraryDir());
            ImGui::EndMenu();
        }

        // ---- Settings ---------------------------------------------------------------------------------------------------
        if (ImGui::BeginMenu("Settings")) {
            if (Item("Restart Audio", nullptr, "Reopen the sound card and clear the effects. Use it if the sequence runs but nothing is heard (after the laptop slept or the headphones / speakers changed). Happens automatically in most cases."))
                app.audioRestartRequested = true;
            if (Item("Audio...", nullptr, "Which output the sound goes to (speakers, headphones, a sound card) and the buffer size. Remembered between launches.")) openAudio_ = true;
            if (Item("MIDI Map...", nullptr, "What each Launchkey knob does: the Launchkey's own map and the knobs you learned with MIDI MAP (Cmd+M). Reset one or all here. Remembered on this Mac for every project.")) openMidiMap_ = true;
            if (Item("Show Data Folder in Finder", nullptr, "Projects, Recordings and the Library live here.")) userdirs::Reveal(userdirs::Root());
            ImGui::EndMenu();
        }

        if (cap) {   // a running capture is never forgotten
            ImGui::SameLine(0, 18);
            ImGui::TextColored(ImVec4(0.95f, 0.38f, 0.38f, 1.0f), "%s", app.engine.Multitrack().IsRecording() ? "RECORDING STEMS" : "CAPTURING MIDI");
        }
        ImGui::EndMenuBar();
    }
    ImGui::PopStyleVar(3);
    ImGui::PopFont();

    // The dialogs open from here, outside the menus, so their popup ids are the shell's own.
    if (openVersions_) { ImGui::OpenPopup("VersionsDialog"); openVersions_ = false; backups_ = ListProjectBackups(app.projectPath); restoreArmed_.clear(); }
    if (openBeats_) { ImGui::OpenPopup("BeatsDialog"); openBeats_ = false; deleteArmed_.clear(); }
    if (openAudio_) { ImGui::OpenPopup("AudioDialog"); openAudio_ = false; app.audioOutputsWanted = true; }
    if (openMidiMap_) { ImGui::OpenPopup("MidiMapDialog"); openMidiMap_ = false; midiResetArmed_ = false; }
    DrawVersionsDialog(app);
    DrawBeatsDialog(app);
    DrawAudioDialog(app);
    DrawMidiMapDialog(app);
}

// MIDI LEARN (approved mockup midi_learn, part 4): the whole map of the Launchkey's knobs in one table. A row the person learned
// is blue and can be renamed (the name on the Launchkey screen) or put back to the Launchkey's own knob (X); RESET ALL puts every
// knob back (a second click confirms it). Saved at once, like Settings > Audio.
void MenuBar::DrawMidiMapDialog(AppState& app) {
    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    // Never bigger than the screen (sem 2026-12-21, the Pi's 7" touch layout: the window ran off the screen): at most the work area
    // less a margin, centred; what does not fit scrolls (both ways).
    const float maxW = std::max(320.0f, vp->WorkSize.x - 20.0f), maxH = std::max(240.0f, vp->WorkSize.y - 20.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    constexpr int kLayoutPage = midimap::kLayers + midimap::kPadLayers + 1;   // KNOB PAGES: the widest page
    constexpr int kPadPage = kLayoutPage + 1;                                  // PAD PAGES
    ImGui::SetNextWindowSize(ImVec2(std::min(midiMapLayer_ >= kLayoutPage ? 1260.0f : 1080.0f, maxW), 0), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(maxW, maxH));
    lkscreens::G().preview.on = false;   // the screen editor sets it again while its page is shown
    if (ImGui::BeginPopupModal("MidiMapDialog", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                                     ImGuiWindowFlags_HorizontalScrollbar)) {
        midimap::State& mg = midimap::G();
        ImGui::TextColored(vis::kOnV, "MIDI Map  -  Launchkey Mini MK4");
        ImGui::PushStyleColor(ImGuiCol_Text, vis::V4(vis::kTextDim));
        ImGui::TextWrapped("Remembered on this Mac for every project. Blue = learned by you (MIDI MAP, Cmd+M). The Launchkey's own buttons "
                           "(PLAY, REC, FUNC, the arrows, Shift) stay as they are; in the EQ mode the knobs stay the EQ. A pad you did not learn keeps its own job.");
        ImGui::PopStyleColor();
        // the table's pages: the two knob pages, then the three pad pages (the pad arrows)
        // ... and SCREEN: the Launchkey screen editor (approved mockup launchkey_screen_editor)
        constexpr int kScreenPage = midimap::kLayers + midimap::kPadLayers;
        static const char* kPages[kPadPage + 1] = {"KNOBS 1", "KNOBS 2", "PADS: INSTRUMENTS", "PADS: LIVE", "PADS: SCENES", "SCREEN", "KNOB PAGES", "PAD PAGES"};
        const float segW = std::min(128.0f, (ImGui::GetWindowWidth() - 2.0f * ImGui::GetStyle().WindowPadding.x) / static_cast<float>(kPadPage + 1) - 4.0f);   // all 8 fit a narrow screen
        if (Segmented("##mmpage", &midiMapLayer_, kPages, kPadPage + 1, segW)) { midiResetArmed_ = false; screenUi_.resetArmed = false; }
        if (ImGui::IsItemHovered()) Hint("KNOBS 1 / 2: the Launchkey's two knob pages (its FUNC button switches them). PADS: its three pad pages (the pad arrows). SCREEN: what its screen shows. KNOB PAGES / PAD PAGES: your own FUNC pages and pad pages.");
        if (midiMapLayer_ == kPadPage) {
            DrawPadEditor(app, padUi_);
            ImGui::Spacing();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(vis::kLiveOn), "LIVE ON THE LAUNCHKEY");
            if (ImGui::IsItemHovered()) Hint("Every change works on the Launchkey at once. Saved on this Mac for every project (Library/launchkey_layouts.txt).");
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 110.0f);
            if (ImGui::Button("CLOSE", ImVec2(110.0f, 0)) || t8::desktop::interaction::KeyCancel()) {
                if (padUi_.savePending) { lklayout::G().dirty = true; padUi_.savePending = false; }
                ImGui::CloseCurrentPopup();
            }
        } else if (midiMapLayer_ == kLayoutPage) {
            DrawLayoutEditor(app, layoutUi_);
            ImGui::Spacing();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(vis::kLiveOn), "LIVE ON THE LAUNCHKEY");
            if (ImGui::IsItemHovered()) Hint("Every change works on the Launchkey at once. Saved on this Mac for every project (Library/launchkey_layouts.txt).");
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 110.0f);
            if (ImGui::Button("CLOSE", ImVec2(110.0f, 0)) || t8::desktop::interaction::KeyCancel()) {
                if (layoutUi_.savePending) { lklayout::G().dirty = true; layoutUi_.savePending = false; }   // a name still being typed is kept
                ImGui::CloseCurrentPopup();
            }
        } else if (midiMapLayer_ == kScreenPage) {
            DrawScreenEditor(app, screenUi_);
            lkscreens::State& ls = lkscreens::G();
            ImGui::Spacing();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(vis::kLiveOn), "LIVE ON THE LAUNCHKEY");
            if (ImGui::IsItemHovered()) Hint("While this window is open, the screen chosen on the left is on the Launchkey too (when it is plugged in). Close the window: the Launchkey shows its usual screens again, with your changes.");
            ImGui::SameLine();
            const float right = ImGui::GetWindowContentRegionMax().x;
            const float backW = 230.0f, resetW = 190.0f, closeW = 110.0f;
            ImGui::SetCursorPosX(right - backW - resetW - closeW - 16.0f);
            const int sel = screenUi_.sel;
            const bool selKnob = sel >= lkscreens::kRestPages;
            const bool selChanged = selKnob ? ls.screens.knobs[static_cast<size_t>(sel - lkscreens::kRestPages)].Changed()
                                            : ls.screens.rest[static_cast<size_t>(std::clamp(sel, 0, lkscreens::kRestPages - 1))].Changed();
            ImGui::BeginDisabled(!selChanged);
            if (ImGui::Button("BACK TO STANDARD (this screen)", ImVec2(backW, 0))) {
                if (selKnob) ls.screens.knobs[static_cast<size_t>(sel - lkscreens::kRestPages)] = lkscreens::KnobScreen{};
                else ls.screens.rest[static_cast<size_t>(sel)] = lkscreens::RestScreen{};
                ls.dirty = true; ++ls.version; screenUi_.shownSel = -1;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(ls.screens.Count() == 0);
            ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(vis::kDangerBtn));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vis::V4(vis::kDangerBtnHi));
            if (ImGui::Button(screenUi_.resetArmed ? "CLICK AGAIN: RESET" : "RESET ALL SCREENS", ImVec2(resetW, 0))) {
                if (screenUi_.resetArmed) { ls.screens.ResetAll(); ls.dirty = true; ++ls.version; screenUi_.resetArmed = false; screenUi_.shownSel = -1; app.SetStatus("LAUNCHKEY: EVERY SCREEN IS THE PROGRAM'S OWN AGAIN"); }
                else screenUi_.resetArmed = true;
            }
            ImGui::PopStyleColor(2);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Every screen back to the program's own (texts, names, pictures). Asks for a second click.");
            ImGui::SameLine();
            if (ImGui::Button("CLOSE", ImVec2(closeW, 0)) || t8::desktop::interaction::KeyCancel()) ImGui::CloseCurrentPopup();
        } else {
        const int page = std::clamp(midiMapLayer_, 0, midimap::kLayers + midimap::kPadLayers - 1);
        const bool pads = page >= midimap::kLayers;
        const int layer = pads ? page - midimap::kLayers : page;
        const int rows = pads ? midimap::kPads : midimap::kKnobs;
        std::string defaults[midimap::kPads];
        {   // the Launchkey's own names for the selected instrument (a drum's first knobs are TUNE, DECAY)
            SceneLock lock(app.sequencer.PatternMutex(), "MIDI MAP");
            const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            for (int k = 0; k < rows; ++k) {
                if (pads) { defaults[k] = LaunchkeyDaw::PadDefault(app, layer, k); continue; }
                const lk::Knob kn = lk::ReadKnob(app, track, k + 8 * layer);
                defaults[k] = kn.active ? kn.name : "-";
            }
        }
        const ImVec4 blue = vis::V4(vis::kLearn);
        auto pill = [&](const char* text, bool fixed) {
            ImGui::SameLine(0, 8);
            ImGui::PushFont(nullptr, vis::kMinTextPt);
            ImGui::TextColored(fixed ? vis::kOnV : vis::V4(vis::kTextDim), "%s", text);
            ImGui::PopFont();
        };
        // 16 pad rows: the table scrolls inside a fixed height so the window still fits a small screen
        const float tableH = pads ? std::min(ImGui::GetFrameHeightWithSpacing() * 10.5f, vp->WorkSize.y * 0.5f) : 0.0f;
        if (ImGui::BeginTable("##mmtable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit | (pads ? ImGuiTableFlags_ScrollY : 0),
                              ImVec2(0, tableH))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("LAUNCHKEY", ImGuiTableColumnFlags_WidthFixed, 110.0f);
            ImGui::TableSetupColumn("DOES", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("SCREEN NAME", ImGuiTableColumnFlags_WidthFixed, 140.0f);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 30.0f);
            ImGui::TableHeadersRow();
            for (int k = 0; k < rows; ++k) {
                ImGui::PushID(k);
                midimap::Binding& b = pads ? mg.map.AtPad(layer, k) : mg.map.At(layer, k);
                const std::string tag = pads ? midimap::PadTag(layer, k) : midimap::KnobTag(layer, k);
                char rowName[32];
                if (pads) std::snprintf(rowName, sizeof rowName, "Pad %d %s", k % 8 + 1, k < 8 ? "top" : "low");
                else std::snprintf(rowName, sizeof rowName, "Knob %d", k + 1);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();   // every row as tall as one with a SCREEN NAME box, the text in the middle
                if (!b.Empty()) ImGui::TextColored(blue, "%s", rowName); else ImGui::TextUnformatted(rowName);
                ImGui::TableSetColumnIndex(1);
                ImGui::AlignTextToFramePadding();
                if (b.Empty()) {
                    ImGui::TextUnformatted(defaults[k].c_str());
                    if (!pads) pill("selected instrument", false);
                } else {
                    const std::string what = b.area.empty() ? b.label : b.area + "  " + b.label;
                    ImGui::TextColored(blue, "%s", what.c_str());
                    pill(b.FollowsInstrument() ? "selected instrument" : pads ? "presses this button" : "always this", !b.FollowsInstrument());
                }
                ImGui::TableSetColumnIndex(2);
                ImGui::AlignTextToFramePadding();
                if (b.Empty()) {
                    ImGui::TextDisabled("%s", pads ? "" : defaults[k].c_str());
                } else {
                    char* buf = midiScreenBuf_[k];
                    ImGui::SetNextItemWidth(130.0f);
                    const ImGuiID boxId = ImGui::GetID("##scr");
                    if (ImGui::GetActiveID() != boxId) std::snprintf(buf, 16, "%s", b.screen.c_str());
                    ImGui::InputText("##scr", buf, midimap::kScreenNameMax + 1, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_AutoSelectAll);
                    if (ImGui::IsItemHovered()) Hint("The name on the Launchkey screen when this %s works (up to %d letters, A-Z and digits).", pads ? "pad" : "knob", midimap::kScreenNameMax);
                    if (ImGui::IsItemDeactivatedAfterEdit()) { b.screen = midimap::ScreenName(buf); mg.dirty = true; }
                }
                ImGui::TableSetColumnIndex(3);
                if (!b.Empty()) {
                    if (MiniButton("X", 24.0f)) {
                        if (pads) mg.map.ClearPad(layer, k); else mg.map.Clear(layer, k);
                        mg.dirty = true;
                        mg.message = tag + (pads ? " IS THE LAUNCHKEY'S OWN PAD AGAIN" : " IS THE LAUNCHKEY'S OWN KNOB AGAIN");
                    }
                    if (ImGui::IsItemHovered()) Hint("Back to the Launchkey's own %s (%s).", pads ? "pad" : "knob", defaults[k].c_str());
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (ImGui::Button("LEARN...", ImVec2(110, 0))) { if (!mg.on) mg.Toggle(); ImGui::CloseCurrentPopup(); }
        if (ImGui::IsItemHovered()) Hint("Closes this window and turns MIDI MAP on: click a knob or a button of the program, then turn a knob / press a pad on the Launchkey.");
        ImGui::SameLine();
        const float right = ImGui::GetWindowContentRegionMax().x;
        const float resetW = 270.0f, closeW = 110.0f;
        ImGui::SetCursorPosX(right - resetW - closeW - 8.0f);
        ImGui::BeginDisabled(mg.map.Count() == 0);
        ImGui::PushStyleColor(ImGuiCol_Button, vis::V4(vis::kDangerBtn));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vis::V4(vis::kDangerBtnHi));
        if (ImGui::Button(midiResetArmed_ ? "CLICK AGAIN: RESET ALL" : "RESET ALL TO LAUNCHKEY DEFAULT", ImVec2(resetW, 0))) {
            if (midiResetArmed_) { mg.map.ResetAll(); mg.dirty = true; midiResetArmed_ = false; mg.message = "MIDI MAP: EVERY LAUNCHKEY KNOB AND PAD IS ITS OWN AGAIN"; }
            else midiResetArmed_ = true;
        }
        ImGui::PopStyleColor(2);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Forgets every knob and pad you learned (all pages). Asks for a second click.");
        ImGui::SameLine();
        if (ImGui::Button("CLOSE", ImVec2(closeW, 0)) || t8::desktop::interaction::KeyCancel()) ImGui::CloseCurrentPopup();
        }   // the table pages
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

// N1 (LIVE-5 / LIVE-6): Settings > Audio. A change is saved at once and restarts the sound for a moment (the same path as
// Settings > Restart Audio); main.cpp opens the device and reports what it really got.
void MenuBar::DrawAudioDialog(AppState& app) {
    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.38f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("AudioDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
        const char* kDefaultName = "System default (follows the Mac)";
        ImGui::TextColored(vis::kTextV, "Audio");
        ImGui::TextDisabled("Remembered between launches. Changing anything restarts the sound for a moment (a running recording gets a short gap).");
        ImGui::Spacing();

        ImGui::TextUnformatted("OUTPUT");
        ImGui::SetNextItemWidth(360);
        const std::string& chosen = app.audioOutputChoice;
        const bool chosenPlugged = std::find(app.audioOutputs.begin(), app.audioOutputs.end(), chosen) != app.audioOutputs.end();
        const std::string preview = chosen.empty() ? std::string(kDefaultName) : chosenPlugged ? chosen : chosen + "  (not plugged in)";
        if (ChoiceBegin("##audioout", preview.c_str())) {
            std::string pick = chosen;
            if (ImGui::Selectable(kDefaultName, chosen.empty())) pick.clear();
            if (!chosen.empty() && !chosenPlugged) ImGui::Selectable((chosen + "  (not plugged in)").c_str(), true);
            for (const std::string& n : app.audioOutputs) if (ImGui::Selectable(n.c_str(), n == chosen)) pick = n;
            ChoiceEnd();
            if (pick != chosen) { app.audioOutputChoice = pick; app.audioRestartRequested = true; }
        }
        ImGui::TextDisabled("If the chosen output is unplugged, the sound goes to the system default and comes back when it returns.");
        ImGui::Spacing();

        ImGui::TextUnformatted("BUFFER");
        const int rate = app.audioOpenedRate > 0 ? app.audioOpenedRate : app.engine.SampleRate();
        char labs[3][40];
        const char* labPtr[3];
        int bufIdx = 0;
        for (int i = 0; i < 3; ++i) {
            const int b = audiosettings::kBufferChoices[i];
            std::snprintf(labs[i], sizeof(labs[i]), "%d  (%.1f ms)", b, audiosettings::BufferMs(b, rate));
            labPtr[i] = labs[i];
            if (app.audioBufferChoice == b) bufIdx = i;
        }
        if (Segmented("##audiobuf", &bufIdx, labPtr, 3, 118.0f)) {
            app.audioBufferChoice = audiosettings::kBufferChoices[bufIdx];
            app.audioRestartRequested = true;
        }
        ImGui::TextDisabled("Smaller = pads answer faster.  Bigger = safer from crackles on a busy computer.");
        ImGui::TextDisabled("If DSP/XRUN shows dropouts, take 256 or 512.");
        ImGui::Spacing();

        Mixer& mx = app.engine.GetMixer();
        if (app.audioOpenedRate <= 0) {
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(vis::kRed), "Now: no output device found. The program tries again every few seconds.");
        } else {
            if (app.audioOnFallback)
                ImGui::TextColored(vis::kTextV, "\"%s\" is not plugged in or could not be opened: playing on the system output.", app.audioOutputChoice.c_str());
            const int frames = mx.audioBufferFrames.load(std::memory_order_relaxed) > 0 ? mx.audioBufferFrames.load(std::memory_order_relaxed) : app.audioOpenedFrames;
            const unsigned drops = mx.audioXruns.load(std::memory_order_relaxed);
            char dropText[48];
            if (drops == 0) std::snprintf(dropText, sizeof(dropText), "No dropouts this session.");
            else std::snprintf(dropText, sizeof(dropText), "%u dropout%s this session.", drops, drops == 1 ? "" : "s");
            const ImU32 col = drops == 0 ? vis::kTeal : vis::kAccent;
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(col), "Now: %s, %d Hz, %d frames = %.1f ms. %s",
                               app.audioOpenedName.empty() ? "system output" : app.audioOpenedName.c_str(),
                               app.audioOpenedRate, frames, audiosettings::BufferMs(frames, app.audioOpenedRate), dropText);
        }
        ImGui::Spacing();
        if (ImGui::Button("CLOSE", ImVec2(120, 0)) || t8::desktop::interaction::KeyCancel()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

void MenuBar::DrawVersionsDialog(AppState& app) {
    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.38f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("VersionsDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(vis::kTextV, "Versions of \"%s\"", userdirs::ProjectDisplayName(app.projectPath).c_str());
        ImGui::TextDisabled("Dated copies the program makes when a project is opened and before the first save of a session.");
        ImGui::BeginChild("##verlist", ImVec2(460, 170), ImGuiChildFlags_Borders);
        if (backups_.empty()) ImGui::TextDisabled("(no versions yet - they are made automatically)");
        for (const std::string& b : backups_) {
            const bool armed = restoreArmed_ == b;
            if (ImGui::Selectable((BackupLabel(b) + "##" + b).c_str(), armed)) restoreArmed_ = armed ? std::string() : b;
        }
        ImGui::EndChild();
        if (!restoreArmed_.empty()) {
            ImGui::TextColored(vis::kTextV, "Replace the open project with the version of %s?", BackupLabel(restoreArmed_).c_str());
            ImGui::TextDisabled("The project file becomes this version. Changes you have not saved are lost.");
            if (ImGui::Button("RESTORE", ImVec2(120, 0))) {
                app.RestoreBackupFile(restoreArmed_);   // takes the scene lock only for the short swaps (LIVE-4)
                restoreArmed_.clear();
                backups_ = ListProjectBackups(app.projectPath);
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("CLOSE", ImVec2(120, 0)) || t8::desktop::interaction::KeyCancel()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

void MenuBar::DrawBeatsDialog(AppState& app) {
    ImGui::PushFont(nullptr, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
    const float kW = 470.0f;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.38f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("BeatsDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(vis::kTextV, "My Beats");
        ImGui::TextDisabled("Save the drums of the edited scene, reuse them anywhere. Same name = update that beat.");
        ImGui::SetNextItemWidth(250);
        const bool beatEnter = ImGui::InputTextWithHint("##newbeat", "beat name", newBeat_, sizeof(newBeat_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0, 6);
        if ((ImGui::Button("SAVE BEAT", ImVec2(96, 0)) || beatEnter) && newBeat_[0] != '\0') {
            SceneLock lock(app.sequencer.PatternMutex(), "MENU");
            app.SaveCurrentAsCustomPattern(newBeat_);
            newBeat_[0] = '\0';
        }
        if (ImGui::IsItemHovered()) Hint("Saves the drum tracks of the scene you are editing into the Library.");

        const auto beats = app.CustomPatternNamesCached();   // copy: the list changes when we rename / delete below
        ImGui::BeginChild("##beatlist", ImVec2(kW, 150), ImGuiChildFlags_Borders);
        if (beats.empty()) ImGui::TextDisabled("(no saved beats yet)");
        std::string applyName, renameName, deleteName;
        for (const std::string& n : beats) {
            ImGui::PushID(n.c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(n.c_str());
            ImGui::SameLine(kW - 200.0f);
            if (MiniButton("APPLY")) applyName = n;
            if (ImGui::IsItemHovered()) Hint("Replace the drum tracks of the edited scene with this beat (undoable)");
            ImGui::SameLine(0, 4);
            if (MiniButton("RENAME")) renameName = n;
            ImGui::SameLine(0, 4);
            const bool armed = deleteArmed_ == n;
            if (MiniButton(armed ? "SURE?" : "DELETE")) { if (armed) deleteName = n; else deleteArmed_ = n; }
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (!applyName.empty()) {
            SceneLock lock(app.sequencer.PatternMutex(), "MENU");
            app.ApplyCustomPattern(applyName);
        }
        if (!renameName.empty()) {
            renameTarget_ = renameName;
            std::snprintf(renameBuf_, sizeof(renameBuf_), "%s", renameName.c_str());
            ImGui::OpenPopup("BeatRename");
        }
        if (!deleteName.empty()) { app.DeleteCustomPattern(deleteName); deleteArmed_.clear(); }
        if (NamePrompt("BeatRename", renameBuf_, sizeof(renameBuf_), "RENAME BEAT", "RENAME")) app.RenameCustomPattern(renameTarget_, renameBuf_);

        ImGui::TextDisabled("%s", userdirs::Tilde(userdirs::BeatsDir()).c_str());
        ImGui::SameLine(kW - 120.0f);
        if (ImGui::Button("CLOSE", ImVec2(120, 0)) || t8::desktop::interaction::KeyCancel()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

} // namespace t8::desktop
