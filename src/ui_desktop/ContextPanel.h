#pragma once
// The LIVE screen's context block: everything about the SELECTED instrument,
// laid out so nothing needs a sub-tab, collapse or scroll. What it shows
// follows the selection in the Sequencer:
//
//   left   KIT + SAMPLE (drums) / SAMPLE (sampler) / PRESET + ENGINE (synths, chord), then OUTPUT: LEVEL, PAN, STEPS, SWING
//   right  the same tabs for all twelve: VOICE | FX | OSC / LFO (SAMPLE) | ENV | EQ | AUTO, and CHORDS on the chord tracks.
//          A tab is one picture and up to four fours of knobs (SoundBlock.h: the design and the names).
//   The touch layout and a narrow window put the tabs under the left part; everything else is the same.
//
// Every value is a ParamCell: click or drag it with the mouse, or select it
// with LEFT / RIGHT and change it with UP / DOWN (C3: the cell under the mouse
// while the mouse is on it; SHIFT = finer, as everywhere). Synth patch edits use the
// same SynthParams.h list and live-engine push everywhere.
#include <functional>
#include "PresetBrowser.h"
#include "app/AppState.h"
#include "ParamCell.h"
#include <array>
#include <string>
#include <vector>

namespace t8::desktop {

struct DpadKeys {
    bool up = false, down = false, left = false, right = false; // already auto-repeated
    bool coarse = false;                                         // shift held
};

class ContextPanel {
public:
    void Draw(AppState& app, const DpadKeys& keys);
    void ShowChordSound() { soundOnly_ = true; }
    // Pi touch layout (E3): the tabs of the instrument (VOICE, FX ...) go under PRESET + OUTPUT instead of beside them.
    void SetStacked(bool on) { stacked_ = on; }   // v44.46: CHORD LAB's SOUND view draws the chord instrument's SOUND tabs
    // C2 part 3: the short SOUND column of CHORD LAB: the preset of the chord instrument (< >, the browser), ALL KNOBS... and six knobs
    // (CUTOFF, ATTACK, RELEASE of the patch; WIDTH, REVERB, LEVEL of the chord track). The same values the instrument block edits.
    // Returns true when ALL KNOBS... was pressed (CHORD LAB then shows the whole instrument block).
    bool DrawChordSoundColumn(AppState& app, ImVec2 at, float width, float height);

private:
    bool stacked_ = false;
    // ---- per-frame cell bookkeeping (see ParamCell.h) ----
    int cellCounter_ = 0;      // index handed to the next cell this frame
    int lastCellCount_ = 0;    // cells drawn last frame (bounds LEFT / RIGHT)
    int selCell_ = 0;          // selected cell
    int hoverNow_ = -1, hoverPrev_ = -1;   // C3: the cell under the mouse this / last frame (-1 = none)
    int KeyCell() const { return hoverPrev_ >= 0 ? hoverPrev_ : selCell_; }   // the cell Up / Down change
    bool pendingUndo_ = false; // push one undo before the next real change
    DpadKeys keys_;
    ImVec2 cellSize_{60.0f, 68.0f};
    static constexpr int kMaxCells = 96;
    float accum_[kMaxCells] = {};
    // ---- the body of a tab: a picture and up to four fours of cells ----
    static constexpr float kFourGap = 8.0f;
    struct Body { ImVec2 at; float w = 0.0f, h = 0.0f, picW = 0.0f, fourW = 0.0f; int fours = 0; std::array<bool, 4> lit{}; };
    Body body_;
    bool narrow_ = false;      // the tabs stand under PRESET + OUTPUT this frame
    std::array<int8_t, kMaxCells> cellFour_{};   // the four each cell stood in last frame (-1 = OUTPUT)
    int fourInHand_ = -1;
    int FourInHand() const { return fourInHand_; }   // the four of the cell under the mouse / selected
    void BodyBegin(int fours);
    void BodyEnd(int tab);
    void FourRect(int f, ImVec2& a, ImVec2& b) const;
    void Place(int f, int i, int slot = -1);
    ImVec2 PictureBegin();
    void PatchAt(AppState& app, int ti, int f, int i, int slot, const char* name);   // the patch knob `name`, if this engine has it
    void TabRow(AppState& app, int ti);

    // ---- chord / preset UI state ----
    char presetName_[48] = "";
    int tab_ = 0;              // the SoundTab in use, one for all instruments
    bool chords_ = false;      // the CHORDS tab of the chord tracks is open
    bool soundOnly_ = false;   // this Draw is inside CHORD LAB: no CHORDS tab, the lab around it is that
    int ActiveTab(const Track& t) const;
    void SetTab(int tab);
    int eqDrag_ = -1;          // EQ curve node being dragged (0 HPF, 1 low, 2 mid, 3 high), -1 = none
    int autoParam_ = 0;        // v44.39: the knob the AUTO tab draws (an AutoParam)
    int lastPreset_[kNumSynthTracks + kNumChordTracks] = {-1, -1, -1, -1, -1};   // the preset picked last per slot (PresetSlotForTrack); only settles which name to show when two presets are the same sound
    int CurrentPreset(AppState& app, int ti);   // the preset the instrument sounds like in the edited scene, -1 = none

    // cell helpers
    template <class Apply>
    void FloatCell(AppState& app, const char* id, const char* cap, float cur, float lo, float hi,
                   float step, const char* text, Apply&& apply, bool dim, float def,
                   bool wholeSteps = false);   // C3: `def` = what Option+click puts back; `wholeSteps`: the value is rounded (no finer Shift+arrow step; step >= 1 counts too)
    int DiscreteCell(const char* id, const char* cap, const char* text, bool dim = false);
    void PatchCell(AppState& app, int ti, int paramIndex);

    // layout helpers
    void BlockBegin(const char* title);
    void BlockEnd(bool separator = true);

    // content
    void DrawHeader(AppState& app, int ti);
    void DrawDrumVoice(AppState& app, int ti);
    void DrawDrum(AppState& app, int ti);
    void DrawKitBlock(AppState& app, int ti, float width);
    std::string DrumVariantLabel(AppState& app, int ti, int v, int nVar);   // C4b: kick.wav, kick_2.wav ... of the edited scene's kit
    void HearDrum(AppState& app, const Track& t, const std::shared_ptr<const SampleBuffer>& buf);
    std::vector<SamplePtr> hearKeep_;   // C4b: the last few HEAR samples stay alive here (the audio thread may hold the one that plays)
    int DrumVariantNow(AppState& app, int ti, int* count, bool* mixed);
    void PickDrumVariant(AppState& app, int ti, int v, int count);
    void DrawDrumSample(AppState& app, int ti);
    void DrawDrumEnv(AppState& app, int ti);
    void DrawSampler(AppState& app, int ti);        // v44.50: the 11th instrument
    void DrawSampleTab(AppState& app, int ti);      // SAMPLE / LFO of the sampler and of a SAMPLE engine
    void DrawSamplerFilter(AppState& app, int ti);  // the sampler's VOICE tab (format 15), the same cells as a synth's
    void DrawSamplerEnv(AppState& app, int ti);     // the sampler's ENV tab (format 17)
    void DrawSamplerLfo(AppState& app, SamplerPatch& sp, const std::function<void()>& push, int four);
    static SynthPatch SamplerView(const SamplerPatch& sp);
    void DrawSampleBlock(AppState& app, int ti, float width);
    // v44.52: ONE editor for the sample of a drum track and of the sampler -- the same card, the same knobs, the same words.
    // `ed` is the track's SampleEdit (the sampler's patch is copied in and out by the caller through onChange).
    // C4b (d): what a gesture on the card asks for (the caller applies it, with one Undo per gesture):
    //   drag the white line = START, the coloured line = the end (LENGTH); on HITS: click empty = add a mark, drag a mark = move it,
    //   double-click a mark = delete it, right-click = the marks menu.
    struct WaveGesture {
        bool lines = false, marks = false;   // in: which gestures this card offers
        bool begin = false;                  // out: a drag started this frame (push Undo now)
        bool edit = false; float start = 0.0f, length = 1.0f;   // out: new START / LENGTH
        int moveMark = -1; float moveFrac = 0.0f;               // out: mark `moveMark` goes to moveFrac (of the whole sample)
        bool addMark = false, delMark = false, menu = false; float frac = 0.0f;   // out: at frac
    };
    void DrawWaveCard(AppState& app, const char* id, const float* data, int frames, int channels, int sampleRate, const SampleEdit& ed,
                      float width, float height, ImU32 tc, int slices, const char* emptyMsg, bool* clicked,
                      const uint16_t* marks = nullptr, int markCount = 0, WaveGesture* gest = nullptr);   // marks: HITS slices (v44.52.1)
    int waveDrag_ = 0;              // C4b (d): 0 none, 1 START, 2 end, 3 a mark (waveDragMark_), 4 pressed on nothing
    int waveDragMark_ = -1;
    bool waveDragMoved_ = false;
    float waveMenuFrac_ = 0.0f; int waveMenuTgt_ = 0;   // the marks menu
    enum SampleKnob { kSmpStart, kSmpLength, kSmpAttack, kSmpKey, kSmpFine, kSmpGain, kSmpDirection };
    struct SampleKey { int8_t* semi = nullptr; bool pending = false, dim = false; };   // Sample KEY: where it is kept, still being prepared, not used now
    void SampleCell(AppState& app, SampleKnob which, SampleEdit& ed, const std::function<void()>& onChange, bool drum, const SampleKey& key);
    bool ToolButton(const char* label, const char* oldKey, ImVec2 size);
    void PanCell(AppState& app, int ti, const char* id);
    void DrawPatchLfo(AppState& app, int ti, int four);
    void DrawSound(AppState& app, int ti);
    void DrawChords(AppState& app, int ti);
    void DrawAuto(AppState& app, int ti, float availW);   // v44.39: curves of the instrument's knobs over the scene
    void DrawFx(AppState& app, int ti);      // sends, inserts, stereo: the same for all twelve
    void DrawEqTab(AppState& app, int ti);   // the shared EQ picture + bands
    void DrawOutputBlock(AppState& app, int ti);              // C3 part 3: OUTPUT of every instrument: LEVEL, PAN / STEPS, SWING
    void DrawPresetBlock(AppState& app, int ti, float width);
    void ApplyPresetToTrack(AppState& app, int ti, int idx);   // PRESET block + browser share this
    // v44.50: the waveform of the sample shown on the sampler's card, reduced to min / max pairs once per sample (never per frame)
    struct WavePeaks { const void* ptr = nullptr; int frames = 0; std::vector<float> peaks; };   // 2 floats (min, max) per column
    WavePeaks wave_[2];   // the card at the left, the picture of the SAMPLE tab
    double hearOffAt_ = 0.0;   // v44.53: HEAR of a SAMPLE synth: when the note is released (ImGui time), and where
    int hearTgt_ = -1;
    void StopHear(AppState& app) { if (hearOffAt_ <= 0.0) return; if (hearTgt_ >= kNumSynthTracks) app.engine.ChordNoteOff(hearTgt_ - kNumSynthTracks); else if (hearTgt_ >= 0) app.engine.SynthNoteOff(hearTgt_); hearOffAt_ = 0.0; }
    float hitSens_ = 0.5f;   // v44.52.1: the sensitivity of FIND HITS (not saved: the marks are)
    PresetBrowser browser_;
};

} // namespace t8::desktop
