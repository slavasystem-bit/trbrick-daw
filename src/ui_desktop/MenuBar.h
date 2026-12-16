#pragma once
// The menu bar (v44.19, U8c): File / Edit / View / Library / Settings across the top of the window, the way every Mac program has
// it. It replaces the old FILE drawer: one place for the document, for Undo / Copy / Paste, for the size of the interface, for the
// user's library and for the audio settings. Nothing here is a performance control. Call DrawMenuBar inside the shell window
// (created with ImGuiWindowFlags_MenuBar).
#include "app/AppState.h"
#include "LaunchkeyScreenEditor.h"
#include "LaunchkeyLayoutEditor.h"
#include "LaunchkeyPadEditor.h"
#include <string>
#include <vector>

namespace t8::desktop {

class MenuBar {
public:
    void Draw(AppState& app);
    // true while stems or MIDI capture are armed (the File menu is tinted so a running capture is never forgotten).
    static bool AnyCaptureActive(AppState& app);
    // "Cmd+" on macOS, "Ctrl+" elsewhere: the prefix of the shortcut texts shown in the menus.
    static const char* CmdPrefix();
    // E3: the touch layout's MENU tab draws the same menus big, for a finger (font, item height, room).
    void SetTouch(bool on) { touch_ = on; }

private:
    void DrawVersionsDialog(AppState& app);
    void DrawBeatsDialog(AppState& app);
    void DrawAudioDialog(AppState& app);
    void DrawMidiMapDialog(AppState& app);   // MIDI LEARN: Settings > MIDI Map... (the approved mockup midi_learn)

    bool touch_ = false;
    bool openVersions_ = false, openBeats_ = false, openAudio_ = false, openMidiMap_ = false;
    int midiMapLayer_ = 0;                   // the page the table shows: knob pages 0-1, then pad pages
    bool midiResetArmed_ = false;            // RESET ALL asks for a second click
    ScreenEditorUi screenUi_;                // the SCREEN page (the Launchkey screen editor)
    LayoutEditorUi layoutUi_;                // the KNOB PAGES page (the person's own FUNC pages)
    PadEditorUi padUi_;                      // the PAD PAGES page (the person's own pad pages)
    char midiScreenBuf_[16][16] = {};        // the SCREEN NAME boxes of the shown page (16 pad rows)
    std::vector<std::string> backups_;
    std::string restoreArmed_;
    char newBeat_[48] = "";
    char renameBuf_[48] = "";
    std::string renameTarget_, deleteArmed_;
};

} // namespace t8::desktop
