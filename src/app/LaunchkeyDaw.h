#pragma once
// Launchkey Mini MK4, part 2: the knobs, pads, track buttons and screen, in the Launchkey's DAW mode (map approved by the person,
// December 2026):
//   8 knobs   = FILTER, RESO, REVERB, DELAY, ATTACK, DECAY, SUSTAIN, RELEASE of the selected instrument
//               (a drum: TUNE, DECAY, REVERB, DELAY; a knob with nothing to turn shows "-" on the screen)
//   pads      = select an instrument: top row KICK SNARE CLAP CLOSED HH OPEN HH PERC, bottom row BASS SYNTH 2 SYNTH 3 CHORD SAMPLER
//               (changed by the person on 2026-12-06; each lit in its own colour, the selected one bright)
//   pad page  = the pad bank buttons: UP = the instruments (above), DOWN = scenes and chords (review of #99: the firmware keeps
//               Shift + pad for its own knob / pad modes, so Shift is not used):
//                 top pads = LIVE scenes 1-8 (a press = a click on the scene pad: launch on the LAUNCH grid, or what CLICK / DECKS say)
//                 low pads = chord bank 1-8 (a press = a click on the chord slot); the lights and the screen follow the page
//   < >       = the previous / next instrument (like Cmd+Left / Right)
//   screen    = while a knob turns: its name and value, and (part 3) a picture: the filter curve, the envelope shape or a level bar;
//               else the instrument, its sound engine, the scene and the tempo, or on the
//               scenes page what the pads mean and what plays (mockup launchkey_oled, approved 2026-12-06).
//
// Protocol (Novation's Launchkey MK4 programmer's reference v2; the button / pad / knob numbers come from Ardour's Launchkey 4
// driver because the reference prints those tables as pictures). Not yet checked against a real device.
//
// Threads: the pad / knob / button messages arrive on CoreMIDI's thread and wait in a MidiMsgRing (one writer, one reader, no lock);
// everything else here runs on the screen thread, under the scene lock while it changes the project.
#include "app/AppState.h"
#include "app/LaunchkeyBitmap.h"
#include "app/LaunchkeyBrowse.h"
#include "app/LaunchkeyLayout.h"
#include "app/LaunchkeyPictures.h"
#include "app/LaunchkeyScreens.h"
#include "app/MidiKeys.h"
#include "app/MidiMap.h"
#include "app/SynthParams.h"
#include "core/Wavetables.h"
#include "ui_desktop/MixerSync.h"
#include "ui_desktop/TrackStyle.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace t8 {

// One writer (CoreMIDI's thread), one reader (the screen). A full ring drops the newest message (256 is ~1 s of fast knob turns).
class MidiMsgRing {
public:
    bool Push(const MidiMsg& m) {
        const unsigned h = head_.load(std::memory_order_relaxed), t = tail_.load(std::memory_order_acquire);
        if (h - t >= kSize) return false;
        buf_[h & (kSize - 1)] = m;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    bool Pop(MidiMsg& m) {
        const unsigned t = tail_.load(std::memory_order_relaxed), h = head_.load(std::memory_order_acquire);
        if (t == h) return false;
        m = buf_[t & (kSize - 1)];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
private:
    static constexpr unsigned kSize = 256;   // a power of two
    std::array<MidiMsg, kSize> buf_{};
    std::atomic<unsigned> head_{0}, tail_{0};
};

namespace lk {

using Bytes = std::vector<uint8_t>;
constexpr uint8_t kSysex[] = {0xF0, 0x00, 0x20, 0x29, 0x02, 0x13};   // Novation, Launchkey Mini MK4 (0x14 = the full-size MK4)

// Incoming, DAW port
constexpr int kKnobCc0 = 0x55;        // knobs 1-8: CC 55h-5Ch (relative: 64 = no move, 65 = one step clockwise, 63 = one back)
constexpr int kPadTop0 = 0x60;        // top pads: notes 60h-67h
constexpr int kPadLow0 = 0x70;        // bottom pads: notes 70h-77h
constexpr int kTrackLeftCc = 0x67, kTrackRightCc = 0x66;
constexpr int kPageUpCc = 0x6A, kPageDownCc = 0x6B;               // the pad bank buttons (Ardour's Up / Down)
constexpr int kPlayCc = 0x73, kRecCc = 0x75;                       // Ardour's Play / RecEnable (Mac test of 2026-12-07: they did nothing)
constexpr int kKnobPageUpCc = 0x33, kKnobPageDownCc = 0x34;        // the arrows ▲ / ▼ beside the knobs (sem's MIDI Monitor, DAW mode, 2026-12-10: CC 51 / 52)
constexpr int kShiftCc = 0x3F;                                     // Shift (the reference: CC 3Fh, always on in DAW mode)
constexpr int kFunctionCc = 0x69;                                  // FUNC (Ardour's Function): the knob pages 1 -> 2 -> EQ
constexpr int kBrowseCc = 0x68;                                    // the arrow ▶ above FUNC (sem's MIDI Monitor, DAW mode, 2026-12-10: CC 104): the SAMPLES browser
// The SAMPLES browser's pads (approved mockup launchkey_samples): bottom 1-4 HEAR, AUTO, TAKE, FAVOURITE; top 8 closes it.
constexpr int kBrowseHearPad = 8, kBrowseAutoPad = 9, kBrowseTakePad = 10, kBrowseFavPad = 11, kBrowseClosePad = 7;
// The instrument of each pad (-1 = none): top row the six drums, bottom row BASS, SYNTH 2, SYNTH 3, CHORD, CHORD 2, SAMPLER (sem,
// 2026-12-14: CHORD 2 on bottom pad 5 right after CHORD, the sampler moves to pad 6 - the screen's order).
// Instruments page (sem 2026-12-21): REC MIDI lives on the Rec button only and the LFO pad is gone; top pad 8 = the preset list,
// bottom pad 8 = the next sound; top pad 7 and bottom pad 7 are free (dark). The LFO and REC MIDI stay as jobs for own pad pages.
constexpr int kBrowseListPad = 7, kBrowseItemPad = 15;   // top pad 8 / bottom pad 8 (instruments): a preset (kit) / a sound (sample); > confirms
inline int PadTrack(int pad) {
    if (pad >= 0 && pad < kNumDrumTracks) return pad;
    if (pad >= 8 && pad < 8 + kNumSynthTracks + 3) return kTrackOrder[kNumDrumTracks + (pad - 8)];
    return -1;
}

// Novation palette (velocity of a pad note). Unchecked on the MK4's pads.
constexpr int kRed = 5, kRedDim = 7;
constexpr int kOff = 0, kDimWhite = 1, kWhite = 3, kAmber = 9, kAmberDim = 11, kGreen = 21, kGreenDim = 23, kPurple = 53, kPurpleDim = 55;
// Each instrument's pad colour (bright when selected; the palette's darker shade of the same colour, +2, when not): the palette
// entry nearest to the instrument's colour on the screen (TrackColor: kick red, snare yellow, clap pink, closed HH cyan, open HH
// blue, perc silver, bass teal, synth 2 green, synth 3 lime, chord violet, sampler orange). The exact colour follows as RGB
// (PadRgb); the palette note stays first in case the RGB message is not taken. (Mac test of 2026-12-07: match the screen.)
// Mac test of 2026-12-07: the RGB message did not change the pads (the pads showed these palette colours), and bass / synth 2 /
// synth 3 looked blue / green / lime instead of the person's green / light green / yellow. Now the palette entries the person named
// for each instrument: top red, yellow, pink, light blue, blue, white; bottom green, light green, yellow, purple, orange.
constexpr int kTrackColour[kNumTracks] = {5, 13, 57, 37, 41, 3, 21, 17, 13, 49, 9, 53};   // CHORD 2: magenta
inline int TrackPadColour(int track, bool selected) {
    const int c = kTrackColour[std::clamp(track, 0, kNumTracks - 1)];
    return c == kWhite ? (selected ? kWhite : kDimWhite) : (selected ? c : c + 2);
}

// The instrument's colour on the screen (TrackStyle.h), 0..127 a channel for the pad's RGB message; dimmer when not selected.
inline std::array<int, 3> TrackPadRgb(int track, bool selected) {
    const ImU32 c = desktop::TrackColor(std::clamp(track, 0, kNumTracks - 1));
    const int r = static_cast<int>(c & 0xFF), g = static_cast<int>((c >> 8) & 0xFF), b = static_cast<int>((c >> 16) & 0xFF);
    const int div = selected ? 2 : 10;   // 0..255 -> 0..127, a fifth of that for the others
    return {r / div, g / div, b / div};
}
// Novation reference v2, "RGB colour": F0 00 20 29 02 13 01 43 <pad> <R> <G> <B> F7 (pad = the pad's DAW note, assumed;
// the reference prints the pad numbers as a picture; channels 0..127 assumed). Not yet checked on the device.
inline Bytes PadRgb(int note, const std::array<int, 3>& rgb) {
    Bytes b(std::begin(kSysex), std::end(kSysex));
    b.push_back(0x01); b.push_back(0x43); b.push_back(static_cast<uint8_t>(note & 0x7F));
    for (int v : rgb) b.push_back(static_cast<uint8_t>(std::clamp(v, 0, 127)));
    b.push_back(0xF7);
    return b;
}

// A button's light: a CC on channel 1 with the button's number, the value = palette colour (reference: "the same indices colour
// their LEDs").
inline Bytes ButtonLight(int cc, int colour) { return {0xB0, static_cast<uint8_t>(cc & 0x7F), static_cast<uint8_t>(colour & 0x7F)}; }

inline Bytes DawMode(bool on) { return {0x9F, 0x0C, static_cast<uint8_t>(on ? 0x7F : 0x00)}; }
inline Bytes PadLayoutDaw() { return {0xB6, 0x1D, 0x02}; }
constexpr int kKnobModeCc = 0x1E, kKnobModePluginValue = 0x02;   // the knobs' mode (channel 7); 2 = Plugin
inline Bytes KnobModePlugin() { return {0xB6, kKnobModeCc, kKnobModePluginValue}; }
inline Bytes KnobsRelative() { return {0xB6, 0x45, 0x7F}; }
inline Bytes FeatureControls() { return {0x9F, 0x0B, 0x7F}; }   // the reference: the Arp / Scale buttons report to the DAW (CC 49h / 4Ah)
// Display layout of a target (20h = the screen at rest, 15h-1Ch = the knobs): 1 = two lines (name, value), 2 = three lines.
inline Bytes ConfigureDisplay(int target, int config) {   // config: bits 0-4 arrangement, bit 5/6 = the Launchkey's own screen on touch / change
    Bytes b(std::begin(kSysex), std::end(kSysex));
    b.push_back(0x04); b.push_back(static_cast<uint8_t>(target & 0x7F)); b.push_back(static_cast<uint8_t>(config & 0x7F)); b.push_back(0xF7);
    return b;
}
// One text field of a target. The field byte is the plain field number (Mac test of 2026-12-07: the old "show" bit 6 on the field
// made the Launchkey ignore the text, the knob screen showed its own raw value 0). Like launchkey-sdk: configure the arrangement,
// fill the fields, then bring the target up with ShowDisplay.
inline Bytes DisplayText(int target, int field, const std::string& text) {
    Bytes b(std::begin(kSysex), std::end(kSysex));
    b.push_back(0x06); b.push_back(static_cast<uint8_t>(target & 0x7F));
    b.push_back(static_cast<uint8_t>(field & 0x3F));
    int n = 0;
    for (char c : text) {
        if (n >= 16) break;   // the reference gives no limit per line; 16 characters fit a 128-pixel line
        const unsigned char u = static_cast<unsigned char>(c);
        b.push_back(u >= 0x20 && u <= 0x7E ? u : static_cast<uint8_t>('?'));
        ++n;
    }
    b.push_back(0xF7);
    return b;
}
// Brings a target up on the screen with what it holds now (config 7Fh; 00h would cancel it).
inline Bytes ShowDisplay(int target) { return ConfigureDisplay(target, 0x7F); }
// A pad's light: channel 1 = steady, channel 2 = flashing (with the steady colour, one beat per period).
inline Bytes PadLight(int note, int colour, bool flash) { return {static_cast<uint8_t>(flash ? 0x91 : 0x90), static_cast<uint8_t>(note & 0x7F), static_cast<uint8_t>(colour & 0x7F)}; }

// ---- the 8 knobs of the selected instrument ----
struct Knob {
    const char* name = "-";
    bool active = false;
    float norm = 0.0f;      // where it stands, 0..1
    std::string text = "-";
};

inline std::string TrackName(const Track& t) { return TrackDisplayName(t); }
inline bool AsciiOnly(const std::string& s) { for (char c : s) if (static_cast<unsigned char>(c) >= 0x80) return false; return true; }
inline std::string Upper(std::string s) { for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; }

inline float LogNorm(float v, float lo, float hi) { return std::clamp(std::log(std::max(v, lo) / lo) / std::log(hi / lo), 0.0f, 1.0f); }
inline float LogFrom(float n, float lo, float hi) { return lo * std::pow(hi / lo, std::clamp(n, 0.0f, 1.0f)); }
inline float SqrtNorm(float v, float hi) { return std::sqrt(std::clamp(v / hi, 0.0f, 1.0f)); }
inline float SqrtFrom(float n, float hi) { const float c = std::clamp(n, 0.0f, 1.0f); return c * c * hi; }
inline std::string Hz(float f) { char b[24]; if (f >= 1000.0f) std::snprintf(b, sizeof b, "%.1f kHz", f / 1000.0f); else std::snprintf(b, sizeof b, "%d Hz", static_cast<int>(f + 0.5f)); return b; }
inline std::string Ms(float sec) { char b[24]; if (sec >= 1.0f) std::snprintf(b, sizeof b, "%.2f s", sec); else std::snprintf(b, sizeof b, "%d ms", static_cast<int>(sec * 1000.0f + 0.5f)); return b; }
// The engine's name on the Launchkey screen: SUBTRACTIVE did not fit (sem, 2026-12-09), the rest as the app says.
inline const char* EngineShort(SynthEngineType t) { return t == SynthEngineType::Subtractive ? "SUBSTR" : SynthEngineTypeName(t); }
inline std::string Pct(float v) { char b[16]; std::snprintf(b, sizeof b, "%d%%", static_cast<int>(v * 100.0f + 0.5f)); return b; }

constexpr int kKnobSlots = 26;   // two pages of 8, the EQ (FUNC), then Shift + knobs 3 / 4
constexpr int kEqSlot0 = 16;     // the EQ knobs: LOW CUT, LOW GAIN, LOW FREQ, MID GAIN, MID FREQ, Q, HIGH GAIN, HIGH FREQ
constexpr int kLfoSlot0 = 24;    // Shift + knob 3 / 4: LFO RATE / LFO DEPTH of the selected instrument (the person's map of 2026-12-07)
inline bool IsMixSlot(int k) { return k == 2 || k == 3 || (k >= 8 && k < kLfoSlot0); }   // LEVEL, PAN, the whole second page and the EQ
inline bool IsEqSlot(int k) { return k >= kEqSlot0 && k < kLfoSlot0; }
inline bool IsLfoSlot(int k) { return k >= kLfoSlot0 && k < kKnobSlots; }
// The Arp button (approved mockup launchkey_arp, 2026-12-07): the knobs are the CHORD's PLAY layer (CHORD LAB > PLAY, the scene's
// ChordPlay): MODE RATE GATE OCTAVES ORDER SMOOTH. Slots past kKnobSlots: the screen editor (kSlots = 26) never sees them.
// Knob 7 of the ARP page, STEPS (format 25), came later: its slot is the last MORE slot (kArpStepsSlot), so no slot number moved.
// Knob 8, ROTATE (format 26), likewise (kArpRotateSlot). ArpIndex gives 0..7 for the 8 ARP knobs (MODE RATE GATE OCTAVES ORDER SMOOTH STEPS ROTATE).
constexpr int kArpSlot0 = kKnobSlots, kArpKnobs = 6, kArpAll = 8;
inline int ArpIndex(int k);
inline bool IsArpSlot(int k) { return ArpIndex(k) >= 0; }
// FUNC's LFO and SONG pages (approved mockup launchkey_lfo_live, 2026-12-09). The LFO page = LFO RATE / DEPTH (slots 24, 25) and
// these 6: SHAPE, TARGET, then FLT ENV, GLIDE, DETUNE, SUB on a synth / the chord (the sampler: DECAY, SUSTAIN, RELEASE, FLT ENV). The SONG
// page = BPM, SWING, KEY, SCALE of the scene / project. Past the ARP slots: the screen editor never sees them.
constexpr int kLfoXSlot0 = kArpSlot0 + kArpKnobs, kLfoXKnobs = 6;
constexpr int kSongSlot0 = kLfoXSlot0 + kLfoXKnobs, kSongKnobs = 4;
static_assert(kSongSlot0 + kSongKnobs == lkscreens::kSeqSlot0, "the screen editor lists every knob slot, then the SEQ knobs");
static_assert(lklayout::kBaseSlots == lkscreens::kSeqSlot0 && lklayout::kMoreSlot0 == lkscreens::kMoreSlot0 &&
              lklayout::kMoreSlots == lkscreens::kMoreSlots && lklayout::kSlotCount == lkscreens::kSlots, "a knob page can hold every knob slot");
// MORE (sem 2026-12-09, «додай в список ще опцій»): jobs only a person's own knob page (KNOB PAGES) holds. Master: VOLUME, DRIVE,
// the LIVE filter (the pitch strip's HPF / LPF); the MASTER FX delay (TIME, FEEDBACK, TONE, LEVEL) and reverb (SIZE, DAMP, PRE,
// LEVEL); the instrument's FILTER DECAY, NOISE, UNISON, WT POSITION (wavetable), FM RANGE (FM). Ranges of the FX tab / sound panel.
constexpr int kMoreSlot0 = lkscreens::kMoreSlot0, kMoreKnobs = lkscreens::kMoreSlots;
enum MoreKnob { kMoreVolume, kMoreDrive, kMoreFilter, kMoreDlyTime, kMoreDlyFdbk, kMoreDlyTone, kMoreDlyLevel,
                kMoreRevSize, kMoreRevDamp, kMoreRevPre, kMoreRevLevel, kMoreFltDecay, kMoreNoise, kMoreUnison, kMoreWtPos, kMoreFmRange,
                kMoreEucHits, kMoreEucSteps, kMoreEucRotate, kMoreEngine, kMoreOscWave, kMoreOsc2Wave, kMoreOsc2Level, kMoreTrackLen, kMoreSceneLen,
                kMoreBrFiles, kMoreBrType, kMoreBrSource, kMoreSmpMode, kMoreSmpRoot, kMoreSmpStart, kMoreSmpLength, kMoreSmpDir, kMoreArpSteps, kMoreArpRotate };
constexpr int kArpStepsSlot = kMoreSlot0 + kMoreArpSteps, kArpRotateSlot = kMoreSlot0 + kMoreArpRotate;
inline int ArpIndex(int k) { return k >= kArpSlot0 && k < kArpSlot0 + kArpKnobs ? k - kArpSlot0 : k == kArpStepsSlot ? kArpKnobs : k == kArpRotateSlot ? kArpKnobs + 1 : -1; }
// A MORE job (not the ARP page's STEPS, which is an ARP knob that lives in the MORE numbers).
inline bool IsMoreSlot(int k) { return k >= kMoreSlot0 && k < kMoreSlot0 + kMoreKnobs && k != kArpStepsSlot && k != kArpRotateSlot; }
// A MORE job of the whole project (master / MASTER FX): its own sound undo step, no instrument tab.
inline bool IsProjectSlot(int k) { return IsMoreSlot(k) && k - kMoreSlot0 <= kMoreRevLevel; }
// EUCLID of the selected track (sem, 2026-12-10): HITS (0 = off, more = EUCLID ON), STEPS, ROTATE. Their own undo steps (AppState).
inline bool IsEuclidSlot(int k) { return IsMoreSlot(k) && k - kMoreSlot0 >= kMoreEucHits && k - kMoreSlot0 <= kMoreEucRotate; }
// STEPS while EUCLID is off: the figure the next HITS turn starts with (16 = one bar, sem 2026-12-10).
// LENGTH of the selected track in steps (sem 2026-12-11, «саме довжину доріжки»): the TRACK panel's STEPS / the SEQ page's FUNC
// LENGTH. 1 step per detent; the first turn gives the track its own length (from the scene's). The caller's pattern undo covers it.
inline bool IsTrackLenSlot(int k) { return k == kMoreSlot0 + kMoreTrackLen; }
// LEN of the whole scene (sem 2026-12-11, «довжина загальна»): the header's LEN. Like the header field it is applied once the knob
// rests (LaunchkeyDaw::ApplySceneLen -> SetPatternLength: growing repeats the steps, one undo step), so the turn only moves a wish.
inline bool IsSceneLenSlot(int k) { return k == kMoreSlot0 + kMoreSceneLen; }
// The SAMPLES page (approved mockup launchkey_samples_pages, sem 2026-12-11): the browser's FILES, TYPE, SOURCE (asks to the open
// SAMPLES window, LaunchkeyBrowse.h) and the sample's MODE, ROOT, START, LENGTH, DIRECTION (like the SAMPLE tab's cells).
inline bool IsBrowseSlot(int k) { return IsMoreSlot(k) && k - kMoreSlot0 >= kMoreBrFiles && k - kMoreSlot0 <= kMoreBrSource; }
inline bool IsSampleSlot(int k) { return IsMoreSlot(k) && k - kMoreSlot0 >= kMoreSmpMode && k - kMoreSlot0 <= kMoreSmpDir; }
static_assert(lklayout::kBrowseSlot0 == kMoreSlot0 + kMoreBrFiles && lklayout::kSampleSlot0 == kMoreSlot0 + kMoreSmpMode && kMoreArpRotate + 1 == lkscreens::kMoreSlots,
              "the SAMPLES knobs are where the layout file puts them");
// The sample a track plays: -3 a drum (its SAMPLE card, Track::edit), -2 none (a synth that is not on the SAMPLE engine), else the
// sample target (AppState::GetSampleTarget).
inline int SampleTgtOf(AppState& app, int track) {
    track = std::clamp(track, 0, kNumTracks - 1);
    if (track < kNumDrumTracks) return -3;
    if (track == kSamplerTrackIndex) return AppState::kTargetSampler;
    if (app.EditedPatch(IsChordTrackIndex(track), track - kNumDrumTracks).engineType != SynthEngineType::Sample) return -2;
    return AppState::SampleTargetOfTrack(track);
}
struct SceneLenWish { int scene = -1, len = 16; bool pending = false; };
inline SceneLenWish& SceneLenWant() { static SceneLenWish w; return w; }
inline int& EuclidStepsWant() { static int s = 16; return s; }
inline bool IsLfoXSlot(int k) { return k >= kLfoXSlot0 && k < kLfoXSlot0 + kLfoXKnobs; }
inline bool IsSongSlot(int k) { return k >= kSongSlot0 && k < kSongSlot0 + kSongKnobs; }
inline bool IsExtraSlot(int k) { return IsLfoXSlot(k) || IsSongSlot(k); }
// A list knob (one entry per few detents, like the ARP lists): SHAPE, TARGET, KEY, SCALE.
inline bool IsListSlot(int k) {
    return k == kLfoXSlot0 || k == kLfoXSlot0 + 1 || k == kSongSlot0 + 2 || k == kSongSlot0 + 3 || k == kMoreSlot0 + kMoreDlyTime || k == kMoreSlot0 + kMoreUnison ||
           IsEuclidSlot(k) || k == kMoreSlot0 + kMoreEngine || k == kMoreSlot0 + kMoreOscWave || k == kMoreSlot0 + kMoreOsc2Wave ||
           k == kMoreSlot0 + kMoreBrType || k == kMoreSlot0 + kMoreBrSource || k == kMoreSlot0 + kMoreSmpMode || k == kMoreSlot0 + kMoreSmpDir;
}
constexpr int kArpCc = 0x49;   // the Arp button: the reference's feature control (needs FeatureControls() on); unchecked on a Mini
inline std::string Db(float db) { char b[16]; std::snprintf(b, sizeof b, "%+.1f dB", db); return b; }
enum class KnobOwner { Drum, Synth, Chord, Sampler };
inline KnobOwner OwnerOf(int track) {
    if (track < kNumDrumTracks) return KnobOwner::Drum;
    if (IsChordTrackIndex(track)) return KnobOwner::Chord;   // CHORD and CHORD 2 (EditedPatch(true, track - 6) picks the lane)
    if (track == kSamplerTrackIndex) return KnobOwner::Sampler;
    return KnobOwner::Synth;
}
// The instrument block's tab that shows knob slot `k` (SoundBlock.h: kSoundTabNames): the DAW follows the Launchkey (the person's map,
// 2026-12-07; the tabs of the approved design sound_logic_4knobs/v2, 2026-12-22). "OUTPUT" = LEVEL / PAN, always in view: the block comes
// up, its tab stays. "LAYERS" = UNISON and NOISE, which stand on another tab on the SAMPLE engine. "" = not in the instrument block.
inline const char* PanelTabFor(KnobOwner o, int k) {
    if (IsSongSlot(k) || IsProjectSlot(k) || IsEuclidSlot(k) || IsTrackLenSlot(k) || IsSceneLenSlot(k)) return "";   // the header's BPM / SWING / KEY, the master, EUCLID: no instrument tab
    if (IsBrowseSlot(k)) return "";   // the SAMPLES window is open
    if (IsSampleSlot(k)) return "OSC / LFO";
    if (IsMoreSlot(k)) {
        const int m = k - kMoreSlot0;
        return m == kMoreFltDecay || m == kMoreFmRange ? "VOICE" : m == kMoreNoise || m == kMoreUnison ? "LAYERS" : "OSC / LFO";
    }
    if (k == 2 || k == 3) return "OUTPUT";
    if (k >= 8 && k < kEqSlot0) return "FX";
    if (IsEqSlot(k)) return "EQ";
    if (IsLfoSlot(k) || k == kLfoXSlot0 || k == kLfoXSlot0 + 1) return "OSC / LFO";
    if (IsLfoXSlot(k)) return k == kLfoXSlot0 + (o == KnobOwner::Sampler ? 5 : 2) ? "VOICE" : "ENV";   // FLT ENV = ENV AMT beside CUTOFF (sem, 2026-12-09)
    if (o == KnobOwner::Drum && k == 1) return "ENV";   // DECAY
    if (k < 2) return "VOICE";
    if (o == KnobOwner::Drum || o == KnobOwner::Sampler)   // START, LENGTH, ATTACK, KEY
        return k == 6 ? "ENV" : k == 7 && o == KnobOwner::Drum ? "VOICE" : "OSC / LFO";
    return "ENV";
}

// Synth / chord ranges are the ones of the sound panel (SynthParams.cpp): CUTOFF 100..18000 Hz, RESO 0..0.99, ATTACK 1 ms..2 s,
// DECAY / RELEASE 10 ms..2 s; the sampler's CUTOFF is 20 Hz..OPEN. Drums and the sampler: knobs 5-8 = the SAMPLE card's START 0..95 %,
// LENGTH 2..100 %, ATTACK (drums 0..200 ms, the sampler 0..2 s), KEY -12..+12 semitones.
inline Knob ReadArp(const ChordPlay& cp, int i) {
    static const char* kNames[kArpAll] = {"MODE", "RATE", "GATE", "OCTAVES", "ORDER", "SMOOTH", "STEPS", "ROTATE"};
    Knob r;
    r.name = kNames[std::clamp(i, 0, kArpAll - 1)];
    r.active = true;
    char b[16];
    switch (i) {
        case 0: r.norm = cp.mode / static_cast<float>(kNumChordPlayModes - 1); r.text = ChordPlayModeName(cp.mode); break;
        case 1: r.norm = ChordPlayRateRank(cp.rate) / static_cast<float>(kNumChordPlayRates - 1); r.text = ChordPlayRateName(cp.rate); break;   // musical order (triplets between)
        case 2: r.norm = (cp.gate - 10) / 90.0f; std::snprintf(b, sizeof b, "%d%%", cp.gate); r.text = b; break;
        case 3: r.norm = (cp.octaves - 1) / 2.0f; std::snprintf(b, sizeof b, "%d OCT", cp.octaves); r.text = b; break;
        case 4: r.norm = cp.order / static_cast<float>(kNumChordPlayOrders - 1); r.text = ChordPlayOrderName(cp.order); break;
        case 6:   // STEPS (format 25): OFF or the length of the pattern of notes and rests
            r.norm = cp.stepLen < 2 ? 0.0f : (cp.stepLen - 1) / 15.0f;
            if (cp.stepLen < 2) r.text = "OFF"; else { std::snprintf(b, sizeof b, "%d", cp.stepLen); r.text = b; }
            break;
        case 7: {   // ROTATE (format 26): hits the figure is moved around its loop
            const int loop = cp.stepLen >= 2 ? cp.stepLen : 16;
            r.norm = (cp.rotate % loop) / static_cast<float>(loop - 1);
            std::snprintf(b, sizeof b, "%d", cp.rotate % loop); r.text = b;
            break;
        }
        default: r.norm = cp.smooth ? 1.0f : 0.0f; r.text = cp.smooth ? "ON" : "OFF"; break;
    }
    return r;
}
// The ARP picture (the mockup's): how the chord's notes go in time (steps up / down; STACK one column, STRUM rolled), or for RATE the
// hits of a bar.
inline void DrawArp(Bitmap& bm, const ChordPlay& cp, int i) {
    const int bottom = kPicBottom - 4;
    if (i == 6 || i == 7) {   // STEPS: one cell per step, tall = a note, a flat line = a rest (OFF: 8 notes); ROTATE: as it plays, turned
        const int n = cp.stepLen >= 2 ? cp.stepLen : 8;
        const int rot = i == 7 ? cp.rotate : 0;
        const float w = 120.0f / n;
        for (int s = 0; s < n; ++s) {
            const int x0 = 4 + static_cast<int>(s * w), x1 = 4 + static_cast<int>((s + 1) * w) - 2;
            const bool first = i == 7 && s == rot % n;   // ROTATE: where the written figure now starts is a little taller
            if (cp.StepPlays(s - rot)) bm.Fill(x0, first ? 18 : 24, std::max(x0, x1), bottom); else bm.Fill(x0, bottom - 1, std::max(x0, x1), bottom);
        }
        return;
    }
    if (i == 1) {   // RATE: the hits of one bar, every beat taller
        const int hits = std::clamp(static_cast<int>(std::lround(4.0 / ChordPlayRateBeats(cp.rate))), 1, 32), per = std::max(1, hits / 4);
        const float w = 120.0f / hits;
        for (int h = 0; h < hits; ++h) { const int x = 4 + static_cast<int>(h * w); bm.Fill(x, h % per == 0 ? 26 : 34, x + std::max(1, static_cast<int>(w * 0.4f)), bottom); }
        return;
    }
    const int levels = std::min(6, 3 * std::max<int>(1, cp.octaves));
    const int step = std::max(3, (bottom - 16) / levels);
    auto block = [&](int x, int lv, int w) { const int y = bottom - lv * step; bm.Fill(x, y - 2, x + std::max(1, w), y); };
    const ChordPlayMode mode = static_cast<ChordPlayMode>(std::min<int>(cp.mode, kNumChordPlayModes - 1));
    const int gw = std::max(1, 9 * cp.gate / 100);
    if (mode == ChordPlayMode::Stack || mode == ChordPlayMode::Rhythm) {   // the chord together: one column (RHYTHM: struck again)
        const int hits = mode == ChordPlayMode::Stack ? 1 : 8;
        for (int h = 0; h < hits; ++h) for (int lv = 0; lv < levels; ++lv) block(4 + h * 15, lv, mode == ChordPlayMode::Stack ? 110 * cp.gate / 100 : gw);
        return;
    }
    if (mode == ChordPlayMode::Strum) {   // rolled in: each note starts a little later and holds
        for (int lv = 0; lv < levels; ++lv) { const int o = cp.order == 1 ? levels - 1 - lv : lv; block(4 + o * 6, lv, 100 * cp.gate / 100 - o * 6); }
        return;
    }
    for (int h = 0; h < 12; ++h) {   // ARP: one note after another, in ORDER
        int lv;
        const int cyc = std::max(1, 2 * levels - 2);
        switch (cp.order) {
            case 1: lv = levels - 1 - h % levels; break;
            case 2: { const int c = h % cyc; lv = c < levels ? c : cyc - c; break; }
            case 3: lv = static_cast<int>((h * 7 + 3) % levels); break;
            case 4: lv = (h & 1) ? (levels > 1 ? (h / 2) % (levels - 1) + 1 : 0) : 0; break;   // PEDAL: the lowest note between the others
            default: lv = h % levels; break;
        }
        block(4 + h * 10, lv, gw);
    }
}
// The LFO page's 6 more knobs and the SONG page (ranges of the sound panel and the header: GLIDE 0..1 s, DETUNE 0..40 cents, the
// sampler's DECAY 5 ms..4 s and RELEASE 5 ms..END; BPM 20..300, SWING 0..75 %).
inline Knob ReadExtra(AppState& app, int track, int k) {
    Knob r;
    Pattern& pat = app.CurrentPattern();
    char b[24];
    if (IsSongSlot(k)) {
        static const char* kNames[kSongKnobs] = {"BPM", "SWING", "KEY", "SCALE"};
        const int i = k - kSongSlot0;
        r.name = kNames[i];
        r.active = true;
        switch (i) {
            case 0: r.norm = (pat.bpm - 20.0f) / 280.0f; std::snprintf(b, sizeof b, "%.0f", pat.bpm); r.text = b; break;
            case 1: r.norm = pat.swing / 0.75f; r.text = Pct(pat.swing); break;
            case 2: { const int key = std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1); r.norm = key / 11.0f; r.text = kKeyNames[key]; break; }
            default: {
                const int sc = std::clamp(app.project.randomizerScale, 0, kNumScales - 1);
                std::string n = kScaleNames[sc];
                if (const size_t par = n.find(" ("); par != std::string::npos) n.resize(par);
                r.norm = sc / static_cast<float>(kNumScales - 1); r.text = n; break;
            }
        }
        return r;
    }
    const int i = std::clamp(k - kLfoXSlot0, 0, kLfoXKnobs - 1);
    const KnobOwner o = OwnerOf(std::clamp(track, 0, kNumTracks - 1));
    if (o == KnobOwner::Drum) { static const char* kD[kLfoXKnobs] = {"SHAPE", "TARGET", "FLT ENV", "GLIDE", "DETUNE", "SUB"}; r.name = kD[i]; return r; }   // drums: no LFO
    if (o == KnobOwner::Sampler) {
        static const char* kNames[kLfoXKnobs] = {"SHAPE", "TARGET", "DECAY", "SUSTAIN", "RELEASE", "FLT ENV"};   // FLT ENV: sem 2026-12-09
        const SamplerPatch& sp = pat.samplerPatch;
        r.name = kNames[i];
        r.active = true;
        switch (i) {
            case 0: r.norm = sp.lfoShape / 3.0f; r.text = SamplerLfoShapeName(sp.lfoShape); break;
            case 1: r.norm = sp.lfoTarget / 3.0f; r.text = SamplerLfoTargetName(sp.lfoTarget); break;
            case 2: r.norm = SqrtNorm(sp.envDecay, 4.0f); r.text = Ms(sp.envDecay); break;
            case 3: r.norm = sp.sustain; r.text = Pct(sp.sustain); break;
            case 4: r.norm = SqrtNorm(sp.release, kSamplerReleaseEnd); r.text = sp.release >= kSamplerReleaseEnd ? std::string("END") : Ms(sp.release); break;
            default: r.norm = sp.filterEnv; r.text = Pct(sp.filterEnv); break;
        }
        return r;
    }
    static const char* kNames[kLfoXKnobs] = {"SHAPE", "TARGET", "FLT ENV", "GLIDE", "DETUNE", "SUB"};
    const SynthPatch& p = app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks);
    r.name = kNames[i];
    r.active = true;
    switch (i) {
        case 0: r.norm = static_cast<int>(p.lfoShape) / 3.0f; r.text = Upper(WaveformName(p.lfoShape)); break;
        case 1: r.norm = static_cast<int>(p.lfoTarget) / static_cast<float>(kNumLfoTargets - 1); r.text = LfoTargetName(p.lfoTarget); break;
        case 2: r.norm = p.envAmount; r.text = Pct(p.envAmount); break;
        case 3: r.norm = std::clamp(p.glideTime, 0.0f, 1.0f); r.text = Ms(p.glideTime); break;
        case 4: r.norm = p.unisonDetune; std::snprintf(b, sizeof b, "%d ct", static_cast<int>(p.unisonDetune * 40.0f + 0.5f)); r.text = b; break;
        default: r.norm = p.subLevel; r.text = Pct(p.subLevel); break;
    }
    return r;
}
// Turns an LFO / SONG knob: a list knob (IsListSlot) one entry per call in delta's direction, BPM one per detent, the rest 1 % per
// detent. The caller holds the scene lock and pushes the undo step.
inline bool TurnExtra(AppState& app, int track, int k, int delta) {
    const Knob cur = ReadExtra(app, track, k);
    if (!cur.active || delta == 0) return false;
    const float n = std::clamp(cur.norm + delta * 0.01f, 0.0f, 1.0f);
    const int dir = delta > 0 ? 1 : -1;
    auto wrap = [](int v, int count) { return ((v % count) + count) % count; };
    Pattern& pat = app.CurrentPattern();
    if (IsSongSlot(k)) {
        switch (k - kSongSlot0) {
            case 0: {   // like the header's BPM field: a tempo set by hand is heard (live decks KEEP / RAMP end)
                pat.bpm = std::clamp(std::round(pat.bpm) + static_cast<float>(delta), 20.0f, 300.0f);
                if (app.sequencer.TempoKept() && app.EditIsPlaying()) app.sequencer.EndTempoKeep();
                return true;
            }
            case 1: pat.swing = std::clamp(std::round(n * 75.0f) / 100.0f, 0.0f, 0.75f); return true;
            case 2: app.project.randomizerKeyRoot = wrap(app.project.randomizerKeyRoot + dir, kNumKeys); return true;
            default: app.project.randomizerScale = wrap(app.project.randomizerScale + dir, kNumScales); return true;
        }
    }
    const int i = k - kLfoXSlot0;
    const KnobOwner o = OwnerOf(track);
    if (o == KnobOwner::Sampler) {
        SamplerPatch sp = pat.samplerPatch;
        switch (i) {
            case 0: sp.lfoShape = static_cast<uint8_t>(wrap(sp.lfoShape + dir, kNumSamplerLfoShapes)); break;
            case 1: sp.lfoTarget = static_cast<uint8_t>(wrap(sp.lfoTarget + dir, kNumSamplerLfoTargets)); break;
            case 2: sp.envDecay = std::clamp(SqrtFrom(n, 4.0f), 0.005f, 4.0f); break;
            case 3: sp.sustain = n; break;
            case 5: sp.filterEnv = n; break;
            default: sp.release = n >= 0.999f ? kSamplerReleaseEnd : std::clamp(SqrtFrom(n, kSamplerReleaseEnd), 0.005f, kSamplerReleaseEnd * 0.98f); break;
        }
        app.PutSampleTarget(-1, sp);
        return true;
    }
    const bool chord = o == KnobOwner::Chord;
    SynthPatch& p = app.EditedPatch(chord, track - kNumDrumTracks);
    switch (i) {
        case 0: p.lfoShape = static_cast<Waveform>(wrap(static_cast<int>(p.lfoShape) + dir, 4)); break;
        case 1: p.lfoTarget = static_cast<LfoTarget>(wrap(static_cast<int>(p.lfoTarget) + dir, kNumLfoTargets)); break;
        case 2: p.envAmount = n; break;
        case 3: p.glideTime = n; break;
        case 4: p.unisonDetune = n; break;
        default: p.subLevel = n; break;
    }
    app.PushEditedPatchToEngine(chord, track - kNumDrumTracks);
    return true;
}
// The MORE jobs (kMoreSlot0..): read.
inline Knob ReadMore(AppState& app, int track, int k) {
    static const char* kNames[kMoreKnobs] = {"MASTER VOL", "MASTER DRV", "LIVE FILTER", "DELAY TIME", "DELAY FDBK", "DELAY TONE",
                                             "DELAY LEVEL", "REVERB SIZE", "REVERB DAMP", "REVERB PRE", "REVERB LVL", "FLT DECAY",
                                             "NOISE", "UNISON", "WT POS", "FM RANGE", "EUC HITS", "EUC STEPS", "EUC ROTATE",
                                             "ENGINE", "OSC WAVE", "OSC2 WAVE", "OSC2 LEVEL", "STEPS", "LEN",
                                             "FILES", "TYPE", "SOURCE", "MODE", "ROOT", "START", "LENGTH", "DIRECTION"};
    const int i = std::clamp(k - kMoreSlot0, 0, kMoreKnobs - 1);
    Knob r;
    r.name = kNames[i];
    r.active = true;
    const FxSettings& fx = app.project.fx;
    char b[24];
    switch (i) {
        case kMoreVolume: r.norm = app.project.masterVolume / 1.2f; r.text = Pct(app.project.masterVolume); return r;
        case kMoreDrive: r.norm = fx.distortionDrive; r.text = Pct(fx.distortionDrive); return r;
        case kMoreFilter: {   // one knob for both: the left half closes the LPF, the right half opens the HPF, the middle = off
            const Mixer& mx = app.engine.GetMixer();
            r.norm = std::clamp(0.5f + 0.5f * mx.masterHpfAmount - 0.5f * mx.masterLpfAmount, 0.0f, 1.0f);
            if (mx.masterLpfAmount > 0.0f) r.text = "LP " + Pct(mx.masterLpfAmount);
            else if (mx.masterHpfAmount > 0.0f) r.text = "HP " + Pct(mx.masterHpfAmount);
            else r.text = "OFF";
            return r;
        }
        case kMoreDlyTime: {
            const int d = std::clamp(fx.delayDivisionIndex, 0, kNumDelayDivisions - 1);
            r.norm = d / static_cast<float>(kNumDelayDivisions - 1); r.text = kDelayDivisions[d].label; return r;
        }
        case kMoreDlyFdbk: r.norm = fx.delayFeedback / 0.9f; r.text = Pct(fx.delayFeedback); return r;
        case kMoreDlyTone: r.norm = fx.delayTone; r.text = Pct(fx.delayTone); return r;
        case kMoreDlyLevel: r.norm = fx.delayLevel; r.text = Pct(fx.delayLevel); return r;
        case kMoreRevSize: r.norm = fx.reverbSize / 0.97f; r.text = Pct(fx.reverbSize); return r;
        case kMoreRevDamp: r.norm = fx.reverbDamp; r.text = Pct(fx.reverbDamp); return r;
        case kMoreRevPre: r.norm = fx.reverbPreMs / 120.0f; std::snprintf(b, sizeof b, "%d ms", static_cast<int>(fx.reverbPreMs + 0.5f)); r.text = b; return r;
        case kMoreRevLevel: r.norm = fx.reverbLevel; r.text = Pct(fx.reverbLevel); return r;
        case kMoreEucHits: case kMoreEucSteps: case kMoreEucRotate: {   // the selected track's EUCLID (not the chord's: only ROTATE)
            const Track& t = app.StepTrack(app.CurrentPattern(), std::clamp(track, 0, kNumTracks - 1));
            const bool chord = t.type == TrackType::Chord;
            const int steps = t.euclidOn ? std::max<int>(1, t.euclidSteps) : EuclidStepsWant();
            if (i == kMoreEucHits) { r.active = !chord; r.norm = t.euclidOn ? t.euclidHits / static_cast<float>(steps) : 0.0f;
                                     r.text = t.euclidOn ? std::to_string(t.euclidHits) + "/" + std::to_string(steps) : std::string("OFF"); }
            else if (i == kMoreEucSteps) { r.active = !chord; r.norm = (steps - 1) / 31.0f; r.text = std::to_string(steps); }
            else if (t.euclidOn) { r.norm = steps > 1 ? 0.5f + 0.5f * t.euclidRotate / static_cast<float>(steps - 1) : 0.5f;
                                   r.text = (t.euclidRotate > 0 ? "+" : "") + std::to_string(t.euclidRotate); }
            else { r.norm = 0.5f; r.text = "< >"; }   // EUCLID off: each turn slides the whole track one step round
            return r;
        }
        case kMoreTrackLen: {   // the selected track's loop in steps (own or the scene's)
            const Pattern& pat = app.CurrentPattern();
            const Track& t = app.StepTrack(pat, std::clamp(track, 0, kNumTracks - 1));
            const int len = std::clamp(TrackLoopSteps(t, pat), 1, kMaxSteps);
            r.norm = (len - 1) / static_cast<float>(kMaxSteps - 1);
            r.text = (t.useOwnLength ? std::string() : std::string("SCENE ")) + std::to_string(len);
            return r;
        }
        case kMoreSceneLen: {   // the scene's LEN (the wish while the knob turns)
            const SceneLenWish& w = SceneLenWant();
            const int len = std::clamp(w.pending && w.scene == app.project.currentPattern ? w.len : app.CurrentPattern().masterLength, 1, kMaxSteps);
            r.norm = (len - 1) / static_cast<float>(kMaxSteps - 1);
            r.text = std::to_string(len);
            return r;
        }
        case kMoreBrFiles: case kMoreBrType: case kMoreBrSource: {   // the open SAMPLES window
            const lkbrowse::Bridge& lb = lkbrowse::G();
            r.active = lb.open; r.norm = 0.5f;
            if (i == kMoreBrFiles) r.text = lb.selRow >= 0 && lb.selRow < static_cast<int>(lb.rows.size()) ? lb.rows[static_cast<size_t>(lb.selRow)] : std::string("-");
            else r.text = lb.where.empty() ? std::string("-") : lb.where;
            r.text = Upper(r.text);
            return r;
        }
        case kMoreSmpMode: case kMoreSmpRoot: case kMoreSmpStart: case kMoreSmpLength: case kMoreSmpDir: {   // the track's sample
            const int tgt = SampleTgtOf(app, track);
            if (tgt == -2) { r.active = false; return r; }
            if (tgt == -3) {   // a drum: its SAMPLE card (no MODE / ROOT)
                const SampleEdit& e = app.CurrentPattern().tracks[static_cast<size_t>(std::clamp(track, 0, kNumDrumTracks - 1))].edit;
                if (i == kMoreSmpMode || i == kMoreSmpRoot) { r.active = false; return r; }
                if (i == kMoreSmpStart) { r.norm = e.start / 0.95f; r.text = Pct(e.start); }
                else if (i == kMoreSmpLength) { r.norm = (e.length - 0.02f) / 0.98f; r.text = Pct(e.length); }
                else { r.norm = e.reverse ? 1.0f : 0.0f; r.text = e.reverse ? "REV" : "FWD"; }
                return r;
            }
            const SamplerPatch sp = app.GetSampleTarget(tgt);
            static const char* kModes[3] = {"ONE-SHOT", "SLICES", "LOOP"};
            switch (i) {
                case kMoreSmpMode: r.norm = std::clamp<int>(sp.mode, 0, 2) / 2.0f; r.text = kModes[std::clamp<int>(sp.mode, 0, 2)]; break;
                case kMoreSmpRoot: r.active = sp.mode != 2; r.norm = (sp.root - 24) / 72.0f; r.text = std::string(kKeyNames[((sp.root % 12) + 12) % 12]) + std::to_string(sp.root / 12 - 1); break;
                case kMoreSmpStart: r.norm = sp.start / 0.95f; r.text = Pct(sp.start); break;
                case kMoreSmpLength: r.norm = (sp.decay - 0.02f) / 0.98f; r.text = Pct(sp.decay); break;
                default: r.norm = sp.reverse ? 1.0f : 0.0f; r.text = sp.reverse ? "REV" : "FWD"; break;
            }
            return r;
        }
        default: break;
    }
    // the instrument's: a synth / the chord (the sampler only FLT DECAY; the drums none)
    const KnobOwner o = OwnerOf(std::clamp(track, 0, kNumTracks - 1));
    if (o == KnobOwner::Drum) { r.active = false; return r; }
    if (o == KnobOwner::Sampler) {
        r.active = i == kMoreFltDecay;
        if (r.active) { const float d = app.CurrentPattern().samplerPatch.filterDecay; r.norm = SqrtNorm(d, 2.0f); r.text = Ms(d); }
        return r;
    }
    const SynthPatch& p = app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks);
    switch (i) {
        case kMoreFltDecay: r.active = p.engineType != SynthEngineType::FM; r.norm = SqrtNorm(p.filterDecay, 2.0f); r.text = Ms(p.filterDecay); break;
        case kMoreEngine: r.norm = static_cast<int>(p.engineType) / static_cast<float>(kNumSynthEngineTypes - 1); r.text = EngineShort(p.engineType); break;
        case kMoreOscWave:   // the oscillator: SUBSTR its wave, WT the wavetable bank (FM / SAMPLE have none here)
            if (p.engineType == SynthEngineType::Wavetable) {
                const int bk = std::clamp(p.wavetableBank, 0, kNumWavetableBanks - 1);
                r.norm = bk / static_cast<float>(kNumWavetableBanks - 1); r.text = Upper(kWavetableBankNames[bk]);
            } else { r.active = p.engineType == SynthEngineType::Subtractive; r.norm = static_cast<int>(p.waveform) / 3.0f; r.text = Upper(WaveformName(p.waveform)); }
            break;
        case kMoreOsc2Wave: r.active = p.engineType == SynthEngineType::Subtractive; r.norm = static_cast<int>(p.osc2Wave) / 3.0f; r.text = Upper(WaveformName(p.osc2Wave)); break;
        case kMoreOsc2Level: r.active = p.engineType == SynthEngineType::Subtractive; r.norm = p.osc2Level; r.text = p.osc2Level <= 0.0f ? std::string("OFF") : Pct(p.osc2Level); break;
        case kMoreNoise: r.norm = p.noiseLevel; r.text = Pct(p.noiseLevel); break;
        case kMoreUnison: r.norm = (p.unisonVoices - 1) / static_cast<float>(kMaxUnisonVoices - 1); std::snprintf(b, sizeof b, "%dx", p.unisonVoices); r.text = b; break;
        case kMoreWtPos: r.active = p.engineType == SynthEngineType::Wavetable; r.norm = p.wtPosition; r.text = Pct(p.wtPosition); break;
        default: r.active = p.engineType == SynthEngineType::FM; r.norm = LogNorm(p.fmIndexScale, 0.25f, 8.0f); std::snprintf(b, sizeof b, "%.2f", p.fmIndexScale); r.text = b; break;
    }
    return r;
}
// Turns a MORE job: DELAY TIME / UNISON one entry per call (IsListSlot), the rest 1 % per detent. The caller holds the scene lock;
// a master / MASTER FX job pushes its own sound undo step here (the caller's pattern step does not hold the FX), the instrument's
// ones are covered by the caller's.
inline bool TurnMore(AppState& app, int track, int k, int delta) {
    const Knob cur = ReadMore(app, track, k);
    if (!cur.active || delta == 0) return false;
    const int i = k - kMoreSlot0, dir = delta > 0 ? 1 : -1;
    const float n = std::clamp(cur.norm + delta * 0.01f, 0.0f, 1.0f);
    if (i == kMoreFilter) {   // a live gesture like the pitch strip: no undo
        const float v = n - 0.5f, a = std::fabs(v) < 0.015f ? 0.0f : std::min(1.0f, std::fabs(v) * 2.0f);
        app.SetMasterLpfAmount(v < 0 ? a : 0.0f);
        app.SetMasterHpfAmount(v > 0 ? a : 0.0f);
        return true;
    }
    if (i == kMoreVolume) { desktop::SetMasterVolume(app, n * 1.2f); return true; }
    if (IsBrowseSlot(k)) {   // asks to the SAMPLES window: FILES one file per detent, TYPE / SOURCE one entry per call (IsListSlot)
        lkbrowse::Bridge& lb = lkbrowse::G();
        if (i == kMoreBrFiles) lb.move += delta; else if (i == kMoreBrType) lb.type += dir; else lb.source += dir;
        return true;
    }
    if (IsSampleSlot(k)) {   // like the SAMPLE tab's MODE / ROOT and the SAMPLE card's START / LENGTH / REV (the caller pushed the undo step)
        const int tgt = SampleTgtOf(app, track);
        if (tgt == -3) {
            SampleEdit& e = app.CurrentPattern().tracks[static_cast<size_t>(std::clamp(track, 0, kNumDrumTracks - 1))].edit;
            if (i == kMoreSmpStart) e.start = std::clamp(n * 0.95f, 0.0f, 0.95f);
            else if (i == kMoreSmpLength) e.length = std::clamp(0.02f + n * 0.98f, 0.02f, 1.0f);
            else if (i == kMoreSmpDir) e.reverse = !e.reverse;
            return true;
        }
        SamplerPatch sp = app.GetSampleTarget(tgt);
        switch (i) {
            case kMoreSmpMode:
                sp.mode = static_cast<uint8_t>(((sp.mode + dir) % 3 + 3) % 3);
                if (sp.mode == 2 && sp.fitBars < 0) sp.fitBars = 0;   // a loop is fitted to the tempo from the start (AUTO bars), like the panel
                break;
            case kMoreSmpRoot: sp.root = static_cast<int8_t>(std::clamp(sp.root + delta, 24, 96)); break;
            case kMoreSmpStart: sp.start = std::clamp(n * 0.95f, 0.0f, 0.95f); break;
            case kMoreSmpLength: sp.decay = std::clamp(0.02f + n * 0.98f, 0.02f, 1.0f); break;
            default: sp.reverse = !sp.reverse; break;
        }
        app.PutSampleTarget(tgt, sp);
        return true;
    }
    if (IsSceneLenSlot(k)) {   // 1 step per detent; applied once the knob rests (LaunchkeyDaw::ApplySceneLen)
        SceneLenWish& w = SceneLenWant();
        const int cur = w.pending && w.scene == app.project.currentPattern ? w.len : app.CurrentPattern().masterLength;
        w.scene = app.project.currentPattern; w.len = std::clamp(cur + delta, 1, kMaxSteps); w.pending = true;
        return true;
    }
    if (IsTrackLenSlot(k)) {   // 1 step per detent, like the SEQ page's FUNC LENGTH
        Pattern& pat = app.CurrentPattern();
        Track& t = app.StepTrack(pat, std::clamp(track, 0, kNumTracks - 1));
        if (!t.useOwnLength) { t.length = std::clamp(TrackLoopSteps(t, pat), 1, kMaxSteps); t.useOwnLength = true; }
        t.length = std::clamp(t.length + delta, 1, kMaxSteps);
        return true;
    }
    if (IsEuclidSlot(k)) {   // one step per call (IsListSlot); AppState pushes the undo steps (a run of turns = one)
        const int ti = std::clamp(track, 0, kNumTracks - 1);
        const Track& t = app.StepTrack(app.CurrentPattern(), ti);
        const int steps = t.euclidOn ? std::max<int>(1, t.euclidSteps) : EuclidStepsWant();
        const int hits = t.euclidOn ? t.euclidHits : 0, rot = t.euclidOn ? t.euclidRotate : 0;
        if (i == kMoreEucHits) {
            const int h = std::clamp(hits + dir, 0, steps);
            if (h == 0) app.EuclidMelodyOff(ti); else if (h != hits) app.EuclidMelodyOn(ti, h, steps, rot);
        } else if (i == kMoreEucSteps) {
            const int s = std::clamp(steps + dir, 1, 32);
            if (t.euclidOn) app.EuclidMelodyOn(ti, std::min(hits, s), s, std::clamp(rot, -(s - 1), s - 1)); else EuclidStepsWant() = s;
        } else if (t.euclidOn) app.EuclidMelodyOn(ti, hits, steps, std::clamp(rot + dir, -(steps - 1), steps - 1));
        else app.RotateTrack(ti, dir);
        return true;
    }
    if (IsProjectSlot(k)) {
        app.PushSoundUndo();
        FxSettings& fx = app.project.fx;
        switch (i) {
            case kMoreDrive: fx.distortionDrive = n; break;
            case kMoreDlyTime: fx.delayDivisionIndex = std::clamp(fx.delayDivisionIndex + dir, 0, kNumDelayDivisions - 1); break;
            case kMoreDlyFdbk: fx.delayFeedback = n * 0.9f; break;
            case kMoreDlyTone: fx.delayTone = n; break;
            case kMoreDlyLevel: fx.delayLevel = n; break;
            case kMoreRevSize: fx.reverbSize = n * 0.97f; break;
            case kMoreRevDamp: fx.reverbDamp = n; break;
            case kMoreRevPre: fx.reverbPreMs = std::round(n * 120.0f); break;
            default: fx.reverbLevel = n; break;
        }
        app.engine.GetMixer().fx = fx;   // like the FX tab: the audio thread's copy
        return true;
    }
    const KnobOwner o = OwnerOf(track);
    if (o == KnobOwner::Sampler) {
        SamplerPatch sp = app.CurrentPattern().samplerPatch;
        sp.filterDecay = std::clamp(SqrtFrom(n, 2.0f), 0.01f, 2.0f);
        app.PutSampleTarget(-1, sp);
        return true;
    }
    const bool chord = o == KnobOwner::Chord;
    SynthPatch& p = app.EditedPatch(chord, track - kNumDrumTracks);
    switch (i) {
        case kMoreFltDecay: p.filterDecay = std::clamp(SqrtFrom(n, 2.0f), 0.01f, 2.0f); break;
        case kMoreEngine: AdjustPatchParam(p, 0, dir); break;   // the sound panel's ENGINE row (to SAMPLE: an open filter, like the panel)
        case kMoreOscWave:
            if (p.engineType == SynthEngineType::Wavetable) p.wavetableBank = std::clamp(p.wavetableBank + dir, 0, kNumWavetableBanks - 1);
            else p.waveform = static_cast<Waveform>(std::clamp(static_cast<int>(p.waveform) + dir, 0, 3));
            break;
        case kMoreOsc2Wave: p.osc2Wave = static_cast<Waveform>(std::clamp(static_cast<int>(p.osc2Wave) + dir, 0, 3)); break;
        case kMoreOsc2Level: p.osc2Level = n; break;
        case kMoreNoise: p.noiseLevel = n; break;
        case kMoreUnison: p.unisonVoices = std::clamp(p.unisonVoices + dir, 1, kMaxUnisonVoices); break;
        case kMoreWtPos: p.wtPosition = n; break;
        default: p.fmIndexScale = std::clamp(LogFrom(n, 0.25f, 8.0f), 0.25f, 8.0f); break;
    }
    app.PushEditedPatchToEngine(chord, track - kNumDrumTracks);
    return true;
}
inline Knob ReadKnob(AppState& app, int track, int k) {
    if (IsMoreSlot(k)) return ReadMore(app, track, k);
    if (IsArpSlot(k)) return ReadArp(ChordPlayOf(app.CurrentPattern(), app.chordLane), ArpIndex(k));
    if (IsExtraSlot(k)) return ReadExtra(app, track, k);
    Knob r;
    // k = the knob's slot: 0-7 the first knob page, 8-15 the second (the person's map of 2026-12-07)
    static const char* kNames[kKnobSlots] = {"FILTER", "RESO", "LEVEL", "PAN", "ATTACK", "DECAY", "SUSTAIN", "RELEASE",
                                             "REVERB", "DELAY", "WIDTH", "SPREAD", "DRIVE", "CHORUS", "PAN RATE", "PAN DEPTH",
                                             "LOW CUT", "LOW GAIN", "LOW FREQ", "MID GAIN", "MID FREQ", "Q", "HIGH GAIN", "HIGH FREQ",
                                             "LFO RATE", "LFO DEPTH"};
    k = std::clamp(k, 0, kKnobSlots - 1);
    r.name = kNames[k];
    Pattern& pat = app.CurrentPattern();
    const Track& tr = pat.tracks[static_cast<size_t>(std::clamp(track, 0, kNumTracks - 1))];
    if (IsMixSlot(k)) {   // the channel: the same for every instrument
        r.active = true;
        switch (k) {
            case 2: r.norm = tr.volume; r.text = Pct(tr.volume); break;
            case 3: {
                r.norm = (tr.pan + 1.0f) * 0.5f;
                // the same words as the CHANNEL row (ContextPanel.cpp): C near the middle, else L / R and 0..100 (review of #104)
                char b[16];
                if (std::fabs(tr.pan) < 0.015f) std::snprintf(b, sizeof b, "C");
                else std::snprintf(b, sizeof b, "%c%d", tr.pan < 0 ? 'L' : 'R', static_cast<int>(std::fabs(tr.pan) * 100.0f + 0.5f));
                r.text = b; break;
            }
            case 8: r.norm = tr.reverbSend; r.text = Pct(tr.reverbSend); break;
            case 9: r.norm = tr.delaySend; r.text = Pct(tr.delaySend); break;
            case 10: r.norm = tr.width * 0.5f; r.text = Pct(tr.width); break;
            case 11: r.norm = tr.spread; r.text = Pct(tr.spread); break;
            case 12: r.norm = tr.insertDrive; r.text = Pct(tr.insertDrive); break;
            case 13: r.norm = tr.insertChorus; r.text = Pct(tr.insertChorus); break;
            case 14: { r.norm = LogNorm(tr.autopanRate, 0.05f, 8.0f); char b[16]; std::snprintf(b, sizeof b, "%.2f Hz", tr.autopanRate); r.text = b; break; }
            case 15: r.norm = tr.autopanDepth; r.text = Pct(tr.autopanDepth); break;
            // the EQ (the ranges of ChannelMix / TrackEq.h, the words of the CHANNEL row's EQ: OFF for the low cut at 20 Hz)
            case 16: r.norm = LogNorm(tr.eqHpfHz, 20.0f, 500.0f); r.text = tr.eqHpfHz <= 20.5f ? std::string("OFF") : Hz(tr.eqHpfHz); break;
            case 17: r.norm = (tr.eqLowDb + 15.0f) / 30.0f; r.text = Db(tr.eqLowDb); break;
            case 18: r.norm = LogNorm(tr.eqLowHz, 30.0f, 500.0f); r.text = Hz(tr.eqLowHz); break;
            case 19: r.norm = (tr.eqMidDb + 15.0f) / 30.0f; r.text = Db(tr.eqMidDb); break;
            case 20: r.norm = LogNorm(tr.eqMidHz, 80.0f, 10000.0f); r.text = Hz(tr.eqMidHz); break;
            case 21: { r.norm = LogNorm(tr.eqMidQ, 0.3f, 6.0f); char b[16]; std::snprintf(b, sizeof b, "%.2f", tr.eqMidQ); r.text = b; break; }
            case 22: r.norm = (tr.eqHighDb + 15.0f) / 30.0f; r.text = Db(tr.eqHighDb); break;
            default: r.norm = LogNorm(tr.eqHighHz, 1500.0f, 16000.0f); r.text = Hz(tr.eqHighHz); break;
        }
        return r;
    }
    const KnobOwner o = OwnerOf(track);
    if (IsLfoSlot(k)) {   // the LFO of a synth, the chord or the sampler (drums have none)
        if (o == KnobOwner::Drum) return r;
        r.active = true;
        const bool smp = o == KnobOwner::Sampler;
        const SynthPatch* p = smp ? nullptr : &app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks);
        const float rate = smp ? pat.samplerPatch.lfoRate : p->lfoRateHz, depth = smp ? pat.samplerPatch.lfoDepth : p->lfoDepth;
        if (k == kLfoSlot0) { r.norm = LogNorm(rate, 0.05f, 20.0f); char b[16]; std::snprintf(b, sizeof b, "%.2f Hz", rate); r.text = b; }
        else { r.norm = depth; r.text = Pct(depth); }
        return r;
    }
    // The person's map of 2026-12-07: on the sample instruments (drums, SAMPLER) knobs 5-8 are the sample's START, LENGTH, ATTACK, KEY
    // (the SAMPLE card's ranges), not the envelope
    if ((o == KnobOwner::Drum || o == KnobOwner::Sampler) && k >= 4 && k <= 7) {
        static const char* kSmp[4] = {"START", "LENGTH", "ATTACK", "KEY"};
        r.name = kSmp[k - 4];
        r.active = true;
        const bool drum = o == KnobOwner::Drum;
        const SamplerPatch& sp = pat.samplerPatch;
        const float start = drum ? tr.edit.start : sp.start, len = drum ? tr.edit.length : sp.decay, att = drum ? tr.edit.attackMs : sp.attackMs;
        const int key = drum ? tr.edit.keySemi : sp.keySemi;
        switch (k) {
            case 4: r.norm = start / 0.95f; r.text = Pct(start); break;
            case 5: r.norm = (len - 0.02f) / 0.98f; r.text = Pct(len); break;
            case 6: r.norm = SqrtNorm(att, drum ? 200.0f : 2000.0f); r.text = Ms(att / 1000.0f); break;
            default: { r.norm = (key + 12) / 24.0f; char b[16]; if (key == 0) std::snprintf(b, sizeof b, "0 st"); else std::snprintf(b, sizeof b, "%+d st", key); r.text = b; break; }
        }
        return r;
    }
    if (o == KnobOwner::Drum) {
        if (k == 0) { r.name = "TUNE"; r.active = true; r.norm = (tr.drumTune + 24.0f) / 48.0f; char b[16]; std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(tr.drumTune))); r.text = b; }
        else if (k == 1) { r.name = "DECAY"; r.active = true; r.norm = (tr.drumDecay - 0.25f) / 1.75f; r.text = Pct(tr.drumDecay); }
        return r;
    }
    if (o == KnobOwner::Sampler) {
        const SamplerPatch& sp = pat.samplerPatch;
        r.active = true;
        switch (k) {
            case 0: {   // the words of the panel's CutoffText: OPEN at the top for low-pass, OFF at the bottom for HIGH 12
                const bool hp = sp.filterType == 3;
                r.norm = LogNorm(sp.cutoffHz, 20.0f, kSamplerFilterOpenHz);
                r.text = (!hp && sp.cutoffHz >= kSamplerFilterOpenHz) ? std::string("OPEN") : (hp && sp.cutoffHz <= 20.0f) ? std::string("OFF") : Hz(sp.cutoffHz);
                break;
            }
            default: r.norm = sp.resonance / 0.99f; r.text = Pct(sp.resonance); break;   // 4-7: the sample knobs above
        }
        return r;
    }
    const SynthPatch& p = app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks);
    if ((k == 0 || k == 1) && p.engineType == SynthEngineType::FM) return r;   // FM has no filter
    r.active = true;
    switch (k) {
        case 0: r.norm = LogNorm(p.cutoffHz, 100.0f, 18000.0f); r.text = Hz(p.cutoffHz); break;
        case 1: r.norm = p.resonance / 0.99f; r.text = Pct(p.resonance); break;
        case 4: r.norm = SqrtNorm(p.attack, 2.0f); r.text = Ms(p.attack); break;
        case 5: r.norm = SqrtNorm(p.decay, 2.0f); r.text = Ms(p.decay); break;
        case 6: r.norm = p.sustain; r.text = Pct(p.sustain); break;
        default: r.norm = SqrtNorm(p.release, 2.0f); r.text = Ms(p.release); break;
    }
    return r;
}

// The person's knob pages (LaunchkeyLayout.h) can name a knob on their page: LaunchkeyDaw sets this before it draws that knob
// (screen thread only), empty = the screen editor's / the program's name.
inline std::string& NameOverride() { static std::string s; return s; }
inline std::string KnobName(int k, bool drumLike, const std::string& standard) {
    return NameOverride().empty() ? lkscreens::NameFor(lkscreens::G(), k, drumLike, standard) : NameOverride();
}
// The selected instrument's LFO wave for the LFO picture (0 sine, 1 triangle, 2 saw, 3 square; drums: sine).
inline int LfoShapeOf(AppState& app, int track) {
    const KnobOwner o = OwnerOf(std::clamp(track, 0, kNumTracks - 1));
    if (o == KnobOwner::Sampler) return std::clamp<int>(app.CurrentPattern().samplerPatch.lfoShape, 0, 3);
    if (o == KnobOwner::Drum) return 0;
    return std::clamp(static_cast<int>(app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks).lfoShape), 0, 3);
}
// The picture of knob k (part 3, LaunchkeyBitmap.h): false = none (a drum, an FM synth's filter knobs: the text alone).
inline bool KnobPicture(AppState& app, int track, int k, Bitmap& bm);
inline bool HasPicture(AppState& app, int track, int k) { Bitmap scratch; return KnobPicture(app, track, k, scratch); }
inline bool KnobPicture(AppState& app, int track, int k, Bitmap& bm) {
    if (lkscreens::IsSeqSlot(k)) return false;   // the SEQ knobs: a name only (the SEQ overview)
    const bool drumLk = OwnerOf(std::clamp(track, 0, kNumTracks - 1)) == KnobOwner::Drum || OwnerOf(std::clamp(track, 0, kNumTracks - 1)) == KnobOwner::Sampler;
    if (IsArpSlot(k)) {
        const ChordPlay& cp = ChordPlayOf(app.CurrentPattern(), app.chordLane);
        const Knob kn = ReadArp(cp, ArpIndex(k));
        const std::string anm = KnobName(k, drumLk, kn.name);   // the screen editor: the person's name / picture
        if (const int mine = lkscreens::Picture(lkscreens::G(), k, drumLk, anm, kn.text, kn.norm, bm); mine >= 0) return mine == 1;
        bm.Clear();
        DrawHeader(bm, anm, kn.text);
        DrawArp(bm, cp, ArpIndex(k));
        return true;
    }
    track = std::clamp(track, 0, kNumTracks - 1);
    if (IsMoreSlot(k)) {   // MORE: a bar (the screen editor can give it another picture); DELAY TIME / UNISON the text alone
        const Knob kn = ReadMore(app, track, k);
        if (!kn.active) return false;
        const std::string mnm = KnobName(k, drumLk, kn.name);
        if (const int mine = lkscreens::Picture(lkscreens::G(), k, drumLk, mnm, kn.text, kn.norm, bm); mine >= 0) return mine == 1;
        const int i = k - kMoreSlot0;
        if (IsEuclidSlot(k)) {   // the figure as a ring of steps, the hits filled
            const Track& t = app.StepTrack(app.CurrentPattern(), track);
            bm.Clear();
            DrawHeader(bm, mnm, kn.text);
            if (t.euclidOn) DrawEuclidPic(bm, t.euclidHits, std::max<int>(1, t.euclidSteps), t.euclidRotate);
            else DrawEuclidPic(bm, 0, EuclidStepsWant(), 0);
            return true;
        }
        if (IsTrackLenSlot(k)) {   // the steps of the loop, 4 rows of 16
            const Pattern& pat = app.CurrentPattern();
            bm.Clear();
            DrawHeader(bm, mnm, kn.text);
            DrawLengthPic(bm, TrackLoopSteps(app.StepTrack(pat, track), pat));
            return true;
        }
        if (IsBrowseSlot(k)) return false;   // the SAMPLES window's list is the screen
        if (IsSampleSlot(k)) {
            bm.Clear();
            DrawHeader(bm, mnm, kn.text);
            const int tgt = SampleTgtOf(app, track);
            const SamplerPatch sp = tgt >= -1 ? app.GetSampleTarget(tgt) : SamplerPatch{};
            const SampleEdit* de = tgt == -3 ? &app.CurrentPattern().tracks[static_cast<size_t>(std::clamp(track, 0, kNumDrumTracks - 1))].edit : nullptr;
            const float st = de ? de->start : sp.start, ln = de ? de->length : sp.decay;
            if (i == kMoreSmpMode) DrawListPic(bm, {"ONE-SHOT", "SLICES", "LOOP"}, std::clamp<int>(sp.mode, 0, 2));
            else if (i == kMoreSmpRoot) DrawKeysPic(bm, 1u << (((sp.root % 12) + 12) % 12), ((sp.root % 12) + 12) % 12);
            else if (i == kMoreSmpDir) DrawListPic(bm, {"FWD  >>>", "REV  <<<"}, (de ? de->reverse : sp.reverse) ? 1 : 0);
            else DrawSamplePic(bm, st, ln, 0.0f, i == kMoreSmpStart ? 0 : 1);
            return true;
        }
        if (IsSceneLenSlot(k)) {   // the same steps picture, the scene's LEN
            bm.Clear();
            DrawHeader(bm, mnm, kn.text);
            DrawLengthPic(bm, 1 + static_cast<int>(std::lround(kn.norm * (kMaxSteps - 1))));
            return true;
        }
        bm.Clear();
        DrawHeader(bm, mnm, AsciiOnly(kn.text) ? kn.text : std::string("?"));
        switch (i) {
            case kMoreVolume: DrawLevelPic(bm, kn.norm); break;
            case kMoreDrive: DrawDrivePic(bm, kn.norm); break;
            case kMoreFilter: {   // the master's live filter: low-pass closing to the left, high-pass opening to the right
                const Mixer& mx = app.engine.GetMixer();
                if (mx.masterLpfAmount > 0.0f) DrawFilter(bm, LogFrom(1.0f - mx.masterLpfAmount, 150.0f, 18000.0f), 0.2f, FilterShape::Low12);
                else if (mx.masterHpfAmount > 0.0f) DrawFilter(bm, LogFrom(mx.masterHpfAmount, 20.0f, 6000.0f), 0.2f, FilterShape::High12);
                else DrawFilter(bm, 18000.0f, 0.0f, FilterShape::Open);
                break;
            }
            case kMoreDlyTime: DrawDelayTimePic(bm, kn.norm); break;
            case kMoreDlyTone: case kMoreRevDamp: DrawFilter(bm, LogFrom(i == kMoreRevDamp ? 1.0f - kn.norm : kn.norm, 300.0f, 18000.0f), 0.0f, FilterShape::Low12); break;
            case kMoreRevPre: DrawPreDelayPic(bm, kn.norm); break;
            case kMoreRevSize: case kMoreRevLevel: DrawReverbPic(bm, kn.norm); break;
            case kMoreDlyFdbk: case kMoreDlyLevel: DrawDelayPic(bm, kn.norm); break;
            case kMoreFltDecay: DrawDecayPic(bm, kn.norm); break;
            case kMoreNoise: DrawNoisePic(bm, kn.norm); break;
            case kMoreUnison: DrawUnisonPic(bm, 1 + static_cast<int>(std::lround(kn.norm * (kMaxUnisonVoices - 1)))); break;
            case kMoreWtPos: DrawMorphPic(bm, kn.norm); break;
            case kMoreFmRange: DrawFmPic(bm, kn.norm); break;
            case kMoreEngine: case kMoreOscWave: case kMoreOsc2Wave: case kMoreOsc2Level: {
                const KnobOwner eo = OwnerOf(track);
                const SynthPatch& p = app.EditedPatch(eo == KnobOwner::Chord, track - kNumDrumTracks);
                if (i == kMoreOsc2Wave) DrawLfoPic(bm, 1.0f / 7.0f, 1.0f, static_cast<int>(p.osc2Wave));   // two cycles of its wave
                else if (i == kMoreOsc2Level) DrawSubPic(bm, p.osc2Level);
                else if (p.engineType == SynthEngineType::FM) DrawFmPic(bm, 0.5f);
                else if (p.engineType == SynthEngineType::Wavetable) DrawMorphPic(bm, p.wtPosition);
                else if (p.engineType == SynthEngineType::Sample) DrawSamplePic(bm, 0.0f, 1.0f, 0.0f, -1);
                else DrawLfoPic(bm, 1.0f / 7.0f, 1.0f, static_cast<int>(p.waveform));
                break;
            }
            default: DrawBar(bm, kn.norm); break;
        }
        return true;
    }
    if (IsExtraSlot(k)) {   // the LFO page: the wave for SHAPE / TARGET, a bar for the amounts; SONG: the text alone
        const Knob kn = ReadExtra(app, track, k);
        if (!kn.active) return false;
        const std::string xnm = KnobName(k, drumLk, kn.name);
        if (const int mine = lkscreens::Picture(lkscreens::G(), k, drumLk, xnm, AsciiOnly(kn.text) ? kn.text : std::string("?"), kn.norm, bm); mine >= 0) return mine == 1;
        bm.Clear();
        DrawHeader(bm, xnm, AsciiOnly(kn.text) ? kn.text : std::string("?"));
        if (IsSongSlot(k)) {   // BPM: the beats; SWING: the late off-beats; KEY / SCALE: the keyboard (sem 2026-12-10)
            const int si = k - kSongSlot0;
            if (si == 0) DrawBpmPic(bm, app.CurrentPattern().bpm);
            else if (si == 1) DrawSwingPic(bm, app.CurrentPattern().swing);
            else {
                const int root = std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1);
                unsigned mask = 0;
                if (si == 3) for (int n : BuildScaleNotesMask(root, app.project.randomizerScale, 0xFFFFu)) mask |= 1u << (((n % 12) + 12) % 12);
                DrawKeysPic(bm, mask, root);
            }
            return true;
        }
        const int xi = k - kLfoXSlot0;
        const KnobOwner xo = OwnerOf(track);
        if (xi <= 1) DrawLfoPic(bm, ReadKnob(app, track, kLfoSlot0).norm, ReadKnob(app, track, kLfoSlot0 + 1).norm, LfoShapeOf(app, track));
        else if (xo == KnobOwner::Sampler) {   // DECAY / SUSTAIN / RELEASE: the sample's envelope; FLT ENV the filter's
            if (xi == 5) DrawEnvAmtPic(bm, kn.norm);
            else DrawAdsr(bm, ReadKnob(app, track, 6).norm, ReadExtra(app, track, kLfoXSlot0 + 2).norm, ReadExtra(app, track, kLfoXSlot0 + 3).norm,
                          ReadExtra(app, track, kLfoXSlot0 + 4).norm, xi - 1);
        }
        else if (xi == 2) DrawEnvAmtPic(bm, kn.norm);
        else if (xi == 3) DrawGlidePic(bm, kn.norm);
        else if (xi == 4) DrawChorusPic(bm, kn.norm);   // DETUNE: the copies drift apart
        else DrawSubPic(bm, kn.norm);
        return true;
    }
    k = std::clamp(k, 0, kKnobSlots - 1);
    const Knob kn = ReadKnob(app, track, k);
    if (!kn.active) return false;
    const KnobOwner o = OwnerOf(track);
    // the screen editor (LaunchkeyScreens.h): the person's name, and their picture instead of the program's
    const bool drumLike = o == KnobOwner::Drum || o == KnobOwner::Sampler;
    const std::string nm = KnobName(k, drumLike, kn.name);
    if (const int mine = lkscreens::Picture(lkscreens::G(), k, drumLike, nm, kn.text, kn.norm, bm); mine >= 0) return mine == 1;
    const bool sampleKnob = (o == KnobOwner::Drum || o == KnobOwner::Sampler) && k >= 4 && k <= 7;
    if (o == KnobOwner::Drum && !IsMixSlot(k) && !sampleKnob && k > 1) return false;
    bm.Clear();
    DrawHeader(bm, nm, AsciiOnly(kn.text) ? kn.text : std::string("?"));
    if (IsEqSlot(k)) {   // the EQ's curve, the turned band's frequency marked
        const TrackEqParams ep = TrackEqOf(app.CurrentPattern().tracks[static_cast<size_t>(track)]);
        static const int kBand[8] = {0, 1, 1, 2, 2, 2, 3, 3};
        DrawEq(bm, ep, kBand[k - kEqSlot0]);
        return true;
    }
    // Live pictures (approved mockup launchkey_live_pictures, 2026-12-08, LaunchkeyPictures.h): drawn again from the value on each
    // turn. The screen editor's BAR choice still gives the plain bar (lkscreens::Picture above).
    if (sampleKnob && k == 7) {   // KEY: the keyboard, the note the sample now plays from C marked
        const int key = static_cast<int>(std::lround(kn.norm * 24.0f)) - 12;
        DrawKeysPic(bm, 1u, ((key % 12) + 12) % 12);
        return true;
    }
    if (o == KnobOwner::Drum && k == 0) { DrawPitchPic(bm, kn.norm); return true; }   // TUNE
    if (o == KnobOwner::Drum && k == 1) { DrawDecayPic(bm, kn.norm); return true; }   // DECAY
    if (sampleKnob) { DrawSamplePic(bm, ReadKnob(app, track, 4).norm, ReadKnob(app, track, 5).norm, ReadKnob(app, track, 6).norm, k - 4); return true; }
    if (IsLfoSlot(k)) { DrawLfoPic(bm, ReadKnob(app, track, kLfoSlot0).norm, ReadKnob(app, track, kLfoSlot0 + 1).norm, LfoShapeOf(app, track)); return true; }
    switch (k) {
        case 2: DrawLevelPic(bm, kn.norm); return true;
        case 3: DrawPanPic(bm, kn.norm * 2.0f - 1.0f); return true;
        case 8: DrawReverbPic(bm, kn.norm); return true;
        case 9: DrawDelayPic(bm, kn.norm); return true;
        case 10: DrawWidthPic(bm, kn.norm * 2.0f); return true;
        case 11: DrawSpreadPic(bm, kn.norm); return true;
        case 12: DrawDrivePic(bm, kn.norm); return true;
        case 13: DrawChorusPic(bm, kn.norm); return true;
        case 14: case 15: DrawAutopanPic(bm, LogFrom(ReadKnob(app, track, 14).norm, 0.05f, 8.0f), ReadKnob(app, track, 15).norm); return true;
        default: break;
    }
    if (IsMixSlot(k)) { DrawBar(bm, kn.norm); return true; }
    if (k <= 1) {
        if (o == KnobOwner::Sampler) {
            const SamplerPatch& sp = app.CurrentPattern().samplerPatch;
            const bool hp = sp.filterType == 3;
            const bool open = hp ? sp.cutoffHz <= 20.0f : sp.cutoffHz >= kSamplerFilterOpenHz;
            DrawFilter(bm, sp.cutoffHz, sp.resonance, open ? FilterShape::Open : hp ? FilterShape::High12 : sp.filterType == 0 ? FilterShape::Low12 : FilterShape::Low24);
        } else {
            const SynthPatch& p = app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks);
            DrawFilter(bm, p.cutoffHz, p.resonance, (p.filter24 || p.acid) ? FilterShape::Low24 : FilterShape::Low12);   // like the panel
        }
        return true;
    }
    DrawAdsr(bm, ReadKnob(app, track, 4).norm, ReadKnob(app, track, 5).norm, ReadKnob(app, track, 6).norm, ReadKnob(app, track, 7).norm, k - 4);
    return true;
}

// Turns knob k of `track` by `delta` detents (one detent = 1/100 of the knob's travel; a drum's TUNE moves one semitone).
// Returns false when the knob has nothing to turn. The caller holds the scene lock and pushes the undo step.
inline bool TurnKnob(AppState& app, int track, int k, int delta) {
    track = std::clamp(track, 0, kNumTracks - 1);
    if (IsExtraSlot(k)) return TurnExtra(app, track, k, delta);
    if (IsMoreSlot(k)) return TurnMore(app, track, k, delta);
    const Knob cur = ReadKnob(app, track, k);
    if (!cur.active || delta == 0) return false;
    const float n = std::clamp(cur.norm + delta * 0.01f, 0.0f, 1.0f);
    Pattern& pat = app.CurrentPattern();
    Track& tr = pat.tracks[static_cast<size_t>(track)];
    switch (k) {   // the channel (MixerSync.h clamps each to its range)
        case 2: desktop::SetChannelValue(app, track, &ChannelMix::volume, n); return true;
        case 3: { const float v = n * 2.0f - 1.0f; desktop::SetChannelValue(app, track, &ChannelMix::pan, std::fabs(v) < 0.02f ? 0.0f : v); return true; }   // the panel's snap
        case 8: desktop::SetChannelValue(app, track, &ChannelMix::reverbSend, n); return true;
        case 9: desktop::SetChannelValue(app, track, &ChannelMix::delaySend, n); return true;
        case 10: desktop::SetChannelValue(app, track, &ChannelMix::width, n * 2.0f); return true;
        case 11: desktop::SetChannelValue(app, track, &ChannelMix::spread, n); return true;
        case 12: desktop::SetChannelValue(app, track, &ChannelMix::insertDrive, n); return true;
        case 13: desktop::SetChannelValue(app, track, &ChannelMix::insertChorus, n); return true;
        case 14: desktop::SetChannelValue(app, track, &ChannelMix::autopanRate, LogFrom(n, 0.05f, 8.0f)); return true;
        case 15: desktop::SetChannelValue(app, track, &ChannelMix::autopanDepth, n); return true;
        case 16: desktop::SetChannelValue(app, track, &ChannelMix::eqHpfHz, n <= 0.0f ? 20.0f : LogFrom(n, 20.0f, 500.0f)); return true;
        case 17: case 19: case 22: {   // a gain: 0 dB is easy to land on (flat = the band off)
            const float db = n * 30.0f - 15.0f, v = std::fabs(db) < 0.3f ? 0.0f : db;
            desktop::SetChannelValue(app, track, k == 17 ? &ChannelMix::eqLowDb : k == 19 ? &ChannelMix::eqMidDb : &ChannelMix::eqHighDb, v);
            return true;
        }
        case 18: desktop::SetChannelValue(app, track, &ChannelMix::eqLowHz, LogFrom(n, 30.0f, 500.0f)); return true;
        case 20: desktop::SetChannelValue(app, track, &ChannelMix::eqMidHz, LogFrom(n, 80.0f, 10000.0f)); return true;
        case 21: desktop::SetChannelValue(app, track, &ChannelMix::eqMidQ, LogFrom(n, 0.3f, 6.0f)); return true;
        case 23: desktop::SetChannelValue(app, track, &ChannelMix::eqHighHz, LogFrom(n, 1500.0f, 16000.0f)); return true;
        default: break;
    }
    const KnobOwner o = OwnerOf(track);
    if (IsLfoSlot(k)) {   // LFO RATE 0.05..20 Hz, LFO DEPTH 0..1 (the sound panel's ranges)
        const float rate = LogFrom(n, 0.05f, 20.0f);
        if (o == KnobOwner::Sampler) {
            SamplerPatch sp = pat.samplerPatch;
            (k == kLfoSlot0 ? sp.lfoRate : sp.lfoDepth) = k == kLfoSlot0 ? rate : n;
            app.PutSampleTarget(-1, sp);
            return true;
        }
        const bool chord = o == KnobOwner::Chord;
        SynthPatch& p = app.EditedPatch(chord, track - kNumDrumTracks);
        (k == kLfoSlot0 ? p.lfoRateHz : p.lfoDepth) = k == kLfoSlot0 ? rate : n;
        app.PushEditedPatchToEngine(chord, track - kNumDrumTracks);
        return true;
    }
    if ((o == KnobOwner::Drum || o == KnobOwner::Sampler) && k >= 4 && k <= 7) {   // START, LENGTH, ATTACK, KEY of the sample
        const bool drum = o == KnobOwner::Drum;
        SampleEdit& e = tr.edit;
        SamplerPatch sp = pat.samplerPatch;
        const int key0 = drum ? e.keySemi : sp.keySemi;
        const int8_t key = static_cast<int8_t>(std::clamp(key0 + (delta > 0 ? 1 : -1), -12, 12));   // one semitone per detent, like TUNE
        switch (k) {
            case 4: (drum ? e.start : sp.start) = std::clamp(n * 0.95f, 0.0f, 0.95f); break;
            case 5: (drum ? e.length : sp.decay) = std::clamp(0.02f + n * 0.98f, 0.02f, 1.0f); break;
            case 6: (drum ? e.attackMs : sp.attackMs) = SqrtFrom(n, drum ? 200.0f : 2000.0f); break;
            default: (drum ? e.keySemi : sp.keySemi) = key; break;
        }
        if (!drum) app.PutSampleTarget(-1, sp);   // a drum's edit is read by the kit sync (KEY: the shifted copy is made off the audio thread)
        return true;
    }
    if (o == KnobOwner::Drum) {
        if (k == 0) tr.drumTune = std::clamp(std::round(tr.drumTune) + static_cast<float>(delta), -24.0f, 24.0f);
        else tr.drumDecay = std::clamp(0.25f + n * 1.75f, 0.25f, 2.0f);
        return true;
    }
    if (o == KnobOwner::Sampler) {
        SamplerPatch sp = pat.samplerPatch;
        switch (k) {
            case 0: sp.cutoffHz = n >= 0.999f ? kSamplerFilterOpenHz : LogFrom(n, 20.0f, kSamplerFilterOpenHz); break;
            default: sp.resonance = std::clamp(n * 0.99f, 0.0f, 0.99f); break;
        }
        app.PutSampleTarget(-1, sp);
        return true;
    }
    const bool chord = o == KnobOwner::Chord;
    SynthPatch& p = app.EditedPatch(chord, track - kNumDrumTracks);
    switch (k) {
        case 0: p.cutoffHz = std::clamp(LogFrom(n, 100.0f, 18000.0f), 100.0f, 18000.0f); break;
        case 1: p.resonance = std::clamp(n * 0.99f, 0.0f, 0.99f); break;
        case 4: p.attack = std::clamp(SqrtFrom(n, 2.0f), 0.001f, 2.0f); break;
        case 5: p.decay = std::clamp(SqrtFrom(n, 2.0f), 0.01f, 2.0f); break;
        case 6: p.sustain = n; break;
        default: p.release = std::clamp(SqrtFrom(n, 2.0f), 0.01f, 2.0f); break;
    }
    app.PushEditedPatchToEngine(chord, track - kNumDrumTracks);
    return true;
}

// The LFO of the instrument on / off (a job for own pad pages; was top pad 8 until 2026-12-21). Off = its target OFF; on = the target it had before
// (`lastTarget`, CUTOFF the first time). Drums have no LFO: -1. Returns 1 = on, 0 = off.
inline int LfoState(AppState& app, int track) {
    const KnobOwner o = OwnerOf(std::clamp(track, 0, kNumTracks - 1));
    if (o == KnobOwner::Drum) return -1;
    if (o == KnobOwner::Sampler) return app.CurrentPattern().samplerPatch.lfoTarget != 0 ? 1 : 0;
    return app.EditedPatch(o == KnobOwner::Chord, track - kNumDrumTracks).lfoTarget != LfoTarget::Off ? 1 : 0;
}
inline int ToggleLfo(AppState& app, int track, int& lastTarget) {
    const KnobOwner o = OwnerOf(std::clamp(track, 0, kNumTracks - 1));
    if (o == KnobOwner::Drum) return -1;
    if (o == KnobOwner::Sampler) {
        SamplerPatch sp = app.CurrentPattern().samplerPatch;
        if (sp.lfoTarget != 0) { lastTarget = sp.lfoTarget; sp.lfoTarget = 0; }
        else sp.lfoTarget = static_cast<uint8_t>(std::clamp(lastTarget, 1, 3));   // the sampler: CUTOFF, PITCH, VOLUME
        app.PutSampleTarget(-1, sp);
        return sp.lfoTarget != 0 ? 1 : 0;
    }
    const bool chord = o == KnobOwner::Chord;
    SynthPatch& p = app.EditedPatch(chord, track - kNumDrumTracks);
    if (p.lfoTarget != LfoTarget::Off) { lastTarget = static_cast<int>(p.lfoTarget); p.lfoTarget = LfoTarget::Off; }
    else p.lfoTarget = static_cast<LfoTarget>(std::clamp(lastTarget, 1, 4));
    app.PushEditedPatchToEngine(chord, track - kNumDrumTracks);
    return p.lfoTarget != LfoTarget::Off ? 1 : 0;
}

// ---- the knob overview (approved mockup launchkey_knob_overview, 2026-12-08): the screen at rest on the instruments pad page ----
// A 4-letter name for the overview's cells: the program's own names (the person's own name is shown as typed, up to 5).
inline std::string ShortName(const std::string& n) {
    static const std::pair<const char*, const char*> kShort[] = {
        {"FILTER", "FILT"}, {"LEVEL", "LEVL"}, {"ATTACK", "ATK"}, {"DECAY", "DEC"}, {"SUSTAIN", "SUS"}, {"RELEASE", "REL"},
        {"REVERB", "REV"}, {"DELAY", "DLY"}, {"WIDTH", "WIDE"}, {"SPREAD", "SPRD"}, {"DRIVE", "DRIV"}, {"CHORUS", "CHOR"},
        {"PAN RATE", "PRAT"}, {"PAN DEPTH", "PDEP"}, {"LOW CUT", "LCUT"}, {"LOW GAIN", "LOW"}, {"LOW FREQ", "LFRQ"},
        {"MID GAIN", "MID"}, {"MID FREQ", "MFRQ"}, {"HIGH GAIN", "HIGH"}, {"HIGH FREQ", "HFRQ"}, {"START", "STRT"}, {"LENGTH", "LEN"},
        {"OCTAVES", "OCT"}, {"ORDER", "ORDR"}, {"SMOOTH", "SMTH"}, {"LFO RATE", "LRAT"}, {"LFO DEPTH", "LDEP"}};
    const std::string u = Upper(n);
    for (const auto& p : kShort) if (u == p.first) return p.second;
    return u.substr(0, 4);
}
// A value in at most 5 characters: "2.4 kHz" -> 2.4K, "800 Hz" -> 800, "320 ms" -> 320MS, "+6.0 dB" -> +6DB.
inline std::string ShortValue(const std::string& v) {
    std::string t;
    for (char c : v) if (c != ' ') t += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    auto replace = [&](const std::string& a, const std::string& b) { const size_t p = t.find(a); if (p != std::string::npos) t.replace(p, a.size(), b); };
    replace("KHZ", "K");
    if (t.size() > 2 && t.compare(t.size() - 2, 2, "HZ") == 0 && t.find('.') == std::string::npos) t.resize(t.size() - 2);
    if (t.size() > 5 && t.find("DB") != std::string::npos) { const size_t d = t.find('.'); if (d != std::string::npos) t.erase(d, t.find("DB") - d); }
    auto endsHz = [&]() { return t.size() > 2 && t.compare(t.size() - 2, 2, "HZ") == 0; };
    while (t.size() > 5 && endsHz() && t.size() > 4 && std::isdigit(static_cast<unsigned char>(t[t.size() - 3])) && t[t.size() - 4] != '.')
        t.erase(t.size() - 3, 1);   // 1.00HZ -> 1.0HZ
    if (t.size() > 5 && endsHz()) t.resize(t.size() - 2);
    return t.substr(0, 5);
}
struct OverviewCell { std::string name, value; float norm = 0.0f; bool active = false; };
// The title (the instrument) on the left, the page on the right, a dotted line, then 4 + 4 cells: the name, a bar, the value.
inline void DrawOverview(Bitmap& bm, const std::string& title, const std::string& page, const std::array<OverviewCell, 8>& cells) {
    bm.Clear();
    const int room = 21 - static_cast<int>(page.size()) - 1;
    DrawText(bm, 0, 0, title.substr(0, static_cast<size_t>(std::max(room, 0))));
    DrawText(bm, kScreenW - TextWidth(page), 0, page);
    for (int x = 0; x < kScreenW; x += 2) bm.Set(x, 9);
    for (int i = 0; i < 8; ++i) {
        const OverviewCell& c = cells[static_cast<size_t>(i)];
        const int cx = (i % 4) * 32, cy = 12 + (i / 4) * 26;
        DrawText(bm, cx + 1, cy, c.active ? c.name.substr(0, 5) : std::string("-"));   // 5 letters fit the 32-pixel cell, like the value
        if (!c.active) continue;
        bm.Rect(cx + 1, cy + 9, cx + 27, cy + 12);
        const int w = static_cast<int>(std::lround(std::clamp(c.norm, 0.0f, 1.0f) * 25.0f));
        if (w > 0) bm.Fill(cx + 2, cy + 10, cx + 1 + w, cy + 11);
        DrawText(bm, cx + 1, cy + 16, AsciiOnly(c.value) ? c.value.substr(0, 5) : std::string("?"));
    }
}

// 4 knobs + VOLUME (sem 2026-12-21, approved mockup launchkey_op1_style / op1_style_4knobs): knob 1-4 each have their own mark (in
// place of the OP-1's colours: ● ■ ▲ ◆), the same on the hardware panel later. 7 x 7 pixels around (cx, cy).
constexpr int kVolumeSlot = 2;   // LEVEL = the track's volume: knob 8 in the 4-knob mode
inline void DrawKnobMark(Bitmap& bm, int knob, int cx, int cy) {
    switch (knob) {
        case 0: pic_detail::Circle(bm, cx, cy, 3, true); break;                                   // ● knob 1
        case 1: bm.Fill(cx - 3, cy - 3, cx + 3, cy + 3); break;                                   // ■ knob 2
        case 2: for (int i = 0; i <= 3; ++i) { bm.HLine(cx - i, cx + i, cy - 3 + 2 * i); bm.HLine(cx - i, cx + i, cy - 2 + 2 * i); } break;   // ▲ knob 3
        default: for (int i = 0; i <= 3; ++i) { bm.HLine(cx - 3 + i, cx + 3 - i, cy - i); bm.HLine(cx - 3 + i, cx + 3 - i, cy + i); }      // ◆ knob 4
    }
}
// A thin dial: a dotted arc from 7 to 5 o'clock, solid up to the value, a pointer from the middle.
inline void DrawDial(Bitmap& bm, int cx, int cy, int r, float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    const float a0 = 225.0f * pic_detail::kPi / 180.0f, span = 270.0f * pic_detail::kPi / 180.0f;
    for (int i = 0; i <= 60; ++i) {
        const float t = static_cast<float>(i) / 60.0f, a = a0 - span * t;
        if (t <= v || i % 6 == 0) bm.Set(cx + static_cast<int>(std::lround(r * std::cos(a))), cy - static_cast<int>(std::lround(r * std::sin(a))));
    }
    const float a = a0 - span * v;
    bm.Line(cx, cy, cx + static_cast<int>(std::lround((r - 2) * std::cos(a))), cy - static_cast<int>(std::lround((r - 2) * std::sin(a))));
}
// The screen at rest in the 4-knob mode: the instrument and the page on top, 4 dials with their marks, values and names, and the
// volume (knob 8) as a thin bar at the right edge. `vol` < 0 = no volume (a page without an instrument).
inline void DrawOverview4(Bitmap& bm, const std::string& title, const std::string& page, const std::array<OverviewCell, 4>& cells, float vol) {
    bm.Clear();
    const int room = 19 - static_cast<int>(page.size()) - 1;
    DrawText(bm, 0, 0, title.substr(0, static_cast<size_t>(std::max(room, 0))));
    DrawText(bm, 117 - TextWidth(page), 0, page);
    bm.HLine(0, 117, 9);
    for (int i = 0; i < 4; ++i) {
        const OverviewCell& c = cells[static_cast<size_t>(i)];
        const int cx = 15 + i * 29;
        DrawKnobMark(bm, i, cx, 15);
        if (!c.active) { DrawText(bm, cx - 2, 27, "-"); continue; }
        DrawDial(bm, cx, 30, 10, c.norm);
        const std::string v = AsciiOnly(c.value) ? c.value.substr(0, 4) : std::string("?");
        DrawText(bm, cx - TextWidth(v) / 2, 44, v);
        const std::string n = c.name.substr(0, 4);
        DrawText(bm, cx - TextWidth(n) / 2, 55, n);
    }
    if (vol >= 0.0f) {
        const int top = 2, bot = 62, lvl = bot - static_cast<int>(std::lround(std::clamp(vol, 0.0f, 1.0f) * (bot - top)));
        for (int y = top; y <= bot; y += 2) bm.Set(124, y);
        bm.Fill(122, lvl, 126, bot);
        bm.HLine(120, 127, lvl);
    }
}

// The SEQ pad page (approved mockup launchkey_seq v2, 2026-12-09): the conditions knob 7 steps through, in the order of the step
// popup (ALWAYS, ONLY / ALL BUT A of B for B = 2, 3, 4, 8, FIRST, NOT FIRST, FILL, NOT FILL).
struct SeqCond { uint8_t cond, a, b; };
inline const std::vector<SeqCond>& SeqConds() {
    static const std::vector<SeqCond> list = [] {
        std::vector<SeqCond> v{{0, 4, 4}};
        for (uint8_t b : kStepCondBs) for (uint8_t a = 1; a <= b; ++a) v.push_back({1, a, b});
        for (uint8_t b : kStepCondBs) for (uint8_t a = 1; a <= b; ++a) v.push_back({2, a, b});
        for (uint8_t c = 3; c < kNumStepConds; ++c) v.push_back({c, 4, 4});
        return v;
    }();
    return list;
}
inline int SeqCondIndex(const Step& s) {
    const auto& l = SeqConds();
    for (size_t i = 0; i < l.size(); ++i)
        if (l[i].cond == s.cond && (s.cond == 0 || s.cond > 2 || (l[i].a == s.condA && l[i].b == s.condB))) return static_cast<int>(i);
    return 0;
}
inline std::string NoteText(int n) { n = std::clamp(n, 0, 127); return std::string(kKeyNames[n % 12]) + std::to_string(n / 12 - 1); }
constexpr int kProbs[5] = {100, 75, 50, 25, 0};
constexpr int kSeqMaxStep = kMaxSteps;

// The LIVE pad page's screen at rest (approved mockup launchkey_lfo_live, 2026-12-09): the 11 instruments laid out like the pads
// (6 drums on top, 5 below), each its short name, its number of steps and a bar that runs with the playhead. Muted = the name struck
// through and the bar dotted; solo = the cell inverted; no notes = "-".
struct LiveCell { std::string name; int steps = 16, pos = -1; bool notes = false, muted = false, solo = false; };
inline void DrawLive(Bitmap& bm, const std::string& title, const std::string& right, const std::array<LiveCell, kNumTracks>& c) {
    bm.Clear();
    DrawText(bm, 0, 0, title);
    DrawText(bm, kScreenW - TextWidth(right), 0, right);
    for (int x = 0; x < kScreenW; x += 2) bm.Set(x, 9);
    for (int i = 0; i < kNumTracks; ++i) {
        const LiveCell& l = c[static_cast<size_t>(i)];
        const int at = TrackDisplayPos(i);   // CHORD 2 right after CHORD
        const int col = at < kNumDrumTracks ? at : at - kNumDrumTracks, cx = col * 21, cy = at < kNumDrumTracks ? 12 : 38;
        DrawText(bm, cx + 1, cy, l.name.substr(0, 3));
        if (l.muted) bm.HLine(cx, cx + 18, cy + 3);
        DrawText(bm, cx + 1, cy + 8, l.notes ? std::to_string(l.steps) : std::string("-"));
        if (l.notes) {
            if (l.muted) { for (int x = cx + 1; x <= cx + 19; x += 2) { bm.Set(x, cy + 17); bm.Set(x, cy + 20); } }
            else {
                bm.Rect(cx + 1, cy + 17, cx + 19, cy + 20);
                const int w = l.pos < 0 ? 0 : (l.pos + 1) * 17 / std::max(1, l.steps);
                if (w > 0) bm.Fill(cx + 2, cy + 18, cx + 1 + std::min(w, 17), cy + 19);
            }
        }
        if (l.solo) for (int y = cy - 1; y <= cy + 22; ++y) for (int x = cx; x <= cx + 20; ++x) bm.Put(x, y, !bm.Get(x, y));
    }
}

// The scenes pad page's screen at rest (the person, 2026-12-09: a picture like the other pad pages): 8 scenes on top, the 8 chord
// scenes below, laid out like the pads. A cell: its number ("-" = empty); playing / sounding = inverted, waiting = blinking,
// the one being edited = underlined.
struct SlotCell { std::string label; bool empty = true, on = false, edit = false, pending = false; };
inline void DrawScenes(Bitmap& bm, const std::string& title, const std::string& right, const std::array<SlotCell, 16>& c, bool blink) {
    bm.Clear();
    DrawText(bm, 0, 0, title);
    DrawText(bm, kScreenW - TextWidth(right), 0, right);
    for (int x = 0; x < kScreenW; x += 2) bm.Set(x, 9);
    for (int i = 0; i < 16; ++i) {
        const SlotCell& s = c[static_cast<size_t>(i)];
        const int cx = (i % 8) * 16, cy = i < 8 ? 13 : 39;
        bm.Rect(cx + 1, cy, cx + 14, cy + 20);
        const std::string t = s.empty ? std::string("-") : s.label;
        DrawText(bm, cx + 8 - TextWidth(t) / 2, cy + 7, t);
        if (s.edit) bm.Fill(cx + 3, cy + 17, cx + 12, cy + 18);
        if (s.on || (s.pending && blink)) for (int y = cy; y <= cy + 20; ++y) for (int x = cx + 1; x <= cx + 14; ++x) bm.Put(x, y, !bm.Get(x, y));
    }
}

// ---- the person's own pad pages (approved mockup launchkey_pad_layout, sem 2026-12-09; LaunchkeyLayout.h) ----
// A pad's own colour 1..8 (0 = AUTO) on the palette: red, orange, yellow, green, blue, purple, pink, white; its dim shade = +2.
inline int PadPalette(int colour) { static const int k[lklayout::kPadColours] = {5, 9, 13, 21, 45, 53, 57, 3}; return k[std::clamp(colour, 1, lklayout::kPadColours) - 1]; }
inline int PadDim(int c) { return c == kWhite ? kDimWhite : c == kOff ? kOff : c + 2; }
inline const char* PadKindName(lklayout::PadKind k) {
    static const char* n[static_cast<int>(lklayout::PadKind::Count)] = {"-", "SELECT", "MUTE", "SOLO", "SCENE", "CHORDS", "REC MIDI", "LFO ON/OFF", "PRESET LIST",
                                                                         "NEXT SOUND", "FILL", "NEXT FILL", "RISER", "NEXT RISER", "STUTTER", "DROP", "PLAY STOP",
                                                                         "UNDO", "REDO", "RANDOM APPLY", "KNOB PAGE", "LAYOUT",
                                                                         "HEAR", "AUTO HEAR", "TAKE", "FAVOURITE", "CLOSE", "SLICES", "FIT TO", "LAY OUT"};
    return n[std::clamp(static_cast<int>(k), 0, static_cast<int>(lklayout::PadKind::Count) - 1)];
}
// The two short lines of a pad on the pad page's picture (2 + 2 letters): the person's name, else the job's.
inline void PadShort(const lklayout::Pad& p, std::string& top, std::string& bot) {
    using K = lklayout::PadKind;
    if (!p.name.empty()) { top = p.name.substr(0, 2); bot = p.name.size() > 2 ? p.name.substr(2, 2) : std::string(); return; }
    static const char* kTr[kNumTracks] = {"KI", "SN", "CL", "CH", "OH", "PR", "BA", "S2", "S3", "CD", "SM", "C2"};
    const int a = p.arg;
    bot.clear();
    switch (p.kind) {
        case K::None: top = "-"; return;
        case K::Select: top = kTr[std::clamp(a, 0, kNumTracks - 1)]; return;
        case K::Mute: top = "M"; bot = kTr[std::clamp(a, 0, kNumTracks - 1)]; return;
        case K::Solo: top = "S"; bot = kTr[std::clamp(a, 0, kNumTracks - 1)]; return;
        case K::Scene: top = std::to_string(a + 1); return;
        case K::Chords: top = "C" + std::to_string(a + 1); return;
        case K::RecMidi: top = "RE"; bot = "C"; return;
        case K::Lfo: top = "LF"; bot = "O"; return;
        case K::PresetList: top = "PR"; bot = "ES"; return;
        case K::NextSound: top = "NX"; bot = "SN"; return;
        case K::Fill: top = "FI"; bot = "LL"; return;
        case K::NextFill: top = "NX"; bot = "FI"; return;
        case K::Riser: top = "RI"; bot = "SE"; return;
        case K::NextRiser: top = "NX"; bot = "RI"; return;
        case K::Stutter: top = "ST"; bot = "UT"; return;
        case K::Drop: top = "DR"; bot = "OP"; return;
        case K::PlayStop: top = "PL"; bot = "AY"; return;
        case K::Undo: top = "UN"; bot = "DO"; return;
        case K::Redo: top = "RE"; bot = "DO"; return;
        case K::Apply: top = "AP"; bot = "LY"; return;
        case K::KnobPage: top = "K" + std::to_string(a + 1); return;
        case K::LayoutPick: top = "L" + std::to_string(a + 1); return;
        case K::BrowseHear: top = "HE"; bot = "AR"; return;
        case K::BrowseAuto: top = "AU"; bot = "TO"; return;
        case K::BrowseTake: top = "TA"; bot = "KE"; return;
        case K::BrowseFav: top = "FA"; bot = "V"; return;
        case K::BrowseClose: top = "CL"; bot = "OS"; return;
        case K::Slices: top = "SL"; bot = "IC"; return;
        case K::FitTo: top = "FI"; bot = "T"; return;
        case K::LayOut: top = "LA"; bot = "Y"; return;
        default: top = "?"; return;
    }
}
struct PadCell { std::string top, bot; bool on = false, pending = false, empty = true; };
// The pad page's picture at rest: 2 rows of 8 cells (like the pads), 2 + 2 letters each, a pad that is on drawn inverted.
inline void DrawPadPage(Bitmap& bm, const std::string& title, const std::string& right, const std::array<PadCell, 16>& c, bool blink) {
    bm.Clear();
    DrawText(bm, 0, 0, title.substr(0, 13));
    DrawText(bm, kScreenW - TextWidth(right), 0, right);
    for (int x = 0; x < kScreenW; x += 2) bm.Set(x, 9);
    for (int i = 0; i < 16; ++i) {
        const PadCell& s = c[static_cast<size_t>(i)];
        const int cx = (i % 8) * 16, cy = i < 8 ? 12 : 39;
        bm.Rect(cx + 1, cy, cx + 14, cy + 23);
        if (s.empty) { DrawText(bm, cx + 5, cy + 8, "-"); continue; }
        DrawText(bm, cx + 8 - TextWidth(s.top) / 2, cy + 3, s.top);
        if (!s.bot.empty()) DrawText(bm, cx + 8 - TextWidth(s.bot) / 2, cy + 13, s.bot);
        if (s.on || (s.pending && blink)) for (int y = cy; y <= cy + 23; ++y) for (int x = cx + 1; x <= cx + 14; ++x) bm.Put(x, y, !bm.Get(x, y));
    }
}

} // namespace lk

class LaunchkeyDaw {
public:
    using Send = std::function<void(const uint8_t*, int)>;

    // The DAW port appeared: switch the Launchkey into DAW mode, pads to the DAW layout, knobs to relative, screens to our layouts.
    void Connect(Send send) {
        send_ = std::move(send);
        connected_ = true;
        padSent_.fill(-1);
        buttonsSent_ = -1;
        restText_.clear();
        overviewSent_.clear();
        picKnob_ = -1; resendKnob_ = -1; knobAt_ = -100.0; heldTrack_ = -1; restPending_ = false; arpOn_ = false; arpOnAt_ = -100.0; arpMomentary_ = false;
        picAt_ = -100.0;
        Out(lk::DawMode(true));
        Out(lk::PadLayoutDaw());
        Out(lk::KnobModePlugin());
        Out(lk::KnobsRelative());
        Out(lk::FeatureControls());
        Out(lk::ConfigureDisplay(0x20, 0x02));                         // at rest: three lines
        for (int k = 0; k < 8; ++k) Out(lk::ConfigureDisplay(0x15 + k, 0x01));   // a knob: its name, its value
    }
    // The port went away (nothing can be sent to it).
    void Disconnect() { connected_ = false; send_ = nullptr; }
    // Quitting: the Launchkey goes back to its own (standalone) mode.
    void Release() { if (connected_) Out(lk::DawMode(false)); Disconnect(); }
    bool Connected() const { return connected_; }
    bool ScenesPage() const { return padMode_ == 2; }
    int KnobPage() const { return knobPage_; }
    bool EqMode() const { return eqOn_; }
    // MIDI LEARN (app/MidiMap.h): the knob page a learned knob belongs to; -1 = the knobs are never learned now (the EQ, Shift held)
    int KnobLayer() const { return (eqOn_ || arpOn_ || lfoOn_ || songOn_ || SeqPage() || CustomPage() != nullptr) ? -1 : knobPage_; }
    // The person's knob pages (approved mockup launchkey_knob_layout, sem 2026-12-09): a layout chosen in MIDI Map > KNOB PAGES =
    // FUNC goes round its pages (top to bottom, hidden ones skipped) for the selected instrument's group; STANDARD = nullptr.
    static int LayoutGroup(int track) {
        const lk::KnobOwner o = lk::OwnerOf(std::clamp(track, 0, kNumTracks - 1));
        return o == lk::KnobOwner::Drum ? 1 : o == lk::KnobOwner::Sampler ? 2 : 0;
    }
    // The ring of the person's knob pages for instrument `track`: a page of ARP knobs only is the chord's (the app's arpeggiator is
    // the CHORD's PLAY layer), so the other synths skip it (sem, 2026-12-09).
    static std::vector<int> KnobRing(const lklayout::Layout& l, int track) {
        const int g = LayoutGroup(track);
        std::vector<int> ring = lklayout::Ring(l, g);
        if (g != 0 || IsChordTrackIndex(std::clamp(track, 0, kNumTracks - 1))) return ring;
        const auto& pages = l.groups[0];
        ring.erase(std::remove_if(ring.begin(), ring.end(), [&](int i) {
            bool arp = false, other = false;
            for (const lklayout::Cell& c : pages[static_cast<size_t>(i)].cells) { if (c.slot < 0) continue; if (lk::IsArpSlot(c.slot)) arp = true; else other = true; }
            return arp && !other;
        }), ring.end());
        return ring;
    }
    // FUNC's own ring of the chosen layout (sem 2026-12-10): the group's FUNC pages; empty = FUNC goes round like ▼.
    std::vector<int> FuncRingNow() const {
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        return l == nullptr ? std::vector<int>{} : lklayout::FuncRing(*l, LayoutGroup(track_));
    }
    const lklayout::Page* FuncPageNow() const {
        if (funcIdx_ < 0) return nullptr;
        const std::vector<int> r = FuncRingNow();
        if (r.empty()) return nullptr;
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        return &l->groups[static_cast<size_t>(LayoutGroup(track_))][static_cast<size_t>(r[static_cast<size_t>(std::min(funcIdx_, static_cast<int>(r.size()) - 1))])];
    }
    bool FuncOn() const { return FuncPageNow() != nullptr; }
    // ---- the SAMPLES browser (app/LaunchkeyBrowse.h) ----
    bool BrowseOn() const { return lkbrowse::G().open || browseWant_; }
    void OpenBrowse(AppState& app, double now) {
        const int t = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const lk::KnobOwner o = lk::OwnerOf(t);
        if (o == lk::KnobOwner::Drum) app.OpenLibrary(AppState::LibTarget::Drum);
        else if (o == lk::KnobOwner::Sampler) app.OpenLibrary(AppState::LibTarget::Sampler, -1, AppState::kTargetSampler);
        else if (app.EditedPatch(o == lk::KnobOwner::Chord, t - kNumDrumTracks).engineType == SynthEngineType::Sample)
            app.OpenLibrary(AppState::LibTarget::Sampler, -1, AppState::SampleTargetOfTrack(t));
        else { app.SetStatus("LAUNCHKEY SAMPLES: THIS SYNTH PLAYS NO SAMPLE (ENGINE > SAMPLE FIRST, OR PICK A DRUM / THE SAMPLER)"); TempScreen("NO SAMPLES", "ENGINE: NOT SAMPLE", now); return; }
        browseWant_ = true; browseAt_ = now; browseAcc_.fill(0);
        app.SetStatus("LAUNCHKEY SAMPLES: KNOB 1 FILES, 2 TYPE, 3 SOURCE. PADS: HEAR, AUTO, TAKE, FAVOURITE; TOP 8 OR > CLOSES");
    }
    // The SAMPLES page of knobs in use (KNOB PAGES group SAMPLES; ▲ / ▼ go round its pages), nullptr = the program's own.
    const lklayout::Page* BrowsePage() const {
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        if (l == nullptr) return nullptr;
        const std::vector<int> ring = lklayout::Ring(*l, 3);
        if (ring.empty()) return nullptr;
        return &l->groups[3][static_cast<size_t>(ring[static_cast<size_t>(std::clamp(browsePage_, 0, static_cast<int>(ring.size()) - 1))])];
    }
    int BrowseSlotFor(int knob) const {
        if (knob < 0 || knob >= lklayout::kKnobs) return -1;
        if (const lklayout::Page* p = BrowsePage()) return p->cells[static_cast<size_t>(knob)].slot;
        static const std::vector<lklayout::Page> own = lklayout::StandardPages(3);
        return own[0].cells[static_cast<size_t>(knob)].slot;
    }
    // The SAMPLES page's pad `pad` (PAD PAGES: the person's SAMPLES page, else the program's own).
    lklayout::Pad BrowsePad(int pad) const {
        static const lklayout::PadPage own = lklayout::StandardSamplesPage();
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        const lklayout::PadPage* pp = l != nullptr ? lklayout::SamplesPage(l->padPages) : nullptr;
        return (pp != nullptr ? *pp : own).pads[static_cast<size_t>(std::clamp(pad, 0, lklayout::kPads - 1))];
    }
    // A knob or pad while the browser is open: true = taken. The SAMPLES page's other knobs (MODE, ROOT ...) go the usual way
    // (SlotFor gives the SAMPLES page's slots): their picture shows for a moment, then the list comes back.
    bool BrowseMessage(AppState& app, const MidiMsg& m, double now) {
        lkbrowse::Bridge& lb = lkbrowse::G();
        const int type = m.Type();
        if (type == 0xB0 && m.d2 > 0 && (m.d1 == lk::kKnobPageDownCc || m.d1 == lk::kKnobPageUpCc)) {   // ▲ / ▼: the SAMPLES knob pages
            const lklayout::Layout* l = lklayout::G().layouts.Cur();
            const int n = l != nullptr ? static_cast<int>(lklayout::Ring(*l, 3).size()) : 0;
            if (n > 1) {
                browsePage_ = ((browsePage_ + (m.d1 == lk::kKnobPageDownCc ? 1 : -1)) % n + n) % n;
                if (const lklayout::Page* bp = BrowsePage()) app.SetStatus("LAUNCHKEY SAMPLES KNOBS: " + bp->name);
            }
            return true;
        }
        if (type == 0xB0 && m.d1 >= lk::kKnobCc0 && m.d1 < lk::kKnobCc0 + 8) {
            const int knob = m.d1 - lk::kKnobCc0, delta = static_cast<int>(m.d2) - 64;
            const int slot = BrowseSlotFor(knob);
            if (slot < 0) return true;
            if (!lk::IsBrowseSlot(slot)) return false;   // MODE, ROOT, START ... : the usual knob path
            const int i = slot - lk::kMoreSlot0;
            if (i == lk::kMoreBrFiles) { lb.move += delta; return true; }   // one file per detent
            int& acc = browseAcc_[static_cast<size_t>(knob)];               // TYPE / SOURCE: one step per 3 detents
            acc += delta;
            int& ask = i == lk::kMoreBrType ? lb.type : lb.source;
            while (acc >= 3) { ask += 1; acc -= 3; }
            while (acc <= -3) { ask -= 1; acc += 3; }
            return true;
        }
        if ((type == 0x90 || type == 0x80) && PadOf(m.d1) >= 0) {
            if (type == 0x90 && m.d2 > 0) RunBrowsePad(app, BrowsePad(PadOf(m.d1)), now);
            return true;
        }
        return false;
    }
    void RunBrowsePad(AppState& app, const lklayout::Pad& p, double now) {
        using K = lklayout::PadKind;
        lkbrowse::Bridge& lb = lkbrowse::G();
        switch (p.kind) {
            case K::None: return;
            case K::BrowseHear: lb.hear = true; return;
            case K::BrowseAuto: lb.autoHear = true; return;
            case K::BrowseTake: lb.take = true; browseWant_ = false; return;
            case K::BrowseFav: lb.fav = true; return;
            case K::BrowseClose: lb.close = true; browseWant_ = false; return;
            default: RunPad(app, p, now); return;   // SLICES, FIT TO, LAY OUT and any other job the person put there
        }
    }
    // SLICES / FIT TO / LAY OUT (a pad on any page): like the SAMPLE tab's cells, on the selected instrument's sample. Its picture for a
    // moment (over the browser's list while it is open). Under the scene lock.
    void SamplePad(AppState& app, lklayout::PadKind kind, double now) {
        using K = lklayout::PadKind;
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const int tgt = lk::SampleTgtOf(app, track);
        const char* what = kind == K::Slices ? "SLICES" : kind == K::FitTo ? "FIT TO" : "LAY OUT";
        if (tgt < -1) { app.SetStatus(std::string("LAUNCHKEY ") + what + (tgt == -3 ? ": A DRUM SAMPLE HAS NO SLICES (THE SAMPLER / A SAMPLE ENGINE DOES)" : ": THIS SYNTH PLAYS NO SAMPLE (ENGINE > SAMPLE)")); return; }
        SamplerPatch sp = app.GetSampleTarget(tgt);
        lk::Bitmap bm;
        std::string value;
        if (kind == K::Slices) {   // SLICES mode first, then 4 -> 8 -> 16 -> 32 -> HITS (the marks found if there are none)
            app.PushUndo();
            static const int kSl[5] = {4, 8, 16, 32, 0};
            if (sp.mode != 1) sp.mode = 1;
            else { int cur = 1; for (int i = 0; i < 5; ++i) if (kSl[i] == sp.slices) cur = i; sp.slices = static_cast<uint8_t>(kSl[(cur + 1) % 5]); }
            app.PutSampleTarget(tgt, sp);
            if (sp.slices == 0 && sp.markCount == 0) { app.SetStatus(app.FindSliceHits(0.5f, tgt)); sp = app.GetSampleTarget(tgt); }
            else app.SetStatus("LAUNCHKEY SLICES: " + (sp.slices ? std::to_string(sp.slices) : std::string("HITS")));
            value = sp.slices ? std::to_string(sp.slices) : "HITS " + std::to_string(static_cast<int>(sp.markCount));
            lk::DrawHeader(bm, "SLICES", value);
            lk::DrawSlicesPic(bm, sp.slices, sp.markCount);
        } else if (kind == K::FitTo) {   // OFF -> AUTO -> 1 -> 2 -> 4 -> 8 bars (SLICES / LOOP only)
            if (sp.mode == 0) { app.SetStatus("LAUNCHKEY FIT TO: ONLY FOR SLICES OR LOOP (MODE)"); return; }
            app.PushUndo();
            static const int kBars[6] = {-1, 0, 1, 2, 4, 8};
            int cur = 0; for (int i = 0; i < 6; ++i) if (kBars[i] == sp.fitBars) cur = i;
            if (sp.fitBars > 8) cur = 5;
            sp.fitBars = static_cast<int8_t>(kBars[(cur + 1) % 6]);
            app.PutSampleTarget(tgt, sp);
            value = sp.fitBars < 0 ? "OFF" : sp.fitBars == 0 ? "AUTO" : std::to_string(sp.fitBars) + (sp.fitBars > 1 ? " BARS" : " BAR");
            app.SetStatus("LAUNCHKEY FIT TO: " + value);
            lk::DrawHeader(bm, "FIT TO", value);
            lk::DrawFitPic(bm, sp.fitBars);
        } else {   // LAY OUT > STEPS (the panel's: undo inside)
            if (sp.mode != 1) { app.SetStatus("LAUNCHKEY LAY OUT: SLICES MODE FIRST (MODE KNOB OR THE SLICES PAD)"); return; }
            app.SetStatus(app.LayoutSamplerSlices(tgt));
            const Pattern& pat = app.CurrentPattern();
            const int dest = tgt < 0 ? kSamplerTrackIndex : std::min(kNumTracks - 1, kNumDrumTracks + tgt);
            const int len = TrackLoopSteps(pat.tracks[static_cast<size_t>(dest)], pat);
            value = std::to_string(len) + " STEPS";
            lk::DrawHeader(bm, "LAY OUT", value);
            lk::DrawLengthPic(bm, len);
        }
        midimap::G().wantPanelTab = "OSC / LFO"; app.detailOpen = true;   // the DAW shows it (its SAMPLE tab)
        Out(lk::BitmapMessage(0x20, bm));
        picAt_ = now;
        browseHoldUntil_ = now + kBrowseHold;   // the browser's list waits a moment
        heldTrack_ = track; holdUntil_ = now + kBrowseHold;
    }
    // Its screen and pad lights (Update, while it is open).
    void UpdateBrowse(AppState& app, double now) {
        const lkbrowse::Bridge& lb = lkbrowse::G();
        if (lb.open) browseWant_ = false;
        else if (browseWant_ && now - browseAt_ > 1.0) browseWant_ = false;   // the window never opened
        if (picKnob_ >= 0 && now - picAt_ >= kPicGap) {   // a SAMPLES knob (MODE, ROOT ...): its picture, then the list again
            lk::Bitmap kb;
            lk::NameOverride() = CellName(picKnob_);
            const bool drawn = lk::KnobPicture(app, picTrack_, picKnob_, kb);
            lk::NameOverride().clear();
            if (drawn) { Out(lk::BitmapMessage(0x20, kb)); picAt_ = now; browseHoldUntil_ = now + kBrowseHold; }
            picKnob_ = -1;
        }
        if (browseHoldUntil_ > 0.0 && now >= browseHoldUntil_) { browseHoldUntil_ = -1.0; browseSent_ = -1; }   // the list comes back
        if (lb.version != browseSent_ && browseHoldUntil_ < 0.0 && now - picAt_ >= kPicGap) {
            browseSent_ = lb.version;
            lk::Bitmap bm;
            lk::DrawBrowserPic(bm, lb.who.empty() ? std::string("SAMPLES") : "SAMPLES " + lb.who, lb.where, lb.rows, lb.favRows, lb.selRow, lb.peaks);
            Out(lk::BitmapMessage(0x20, bm));
            picAt_ = now;
        }
        const int sel = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        for (int i = 0; i < 16; ++i) {   // the SAMPLES page's jobs (the person's colours, else the program's)
            const int note = i < 8 ? lk::kPadTop0 + i : lk::kPadLow0 + i - 8;
            int col = lk::kOff; bool flash = false;
            PadLight(app, BrowsePad(i), sel, col, flash);
            Light(i, note, col, flash);
        }
        browseShown_ = true;
    }
    // The page now on the knobs, in the status line (and on the screen when the overview is off).
    void TellPage(AppState& app, double now) {
        const lklayout::Page* p = CustomPage();
        if (p == nullptr) return;
        app.SetStatus("LAUNCHKEY KNOBS " + p->name + (funcIdx_ >= 0 ? std::string(" (FUNC PAGE). FUNC = NEXT, ARROWS = BACK") : std::string(". ARROWS = OTHER PAGES")));
        if (!overviewOn_) TempScreen(p->name, funcIdx_ >= 0 ? std::string("FUNC") : std::string(), now);
    }
    const lklayout::Page* CustomPage() const {
        if (const lklayout::Page* fp = FuncPageNow()) return fp;
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        if (l == nullptr) return nullptr;
        const int g = LayoutGroup(track_);
        const std::vector<int> ring = KnobRing(*l, track_);
        if (ring.empty()) return nullptr;   // every page hidden: the program's own ring
        return &l->groups[static_cast<size_t>(g)][static_cast<size_t>(ring[static_cast<size_t>(std::clamp(custom_, 0, static_cast<int>(ring.size()) - 1))])];
    }
    int CustomIndex() const { return custom_; }
    // The selected instrument; another group of instruments (synth -> drum) starts at its first page (review of #126).
    void FollowTrack(const AppState& app) {
        track_ = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const int g = LayoutGroup(track_);
        if (g != layoutGroup_) { layoutGroup_ = g; custom_ = 0; funcIdx_ = -1; }
        SyncPads();
    }
    // The person's pad pages (approved mockup launchkey_pad_layout, sem 2026-12-09): a layout with pad pages = ▲ / ▼ go round
    // them (top to bottom, hidden ones skipped); nullptr = the program's own pad pages. Pad mode 4 = a page of jobs, a SEQ page = 3.
    const lklayout::PadPage* CustomPadPage() const {
        const lklayout::Layout* l = lklayout::G().layouts.Cur();
        if (l == nullptr || l->padPages.empty()) return nullptr;
        const std::vector<int> ring = lklayout::PadRing(l->padPages);
        if (ring.empty()) return nullptr;
        return &l->padPages[static_cast<size_t>(ring[static_cast<size_t>(std::clamp(customPad_, 0, static_cast<int>(ring.size()) - 1))])];
    }
    int CustomPadIndex() const { return customPad_; }
    bool CustomPads() const { return padMode_ == 4; }
    // The pad mode follows the chosen layout (a layout picked or edited in the window, or STANDARD again).
    void SyncPads() {
        if (const lklayout::PadPage* pp = CustomPadPage()) {
            const int want = pp->seq ? 3 : 4;
            if (!padsCustom_) { padsCustom_ = true; customPad_ = 0; pp = CustomPadPage(); }
            const int w = pp != nullptr && pp->seq ? 3 : want;
            if (padMode_ != w) { padMode_ = w; seqHeld_ = -1; browse_.kind = 0; restText_.clear(); overviewSent_.clear(); }
        } else if (padsCustom_) {
            padsCustom_ = false; customPad_ = 0;
            padMode_ = 0; seqHeld_ = -1; restText_.clear(); overviewSent_.clear();   // the program's own pads, from the first page
        }
    }
    // The person's name of knob slot `slot` on the page in use ("" = none).
    // The page in use first; else the same job on another page of the group (the Arp button's knobs: the names the person gave them
    // on their ARP page, sem 2026-12-09).
    std::string CellName(int slot) const {
        if (slot < 0) return std::string();
        if (BrowseOn()) {   // the SAMPLES page's names
            if (const lklayout::Page* bp = BrowsePage()) for (const lklayout::Cell& c : bp->cells) if (c.slot == slot && !c.name.empty()) return c.name;
            return std::string();
        }
        if (const lklayout::Page* p = CustomPage())
            for (const lklayout::Cell& c : p->cells) if (c.slot == slot && !c.name.empty()) return c.name;
        if (const lklayout::Layout* l = lklayout::G().layouts.Cur())
            for (const lklayout::Page& pg : l->groups[static_cast<size_t>(LayoutGroup(track_))])
                for (const lklayout::Cell& c : pg.cells) if (c.slot == slot && !c.name.empty()) return c.name;
        return std::string();
    }
    bool SeqPage() const { return padMode_ == 3; }   // the pad arrow down three times: the step sequencer
    bool SeqTrackKnobs() const { return seqFunc_; }  // FUNC on SEQ: the knobs are the instrument's HUMANIZE, SWING, LENGTH
    int SeqPageIndex() const { return seqPage_; }
    int SeqSelected() const { return seqSel_; }
    int SeqHumanize() const { return hum_.pct; }
    bool LfoPage() const { return lfoOn_; }
    bool SongPage() const { return songOn_; }
    // The 4-knob mode (sem 2026-12-21): knobs 1-4 turn a half of the page in use, knob 8 the volume. Not on the SEQ pads (their 8
    // step knobs stay) or in the SAMPLES browser.
    bool Four() const { return lklayout::G().layouts.fourKnobs && !SeqPage() && !BrowseOn(); }
    // The page's knobs 5-8 have a job (else it is one half only).
    bool SecondHalf(AppState& app) const {
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        for (int i = 4; i < 8; ++i) { const int sl = SlotFor(i); if (sl >= 0 && lk::ReadKnob(app, track, sl).active) return true; }
        return false;
    }
    int Half(AppState& app) const { return half_ == 1 && SecondHalf(app) ? 1 : 0; }   // another instrument may have no second half
    int HalfIndex() const { return half_; }
    // MIDI LEARN in the 4-knob mode: the knob of the page it stands for (knob 1 on the second half = 5), -1 = none (5-8).
    int LearnKnob(int raw) const { return !Four() ? raw : raw >= 0 && raw < 4 ? raw + 4 * half_ : -1; }
    // WORKFLOW LOG: where the Launchkey is now (pad page, knob page and half, the selected instrument). Under the scene lock.
    std::string WorkflowWhere(AppState& app) const {
        static const char* kPads[4] = {"INSTRUMENTS", "LIVE", "SCENES", "SEQ"};
        const lklayout::PadPage* pp = CustomPadPage();
        const std::string pads = BrowseOn() ? std::string("SAMPLES") : pp != nullptr ? pp->name : std::string(kPads[std::clamp(padMode_, 0, 3)]);
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        std::string knobs = SeqPage() ? std::string(seqFunc_ ? "SEQ TRACK" : "SEQ STEP") : PageName();
        if (Four() && SecondHalf(app)) knobs += " " + std::to_string(Half(app) + 1) + "/2";
        if (funcIdx_ >= 0) knobs += " (FUNC)";
        return "PADS=" + pads + " KNOBS=" + knobs + " SEL=" + lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)]));
    }
    // WORKFLOW LOG: the words for a message from the DAW port ("" = not written: releases, knob detents go apart).
    static std::string WorkflowWhat(const MidiMsg& m) {
        const int type = m.Type();
        if ((type == 0x90) && m.d2 > 0 && PadOf(m.d1) >= 0) { const int p = PadOf(m.d1); return std::string(p < 8 ? "PAD TOP " : "PAD LOW ") + std::to_string(p % 8 + 1); }
        if (type != 0xB0 || m.d2 == 0) return std::string();
        switch (m.d1) {
            case lk::kFunctionCc: return "FUNC";
            case lk::kKnobPageUpCc: return "KNOB PAGE UP";
            case lk::kKnobPageDownCc: return "KNOB PAGE DOWN";
            case lk::kPageUpCc: return "PAD PAGE UP";
            case lk::kPageDownCc: return "PAD PAGE DOWN";
            case lk::kTrackLeftCc: return "TRACK LEFT";
            case lk::kTrackRightCc: return "TRACK RIGHT";
            case lk::kPlayCc: return "PLAY";
            case lk::kRecCc: return "REC";
            case lk::kBrowseCc: return "SAMPLES ARROW";
            case lk::kArpCc: return "ARP";
            case lk::kShiftCc: return std::string();
            default: break;
        }
        if (m.d1 >= lk::kKnobCc0 && m.d1 < lk::kKnobCc0 + 8) return std::string();
        char b[16]; std::snprintf(b, sizeof b, "CC %d", m.d1);
        return b;
    }
    std::string PageName() const {
        const lklayout::Page* cp = arpOn_ ? nullptr : CustomPage();
        return cp != nullptr ? cp->name : arpOn_ ? "ARP" : songOn_ ? "SONG" : lfoOn_ ? "LFO" : eqOn_ ? "EQ" : knobPage_ ? "KNOBS 2" : "KNOBS 1";
    }
    void HalfChanged(AppState& app, double now) {
        DropPicture();
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        std::string names;
        for (int i = 0; i < 4; ++i) {
            const int sl = SlotFor(i + 4 * half_);
            const lk::Knob kn = sl >= 0 ? lk::ReadKnob(app, track, sl) : lk::Knob{};
            names += (i ? ", " : "") + (kn.active ? lk::Upper(kn.name) : std::string("-"));
        }
        app.SetStatus("LAUNCHKEY KNOBS " + PageName() + " " + std::to_string(half_ + 1) + "/2: " + names + ". KNOB 8 = VOLUME");
        if (!overviewOn_) TempScreen(PageName() + " " + std::to_string(half_ + 1) + "/2", names.substr(0, 21), now);
    }
    // Knob 0-7 -> its slot on the page in use (-1 = free): ARP, SONG, LFO, EQ, knobs 1 / 2.
    int SlotFor(int knob) const {
        if (BrowseOn()) return BrowseSlotFor(knob);   // the SAMPLES page's knobs while the browser is open
        if (arpOn_) return knob < lk::kArpKnobs ? lk::kArpSlot0 + knob : knob == lk::kArpKnobs ? lk::kArpStepsSlot : knob == lk::kArpKnobs + 1 ? lk::kArpRotateSlot : -1;   // the Arp button wins over the person's pages; knob 7 = STEPS, 8 = ROTATE
        if (const lklayout::Page* p = CustomPage()) return knob >= 0 && knob < lklayout::kKnobs ? p->cells[static_cast<size_t>(knob)].slot : -1;
        if (songOn_) return knob < lk::kSongKnobs ? lk::kSongSlot0 + knob : -1;
        if (lfoOn_) return knob < 2 ? lk::kLfoSlot0 + knob : lk::kLfoXSlot0 + knob - 2;
        if (eqOn_) return lk::kEqSlot0 + knob;
        return knob + 8 * knobPage_;
    }
    bool ArpOn() const { return arpOn_; }
    // MIDI LEARN part 2: the pad page a learned pad belongs to (0 instruments, 1 LIVE mutes, 2 scenes + chords)
    int PadLayer() const { return padMode_; }
    // The pad (0-7 top, 8-15 bottom) of a DAW-port note, -1 = not a pad.
    static int PadOf(int note) {
        return (note >= lk::kPadTop0 && note < lk::kPadTop0 + 8) ? note - lk::kPadTop0 : (note >= lk::kPadLow0 && note < lk::kPadLow0 + 8) ? 8 + note - lk::kPadLow0 : -1;
    }
    // The words the screen editor fills in ({INSTRUMENT}, {BPM}, ...; LaunchkeyScreens.h TokenNames order). Under the scene lock.
    static lkscreens::Tokens Tokens(AppState& app) {
        lkscreens::Tokens t;
        const Sequencer& sq = app.sequencer;
        const bool playing = sq.IsPlaying();
        const int tr = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const Pattern& pat = app.CurrentPattern();
        t.v[0] = lk::TrackName(pat.tracks[static_cast<size_t>(tr)]);
        const lk::KnobOwner o = lk::OwnerOf(tr);
        if (o == lk::KnobOwner::Synth || o == lk::KnobOwner::Chord) t.v[1] = lk::EngineShort(app.EditedPatch(o == lk::KnobOwner::Chord, tr - kNumDrumTracks).engineType);
        const int scene = std::clamp(AppState::IsBrickSlot(app.project.currentPattern) ? app.project.liveScene : app.project.currentPattern, 0, kNumLiveScenes - 1);
        const int shown = playing ? std::clamp(sq.PlayPatternIndex(), 0, kNumPatterns - 1) : scene;
        char b[32];
        std::snprintf(b, sizeof b, "%02d", shown + 1); t.v[2] = b;
        t.v[3] = pat.name;
        std::string sc = kScaleNames[std::clamp(app.project.randomizerScale, 0, kNumScales - 1)];
        if (const size_t par = sc.find(" ("); par != std::string::npos) sc.resize(par);
        t.v[4] = std::string(kKeyNames[std::clamp(app.project.randomizerKeyRoot, 0, kNumKeys - 1)]) + " " + sc;
        std::snprintf(b, sizeof b, "%d", static_cast<int>(std::lround(playing ? sq.PlayBpm() : pat.bpm))); t.v[5] = b;
        if (playing) {
            const int spb = std::max(1, ClampGrid(app.project.patterns[static_cast<size_t>(shown)].stepsPerBeat));
            const int tick = std::max(0, sq.GlobalTick());
            std::snprintf(b, sizeof b, "%d.%d", 1 + tick / (4 * spb) % 1000, 1 + (tick / spb) % 4); t.v[6] = b;
        } else {
            t.v[6] = "-";
        }
        t.v[7] = playing ? "PLAY" : "STOP";
        t.v[8] = FillName(app);
        t.v[9] = RiserName(app);
        int muted = 0;
        { AppState::ArmScope arm(app, app.ArmedScene()); for (int i = 0; i < kNumTracks; ++i) if (app.SwMuted(-1, i)) ++muted; }
        t.v[10] = std::to_string(muted);
        t.v[11] = app.project.ChordBankOn(app.chordLane) ? std::to_string(std::clamp(sq.ChordSceneCur(app.chordLane), 0, kNumChordScenes - 1) + 1) : std::string("-");
        return t;
    }
    // What pad `pad` of pad page `layer` does on its own (Settings > MIDI Map...). Reads track names: under the scene lock.
    static std::string PadDefault(AppState& app, int layer, int pad) {
        const int t = lk::PadTrack(pad);
        const auto name = [&](int tr) { return lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(tr)]); };
        char b[32];
        if (layer == 2) { std::snprintf(b, sizeof b, pad < 8 ? "Scene %02d" : "Chords %d", pad < 8 ? pad + 1 : pad - 7); return b; }
        if (layer == 1) {
            if (t >= 0) return "Mute " + name(t);
            return pad == 6 ? "Next fill" : pad == 7 ? "FILL" : pad == 14 ? "Next riser" : pad == 15 ? "RISER" : "-";
        }
        if (pad == lk::kBrowseListPad) return "Preset list (> loads)";
        if (pad == lk::kBrowseItemPad) return "Next sound (> loads)";
        return t >= 0 ? "Select " + name(t) : "-";
    }
    bool MuteMode() const { return padMode_ == 1; }    // the pad arrow down once: the pads are the LIVE mutes, fill and riser

    // The pitch strip (14-bit pitch bend from the keys port, 0..16383): the LIVE filter (the XY pad's HPF / LPF), the middle = off,
    // down = low-pass, up = high-pass (the person's map of 2026-12-07). Screen thread.
    static void Pitch(AppState& app, int value14) {
        const int v = std::clamp(value14, 0, 16383) - 8192;
        const float amt = std::fabs(static_cast<float>(v)) / (v < 0 ? 8192.0f : 8191.0f);
        const float a = amt < 0.02f ? 0.0f : std::min(1.0f, amt);   // a small dead zone round the middle
        app.SetMasterLpfAmount(v < 0 ? a : 0.0f);
        app.SetMasterHpfAmount(v > 0 ? a : 0.0f);
    }

    // One message from the DAW port. Screen thread; takes the scene lock itself.
    void Handle(const MidiMsg& m, AppState& app, double now) {
        SceneLock lock(app.sequencer.PatternMutex(), "LAUNCHKEY");
        FollowTrack(app);
        const int type = m.Type();
        if (BrowseOn() && BrowseMessage(app, m, now)) return;   // the SAMPLES browser: its knobs and pads while it is open
        if (type == 0xB0 && m.d1 >= lk::kKnobCc0 && m.d1 < lk::kKnobCc0 + 8) {
            const int phys = m.d1 - lk::kKnobCc0;   // the knob turned (its own display on the device)
            int knob = phys;
            const int delta = static_cast<int>(m.d2) - 64;
            if (SeqPage()) { SeqKnob(app, knob, delta, now); return; }   // the step sequencer's own knobs
            const bool vol = Four() && knob == 7;   // 4-knob mode: knob 8 = the volume, 5-7 nothing, 1-4 = the half in use
            if (Four() && !vol) { if (knob >= 4) return; knob += 4 * Half(app); }
            // the slot: the second page = 8..15, the EQ = 16..23; Shift + knob 3 / 4 = LFO RATE / DEPTH (24, 25)
            const int k = vol ? lk::kVolumeSlot : SlotFor(knob);
            if (k < 0) return;   // ARP: knobs 7 / 8 are free; SONG: 5-8
            const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            if (delta == 0) return;
            knobAt_ = now;
            peekUntil_ = -1.0;   // the knob's own picture, then the pad page's screen
            const lk::Knob before = lk::ReadKnob(app, track, k);
            if (before.active) {
                if (!lk::IsProjectSlot(k) && !lk::IsEuclidSlot(k) && !lk::IsSceneLenSlot(k) && !lk::IsBrowseSlot(k) && (track != undoTrack_ || now - undoAt_ > 0.8)) app.PushUndo();   // one undo step per knob gesture, also when several knobs turn together (a step per message clicked the sound); master / FX: their own sound step
                undoTrack_ = track; undoAt_ = now;
                if (lk::IsArpSlot(k)) TurnArp(app, lk::ArpIndex(k), delta);
                else if (lk::IsListSlot(k)) {   // SHAPE, TARGET, KEY, SCALE, DELAY TIME, UNISON: one entry per 3 detents, like the ARP lists
                    if (k != listSlot_) { listSlot_ = k; listAcc_ = 0; }
                    listAcc_ += delta;
                    if (std::abs(listAcc_) >= 3) { lk::TurnKnob(app, track, k, listAcc_); listAcc_ = 0; }
                } else lk::TurnKnob(app, track, k, delta);
            }
            if (before.active && !lk::IsArpSlot(k) && *lk::PanelTabFor(lk::OwnerOf(track), k)) { midimap::G().wantPanelTab = lk::PanelTabFor(lk::OwnerOf(track), k); app.detailOpen = true; }   // its tab comes up in the DAW
            if (before.active) ShowInDaw(app, k);   // the DAW shows the change too (sem 2026-12-11: «екран має відповідати»)
            lk::NameOverride() = CellName(k);   // the person's name of this knob on their page
            const bool pic = lk::HasPicture(app, track, k);
            resendKnob_ = -1;   // a new turn: no repeat of an older picture (this knob's own picture sets it again)
            // A knob with a picture: no knob screen over it (the picture's top line has the value); the person's Mac test of
            // 2026-12-07: the picture stays until a knob of another group draws its own.
            ShowKnob(lk::ReadKnob(app, track, k), phys, !pic, k, track);
            lk::NameOverride().clear();
            if (pic) { picKnob_ = k; picTrack_ = track; }   // its picture goes out with the next Update
            return;
        }
        if (type == 0xB0 && m.d1 == lk::kArpCc) {
            // Whether the button reports its state (127 on / 0 off) or a press (127, then 0 at release) is unchecked on a Mini: a 0
            // soon after the 127 is a release (the button is momentary from then on, and each press toggles).
            if (m.d2 > 0) { if (!arpOn_) SetArp(app, true, now); else if (arpMomentary_) SetArp(app, false, now); arpOnAt_ = now; }
            else if (now - arpOnAt_ < 0.4) arpMomentary_ = true;
            else if (arpOn_ && !arpMomentary_) SetArp(app, false, now);
            return;
        }
        // Mac test of 2026-12-08: Shift + knob 3 / 4 (LFO RATE / DEPTH) did nothing on a Mini (the firmware keeps Shift), so Shift no
        // longer changes the knobs; the LFO slots stay for the screen editor and MIDI LEARN.
        if (type == 0xB0 && m.d1 == lk::kShiftCc) return;
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kBrowseCc && !backStep_) {   // ▶ above FUNC: the SAMPLES browser on / off
            if (BrowseOn()) { lkbrowse::G().close = true; browseWant_ = false; } else OpenBrowse(app, now);
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kBrowseCc && backStep_) {   // ▲ beside the knobs (only from there): the knob pages the other way round
            MidiMsg f = m; f.d1 = static_cast<uint8_t>(lk::kFunctionCc);
            if (SeqPage()) { Handle(f, app, now); return; }   // SEQ: the same two knob sets
            if (Four() && !halfLock_) {   // 4 knobs: the first half of this page, else the page before at its last half
                if (Half(app) == 1) { half_ = 0; HalfChanged(app, now); return; }
                halfLock_ = true; Handle(m, app, now); halfLock_ = false;
                half_ = SecondHalf(app) ? 1 : 0;
                if (half_ == 1) HalfChanged(app, now);
                return;
            }
            if (funcIdx_ >= 0) { funcIdx_ = -1; DropPicture(); TellPage(app, now); return; }   // off FUNC's pages: back on the page it left
            const bool was = arrowStep_; arrowStep_ = true;
            struct Back { bool& r; bool w; ~Back() { r = w; } } back{arrowStep_, was};
            const int cur = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            int n = 4 + (lk::OwnerOf(cur) != lk::KnobOwner::Drum ? 1 : 0) + (IsChordTrackIndex(cur) ? 1 : 0);   // 1, 2, EQ, (LFO), (ARP), SONG
            if (const lklayout::Layout* l = lklayout::G().layouts.Cur(); l != nullptr && !KnobRing(*l, cur).empty()) n = static_cast<int>(KnobRing(*l, cur).size());
            for (int i = 0; i < n - 1; ++i) Handle(f, app, now);   // one page back = the ring less one forward
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kFunctionCc && SeqPage()) {   // SEQ: the step's knobs <-> the instrument's
            seqFunc_ = !seqFunc_;
            seqAcc_.fill(0);
            app.SetStatus(seqFunc_ ? "LAUNCHKEY SEQ KNOBS: 1 HUMANIZE %, 2 SWING, 3 LENGTH OF THE INSTRUMENT. FUNC = THE STEP'S KNOBS"
                                   : "LAUNCHKEY SEQ KNOBS: 1 INSTRUMENT, 2 PAGE, 3 VEL, 4 GHOST / ACCENT, 5 RATCHET, 6 PROB, 7 COND, 8 TIE / SLIDE");
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kFunctionCc && Four()) {   // 4 knobs: knobs 5-8 of the page on 1-4 first, then the next page
            if (!halfLock_ && Half(app) == 0 && SecondHalf(app)) { half_ = 1; HalfChanged(app, now); return; }
            half_ = 0;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kFunctionCc && !arrowStep_ && !FuncRingNow().empty()) {
            // FUNC's own pages (sem 2026-12-10): the page of the arrows -> FUNC page 1 -> 2 -> .. -> the last -> back to the arrows' page
            if (arpOn_) SetArp(app, false, now);
            funcIdx_ = funcIdx_ + 1 >= static_cast<int>(FuncRingNow().size()) ? -1 : funcIdx_ + 1;
            DropPicture();
            TellPage(app, now);
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kFunctionCc) {
            // FUNC = the knob pages round and round (the person, 2026-12-07: the arrows beside the knobs send nothing on a Mini):
            // 1 FILTER RESO LEVEL PAN + envelope / sample -> 2 REVERB .. PAN DEPTH -> EQ of the selected instrument -> 1; on CHORD the
            // EQ goes on to ARP (Mac test of 2026-12-08: the Arp button starts the Launchkey's own arpeggiator, the app never hears it)
            // 2026-12-09 (approved mockup launchkey_lfo_live): EQ -> LFO (drums have none: straight on) -> ARP on CHORD -> SONG -> 1.
            const int cur = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            if (overviewOn_ && padMode_ != 0) peekUntil_ = now + kFuncPeek;   // LIVE / scenes pages: the knob page's picture, never text
            if (const lklayout::Layout* l = lklayout::G().layouts.Cur(); l != nullptr && !KnobRing(*l, cur).empty()) {
                // the person's pages: the next one down, round to the first
                if (arpOn_) SetArp(app, false, now);
                eqOn_ = lfoOn_ = songOn_ = false; knobPage_ = 0;
                const int n = static_cast<int>(KnobRing(*l, cur).size());
                custom_ = (std::clamp(custom_, 0, n - 1) + 1) % n;
                DropPicture();
                if (const lklayout::Page* p = CustomPage()) {
                    app.SetStatus("LAUNCHKEY KNOBS " + p->name + " (" + std::to_string(custom_ + 1) + " OF " + std::to_string(n) + ", " + l->name + "). FUNC = NEXT PAGE");
                    if (!overviewOn_) TempScreen(p->name, l->name, now);
                }
                return;
            }
            if (arpOn_) { SetArp(app, false, now); SetSong(app, true, now); return; }
            if (songOn_) { SetSong(app, false, now); knobPage_ = 1; SetKnobPage(app, 0, now); return; }
            if (lfoOn_) {
                lfoOn_ = false; DropPicture();
                if (IsChordTrackIndex(cur)) { SetArp(app, true, now); return; }
                SetSong(app, true, now); return;
            }
            if (eqOn_) {
                eqOn_ = false; DropPicture();
                if (lk::OwnerOf(cur) != lk::KnobOwner::Drum) { SetLfo(app, now); return; }
                SetSong(app, true, now); return;
            }
            if (knobPage_ == 0) { SetKnobPage(app, 1, now); midimap::G().wantPanelTab = "FX"; return; }   // the sends and inserts are there
            eqOn_ = true;
            midimap::G().wantPanelTab = "EQ";   // the EQ curve is there
            app.detailOpen = true;
            const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            const std::string name = lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)]));
            app.SetStatus("LAUNCHKEY KNOBS EQ (" + name + "): LOW CUT, LOW GAIN, LOW FREQ, MID GAIN, MID FREQ, Q, HIGH GAIN, HIGH FREQ. FUNC = " + std::string(lk::OwnerOf(track) == lk::KnobOwner::Drum ? "SONG" : "LFO"));
            DropPicture();
            if (!overviewOn_) { picKnob_ = lk::kEqSlot0; picTrack_ = track; }   // the EQ's curve at once, held while in the EQ (overview: its 8 knobs)
            return;
        }
        // The device's own knob modes (Mixer / Plugin / Sends / Transport): if its arrows switch them, the device reports the new mode on
        // CC 1Eh. We keep the knobs in Plugin mode (which sends CC 55h-5Ch) and take any other mode as "the other knob page".
        const bool modeReport = type == 0xB0 && m.d1 == lk::kKnobModeCc && m.d2 != lk::kKnobModePluginValue;
        if (modeReport) Out(lk::KnobModePlugin());
        if (type == 0xB0 && m.d2 > 0 && (m.d1 == lk::kKnobPageUpCc || m.d1 == lk::kKnobPageDownCc)) {
            // the arrows beside the knobs (sem 2026-12-10): ▼ = the next knob page (like FUNC and the pad arrows), ▲ = the one before
            const bool up = m.d1 == lk::kKnobPageUpCc;
            MidiMsg f = m; f.d1 = static_cast<uint8_t>(up ? lk::kBrowseCc : lk::kFunctionCc);
            if (funcIdx_ >= 0) { funcIdx_ = -1; DropPicture(); if (!up) { TellPage(app, now); return; } }   // off FUNC's pages: ▼ = back on the page it left
            const bool was = arrowStep_, wasBack = backStep_; arrowStep_ = true; backStep_ = up;
            Handle(f, app, now);
            arrowStep_ = was; backStep_ = wasBack;
            return;
        }
        if (modeReport) {   // the device's own knob mode changed: the other of knobs 1 / 2
            const int page = 1 - knobPage_;
            if (eqOn_ || lfoOn_ || songOn_) { eqOn_ = lfoOn_ = songOn_ = false; DropPicture(); knobPage_ = 1 - page; }   // out of the EQ / LFO / SONG onto the page asked for
            SetKnobPage(app, page, now);
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && (m.d1 == lk::kPageUpCc || m.d1 == lk::kPageDownCc) && CustomPadPage() != nullptr) {
            // the person's pad pages: the next one down (▼) / up (▲), round
            const lklayout::Layout* l = lklayout::G().layouts.Cur();
            const int n = static_cast<int>(lklayout::PadRing(l->padPages).size());
            ReleaseHolds(app, now);
            customPad_ = (std::clamp(customPad_, 0, n - 1) + (m.d1 == lk::kPageDownCc ? 1 : n - 1)) % n;
            const lklayout::PadPage* pp = CustomPadPage();
            padMode_ = pp->seq ? 3 : 4;
            browse_.kind = 0; seqHeld_ = -1;
            restText_.clear();
            DropPicture();
            app.SetStatus("LAUNCHKEY PADS " + pp->name + " (" + std::to_string(customPad_ + 1) + " OF " + std::to_string(n) + ", " + l->name + ")");
            if (!overviewOn_) TempScreen("PADS = " + pp->name, l->name, now);
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && (m.d1 == lk::kPageUpCc || m.d1 == lk::kPageDownCc)) {
            // The pad arrows = what the pads do (the person, 2026-12-07): instruments -> (down) the LIVE mutes, fill and riser -> (down)
            // scenes and chords; up goes back
            const int mode = (padMode_ + (m.d1 == lk::kPageDownCc ? 1 : 3)) % 4;   // a ring: SEQ below the scenes and above the instruments (sem, 2026-12-09)
            if (mode != padMode_) {
                padMode_ = mode;
                browse_.kind = 0;    // a waiting preset choice belongs to the instruments page
                restText_.clear();   // the screen at rest changes with the page
                DropPicture();       // and comes back over a held picture
                if (eqOn_ && !overviewOn_) { picKnob_ = lk::kEqSlot0; picTrack_ = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1); }   // the EQ's curve stays
                static const char* kStatus[4] = {"LAUNCHKEY PADS: INSTRUMENTS",
                                                 "LAUNCHKEY PADS: LIVE MUTES, TOP 7 = CHOOSE FILL, TOP 8 = FILL, LOW 7 = CHOOSE RISER, LOW 8 = RISER",
                                                 "LAUNCHKEY PADS: SCENES (TOP) AND CHORDS (BOTTOM)",
                                                 "LAUNCHKEY PADS: SEQ, 16 STEPS OF THE SELECTED INSTRUMENT. HOLD A PAD + A KEY = ITS NOTE. FUNC = HUMANIZE / SWING / LENGTH"};
                static const char* kScreen[4] = {"PADS = INSTRUMENTS", "PADS = LIVE MUTES", "PADS = SCN + CHORD", "PADS = SEQ"};
                seqHeld_ = -1;
                if (mode == 1 && app.activeTab != 2) app.uiTabRequest = 2;   // the LIVE mutes: the LIVE tab comes up in the DAW
                if (mode != 0) app.touchFollow = 2;   // touch: mutes, scenes and SEQ are on LIVE's step grid
                app.SetStatus(kStatus[mode]);
                // Every pad page has its own picture at rest: straight to it, no text screen (the person, 2026-12-09; SEQ too)
                if (!overviewOn_)
                    TempScreen(kScreen[mode], mode == 1 ? "7 CHOOSE  8 PLAY" : mode == 2 ? "TOP SCENES LOW CHORDS" : mode == 3 ? "PADS = STEPS" : "SELECT INSTRUMENT", now);
            }
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kPlayCc) { app.TransportToggle(); return; }   // like the PLAY button / Space
        // Rec = REC MIDI on / off (sem, 2026-12-09: the keys into the pattern; the set to a WAV stays on the app's REC)
        if (type == 0xB0 && m.d2 > 0 && m.d1 == lk::kRecCc) { ToggleRecMidi(app, now); return; }
        if (type == 0xB0 && m.d2 > 0 && browse_.kind != 0 && (m.d1 == lk::kTrackLeftCc || m.d1 == lk::kTrackRightCc)) {   // a choice waits
            if (m.d1 == lk::kTrackRightCc) ConfirmBrowse(app, now);   // > = take it
            else { browse_.kind = 0; app.SetStatus("LAUNCHKEY: CHOICE CANCELLED"); TempScreen("CANCELLED", "", now); }   // < = leave it
            return;
        }
        if (type == 0xB0 && m.d2 > 0 && (m.d1 == lk::kTrackLeftCc || m.d1 == lk::kTrackRightCc)) {
            const int dir = m.d1 == lk::kTrackRightCc ? 1 : -1;
            app.seqCursorTrack = kTrackOrder[(TrackDisplayPos(std::clamp(app.seqCursorTrack, 0, kNumTracks - 1)) + dir + kNumTracks) % kNumTracks];   // in the screen's order
            app.detailOpen = true;
            app.SetStatus("LAUNCHKEY: " + lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(app.seqCursorTrack)])));
            return;
        }
        if (SeqPage() && (type == 0x90 || type == 0x80) && PadOf(m.d1) >= 0) {   // SEQ: a pad = a step of the selected instrument
            const int pad = PadOf(m.d1), step = seqPage_ * 16 + pad;
            if (type == 0x80 || m.d2 == 0) { if (seqHeld_ == step) seqHeld_ = -1; return; }   // released
            const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            Pattern& pat = app.CurrentPattern();
            Track& t = app.StepTrack(pat, track);
            if (step >= lk::kSeqMaxStep || step >= TrackLoopSteps(t, pat)) return;   // past the instrument's length
            app.ToggleStep(track, step);
            Step& st = t.steps[static_cast<size_t>(step)];
            if (st.active && IsNoteTrackType(t.type) && lastKeyNote_ >= 0) st.note = static_cast<int8_t>(lastKeyNote_);   // the last key played
            seqSel_ = step; seqHeld_ = step;
            hum_.Forget();
            return;
        }
        if (CustomPads() && (type == 0x90 || type == 0x80) && PadOf(m.d1) >= 0) {   // the person's pad page: the pad's job
            const int pad = PadOf(m.d1);
            const bool press = type == 0x90 && m.d2 > 0;
            if (!press) {   // HOLD: off again at the release
                if (holdOn_[static_cast<size_t>(pad)]) { holdOn_[static_cast<size_t>(pad)] = false; if (PadOn(app, holdJob_[static_cast<size_t>(pad)])) RunPad(app, holdJob_[static_cast<size_t>(pad)], now); }
                return;
            }
            const lklayout::PadPage* pp = CustomPadPage();
            if (pp == nullptr) return;
            const lklayout::Pad job = pp->pads[static_cast<size_t>(pad)];
            if (job.hold && lklayout::PadCanHold(job.kind)) {
                if (!PadOn(app, job)) { RunPad(app, job, now); holdOn_[static_cast<size_t>(pad)] = true; holdJob_[static_cast<size_t>(pad)] = job; }
                return;
            }
            RunPad(app, job, now);
            return;
        }
        if (type == 0x90 && m.d2 > 0 && MuteMode()) {   // the pad arrow down once: the LIVE panel's mute bars, fill and riser
            const int pad = (m.d1 >= lk::kPadTop0 && m.d1 < lk::kPadTop0 + 8) ? m.d1 - lk::kPadTop0 : (m.d1 >= lk::kPadLow0 && m.d1 < lk::kPadLow0 + 8) ? 8 + m.d1 - lk::kPadLow0 : -1;
            if (const int t = lk::PadTrack(pad); t >= 0) {   // like a click on the instrument's bar (NEXT BAR may queue it; a coming scene's own mutes)
                AppState::ArmScope arm(app, app.ArmedScene());
                app.LiveSwitch(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t));
                return;
            }
            LivePad(app, pad, now);
            return;
        }
        if (type == 0x90 && m.d2 > 0 && padMode_ == 0) {   // a pad selects its instrument
            const int pad = (m.d1 >= lk::kPadTop0 && m.d1 < lk::kPadTop0 + 8) ? m.d1 - lk::kPadTop0 : (m.d1 >= lk::kPadLow0 && m.d1 < lk::kPadLow0 + 8) ? 8 + m.d1 - lk::kPadLow0 : -1;
            if (pad == lk::kBrowseListPad || pad == lk::kBrowseItemPad) { StepBrowse(app, pad == lk::kBrowseListPad ? 1 : 2, now); return; }
            if (const int t = lk::PadTrack(pad); t >= 0) SelectTrack(app, t);
            return;
        }
        if (type == 0x90 && m.d2 > 0) {   // the scenes page: scenes and chords
            if (m.d1 >= lk::kPadTop0 && m.d1 < lk::kPadTop0 + 8) { ScenePad(app, m.d1 - lk::kPadTop0); return; }
            if (m.d1 >= lk::kPadLow0 && m.d1 < lk::kPadLow0 + 8) {
                app.LaunchChordScene(m.d1 - lk::kPadLow0);
                return;
            }
        }
        // Mac test of 2026-12-07: the arrows beside the knobs did nothing (their numbers come from Ardour's code, not from a Mini).
        // A message the app does not know is written in the status line, so the person can read its number off the screen.
        if ((type == 0xB0 || type == 0x90) && m.d2 > 0) unknownSeen_ = ShowUnknown(app, m, "DAW PORT");
    }
    // Writes a message in the status line for 8 s (long enough to read the number); returns the text.
    static std::string ShowUnknown(AppState& app, const MidiMsg& m, const char* port) {
        char b[96];
        std::snprintf(b, sizeof b, "LAUNCHKEY %s: UNKNOWN %s %02X (CH %d, VALUE %d)", port, m.Type() == 0xB0 ? "CC" : "NOTE", m.d1, m.Channel() + 1, m.d2);
        app.SetStatus(std::string(b));
        app.statusMessageTimer = 8.0f;
        return b;
    }
    const std::string& UnknownSeen() const { return unknownSeen_; }

    // The jobs of the 8 knobs, for the frame round the four they turn in the instrument block (ContextPanel).
    void TellSlots(AppState& app) {
        if (SeqPage()) return;   // the step sequencer's own knobs
        for (int i = 0; i < 8; ++i) {
            if (Four() && i >= 4) break;   // knob 8 = LEVEL, in OUTPUT
            midimap::G().dawSlots[static_cast<size_t>(i)] = SlotFor(Four() ? i + 4 * Half(app) : i);
        }
    }
    // Once per frame: the pads' lights and the screen at rest, sent only when they change; the picture of the turned knob.
    void Update(AppState& app, double now) {
        midimap::G().dawSlots.fill(-1);
        if (!connected_) return;
        SceneLock lock(app.sequencer.PatternMutex(), "LAUNCHKEY");
        FollowTrack(app);
        TellSlots(app);
        ApplyHumanize(app, now);         // the SEQ page's HUMANIZE knob, once it rests
        ApplySceneLen(app, now);         // the SCENE LEN knob, once it rests
        if (Preview(app, now)) return;   // the screen editor is open: its screen is on the device (LaunchkeyScreens.h)
        if (BrowseOn()) { UpdateBrowse(app, now); return; }   // the SAMPLES browser: its list and its pads
        if (browseShown_) {   // just closed: the usual screen and pads come back
            browseShown_ = false; browseSent_ = -1;
            overviewSent_.clear(); restText_.clear(); padSent_.fill(-1); buttonsSent_ = -1; DropPicture();
        }
        if (const int cnt = app.CountInLeft(); cnt != countShown_) {   // REC MIDI: the count-in 4 3 2 1 (the app has no metronome)
            countShown_ = cnt;
            if (cnt > 0) TempScreen("REC MIDI COUNT-IN", std::to_string(cnt), now);
        }
        if (heldTrack_ >= 0 && holdUntil_ > 0.0 && now > holdUntil_) { heldTrack_ = -1; restText_.clear(); holdUntil_ = -1.0; }   // SHOW IT: for a moment
        // A picture is 1.2 KB: at most one per kPicGap while a knob turns, and the last one always goes out so the final value shows.
        // Review of #100: the reference asks to wait for the device's answer (09 7F) before the next picture; this paces by time,
        // so a picture sent while the device was busy could be lost. The last one is sent once more kPicResend after the turn.
        // Another instrument (pads, < >, or the screen): its picture is gone, also one that still waits or would be sent again
        // (review of #101: else the old curve came back after the switch).
        const int cur = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        if ((heldTrack_ >= 0 && heldTrack_ != cur) || (picKnob_ >= 0 && picTrack_ != cur) || (resendKnob_ >= 0 && resendTrack_ != cur)) {
            DropPicture();
            if (EqMode() && !arpOn_ && !overviewOn_) { picKnob_ = lk::kEqSlot0; picTrack_ = cur; }   // in the EQ: the new instrument's curve
        }
        const bool resend = picKnob_ < 0 && resendKnob_ >= 0 && now - picAt_ >= kPicResend;
        if ((picKnob_ >= 0 && now - picAt_ >= kPicGap) || resend) {
            const int k = resend ? resendKnob_ : picKnob_, trk = resend ? resendTrack_ : picTrack_;
            lk::Bitmap bm;
            lk::NameOverride() = CellName(k);
            const bool drawn = lk::KnobPicture(app, trk, k, bm);
            lk::NameOverride().clear();
            if (drawn) {
                // On the stationary screen: it stays there (the global temporary one goes away after the device's timeout) until a
                // knob of another group draws its picture, another instrument is selected or the pad page changes.
                Out(lk::BitmapMessage(0x20, bm));
                ++picturesSent_;
                heldTrack_ = trk;
                { const lk::KnobOwner ow = lk::OwnerOf(trk);   // the screen editor's SHOW IT: a moment of N seconds, or until something else
                  const float hold = lkscreens::HoldSeconds(lkscreens::G(), k, ow == lk::KnobOwner::Drum || ow == lk::KnobOwner::Sampler);
                  holdUntil_ = hold > 0.0f ? now + hold : -1.0; }
                restText_.clear();   // when the picture goes, the screen at rest is written again
                overviewSent_.clear();
                restPending_ = false;
            }
            resendKnob_ = resend ? -1 : k; resendTrack_ = trk;
            picKnob_ = -1;
            picAt_ = now;
        }
        const Sequencer& sq = app.sequencer;
        const bool playing = sq.IsPlaying();
        const int sel = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        if (CustomPads()) {   // the person's pad page: each pad's job
            const lklayout::PadPage* pp = CustomPadPage();
            for (int pad = 0; pad < 16; ++pad) {
                const int note = pad < 8 ? lk::kPadTop0 + pad : lk::kPadLow0 + pad - 8;
                int col = lk::kOff; bool flash = false;
                if (pp != nullptr) PadLight(app, pp->pads[static_cast<size_t>(pad)], sel, col, flash);
                Light(pad, note, col, flash);
            }
        } else if (MuteMode()) {   // the LIVE mutes: an instrument's colour while it plays, off when muted, flashing while a switch waits for the bar
            AppState::ArmScope arm(app, app.ArmedScene());   // like the LIVE panel: a coming scene's own mutes
            const int scene = app.project.currentPattern;
            const bool anySolo = app.SwAnySolo(-1);
            for (int pad = 0; pad < 16; ++pad) {
                const int note = pad < 8 ? lk::kPadTop0 + pad : lk::kPadLow0 + pad - 8;
                const int t = lk::PadTrack(pad);
                if (t >= 0) {
                    const bool heard = app.TrackHasNotes(scene, t) && !app.SwMuted(-1, t) && !(anySolo && !app.SwSolo(-1, t));
                    const bool queued = app.SwQueued(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t));
                    if (heard || queued) Light(pad, note, lk::TrackPadColour(t, true), queued, queued ? std::array<int, 3>{-1, -1, -1} : lk::TrackPadRgb(t, true));
                    // muted (or not soloed) but has notes: its colour's dark shade, so a muted part is seen on the pads (the person,
                    // 2026-12-09: only the screen showed it); no notes = off
                    else if (app.TrackHasNotes(scene, t)) Light(pad, note, lk::TrackPadColour(t, false), false, lk::TrackPadRgb(t, false));
                    else Light(pad, note, lk::kOff, false);
                } else if (pad == 6 || pad == 14) Light(pad, note, lk::kDimWhite, false);   // choose
                else if (pad == 7) Light(pad, note, app.LiveFillPending() || app.LiveFillActive() ? lk::kWhite : lk::kDimWhite, app.LiveFillPending());
                else if (pad == 15) Light(pad, note, app.sequencer.IsRiserPending() || app.engine.Risers().AnyActive() ? lk::kWhite : lk::kDimWhite, app.sequencer.IsRiserPending());
                else Light(pad, note, lk::kOff, false);
            }
        } else if (padMode_ == 0) {   // instruments
            for (int pad = 0; pad < 16; ++pad) {
                const int t = lk::PadTrack(pad);
                const int note = pad < 8 ? lk::kPadTop0 + pad : lk::kPadLow0 + pad - 8;
                if (pad == lk::kBrowseListPad || pad == lk::kBrowseItemPad) {   // white + flashing: the choice waits for >
                    const bool on = browse_.kind == (pad == lk::kBrowseListPad ? 1 : 2) && browse_.track == sel;
                    Light(pad, note, on ? lk::kWhite : lk::kDimWhite, on);
                } else if (t < 0) Light(pad, note, lk::kOff, false);
                else Light(pad, note, lk::TrackPadColour(t, t == sel), false, lk::TrackPadRgb(t, t == sel));
            }
        } else if (SeqPage()) {   // SEQ: on = the instrument's colour, the playing step white, the selected step flashing
            const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
            const Pattern& pat = app.CurrentPattern();
            const Track& t = app.StepTrack(const_cast<Pattern&>(pat), track);
            const int len = std::min(lk::kSeqMaxStep, TrackLoopSteps(t, pat));
            const int playStep = playing && app.EditIsPlaying() ? sq.StepForTrack(track) : -1;
            for (int pad = 0; pad < 16; ++pad) {
                const int step = seqPage_ * 16 + pad, note = pad < 8 ? lk::kPadTop0 + pad : lk::kPadLow0 + pad - 8;
                if (step >= len) { Light(pad, note, lk::kOff, false); continue; }
                const bool on = t.steps[static_cast<size_t>(step)].active;
                if (step == playStep) Light(pad, note, lk::kWhite, false);
                else if (step == seqSel_) Light(pad, note, on ? lk::TrackPadColour(track, true) : lk::kDimWhite, true);
                else if (on) Light(pad, note, lk::TrackPadColour(track, true), false, lk::TrackPadRgb(track, true));
                else Light(pad, note, lk::kOff, false);
            }
        } else {
        for (int i = 0; i < 8; ++i) {   // scenes
            const bool hasNotes = SceneHasNotes(app.project.patterns[static_cast<size_t>(i)]);
            int col = hasNotes ? lk::kGreenDim : lk::kOff;
            bool flash = false;
            if (i == app.project.currentPattern) col = lk::kWhite;
            if (playing && sq.PlayPatternIndex() == i) col = lk::kGreen;
            if (playing && sq.PendingScene() == i) { col = lk::kGreen; flash = true; }
            Light(i, lk::kPadTop0 + i, col, flash);
        }
        for (int c = 0; c < 8; ++c) {   // chord bank (the screen's colours: amber = edited, purple = sounding)
            const bool bank = app.project.ChordBankOn(app.chordLane), empty = app.ChordSceneEmpty(c);
            int col = empty ? lk::kOff : lk::kPurpleDim;
            bool flash = false;
            if (bank && c == app.project.ChordSceneEdit(app.chordLane)) col = lk::kAmber;
            if (bank && sq.ChordSceneCur(app.chordLane) == c && !empty) col = lk::kPurple;
            if (bank && sq.PendingChordScene() == c) { col = lk::kPurple; flash = true; }
            if (!bank) col = empty ? lk::kOff : lk::kDimWhite;
            Light(8 + c, lk::kPadLow0 + c, col, flash);
        }
        }
        // PLAY green while playing, Rec red while REC MIDI is on, FUNC: the knob page
        const int buttons = (playing ? 1 : 0) | (app.NoteRecArmed() ? 2 : 0) | (EqMode() ? 4 : 0) | (knobPage_ ? 8 : 0) | (arpOn_ ? 16 : 0) | (lfoOn_ ? 32 : 0) | (songOn_ ? 64 : 0) | (SeqPage() && seqFunc_ ? 128 : 0) | (SeqPage() ? 256 : 0) |
                            (CustomPage() != nullptr && !arpOn_ ? 512 | (custom_ << 10) : 0) | (FuncOn() ? (1 << 20) | (funcIdx_ << 21) : 0);
        if (buttons != buttonsSent_) {
            buttonsSent_ = buttons;
            Out(lk::ButtonLight(lk::kPlayCc, playing ? lk::kGreen : lk::kGreenDim));
            Out(lk::ButtonLight(lk::kRecCc, (buttons & 2) ? 5 : 7));
            static const int kPageColour[lklayout::kMaxPages] = {lk::kOff, lk::kGreen, lk::kWhite, lk::kAmber, lk::kPurple, lk::kGreenDim, lk::kPurpleDim, lk::kDimWhite};
            Out(lk::ButtonLight(lk::kFunctionCc, SeqPage() ? (seqFunc_ ? lk::kAmber : lk::kOff) : (buttons & (1 << 20)) ? lk::kWhite : (buttons & 512) ? kPageColour[std::clamp(custom_, 0, lklayout::kMaxPages - 1)] : arpOn_ ? lk::kPurple : songOn_ ? lk::kGreenDim : lfoOn_ ? lk::kAmber : EqMode() ? lk::kWhite : knobPage_ ? lk::kGreen : lk::kOff));   // FUNC: off = knobs 1, green = knobs 2, white = EQ, amber = LFO, purple = ARP, dim green = SONG
            Out(lk::ButtonLight(lk::kArpCc, arpOn_ ? lk::kPurple : lk::kOff));   // Arp: purple while its knobs are on (unchecked)
            // the arrows ▲ / ▼ beside the knobs page the knobs now: lit so they are seen (sem 2026-12-10: dark by default). White
            // single-colour LEDs: the value = the brightness (unchecked on a Mini)
            Out(lk::ButtonLight(lk::kKnobPageUpCc, 0x7F));
            Out(lk::ButtonLight(lk::kKnobPageDownCc, 0x7F));
        }
        const int t = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const Pattern& pat = app.CurrentPattern();
        const Track& tr = pat.tracks[static_cast<size_t>(t)];
        std::string line1 = lk::Upper(lk::TrackName(tr));
        const lk::KnobOwner o = lk::OwnerOf(t);
        if (o == lk::KnobOwner::Synth || o == lk::KnobOwner::Chord) {
            const SynthPatch& p = app.EditedPatch(o == lk::KnobOwner::Chord, t - kNumDrumTracks);
            line1 += std::string(" ") + lk::EngineShort(p.engineType);
        }
        char l2[32], l3[32];
        const int scene = std::clamp(AppState::IsBrickSlot(app.project.currentPattern) ? app.project.liveScene : app.project.currentPattern, 0, kNumLiveScenes - 1);
        std::snprintf(l2, sizeof l2, "SCENE %02d %s", scene + 1, lk::AsciiOnly(pat.name) ? lk::Upper(pat.name).c_str() : "");   // a Cyrillic name would be ???s
        std::snprintf(l3, sizeof l3, "%d BPM %s", static_cast<int>(std::lround(playing ? sq.PlayBpm() : pat.bpm)), playing ? "PLAY" : "STOP");
        if (EqMode()) line1 = "EQ  " + line1;   // the knobs are the EQ (FUNC)
        if (lfoOn_) line1 = "LFO  " + line1;
        if (songOn_) line1 = "SONG  " + line1;
        const std::string knobTitle = line1;   // the knob overview's title (also shown for a moment on the LIVE / scenes pages after FUNC)
        if (MuteMode()) {   // the LIVE mutes: what the pads mean, the fill and the riser that the 8th pads play
            char m1[32];
            int muted = 0;
            { AppState::ArmScope arm(app, app.ArmedScene()); for (int i = 0; i < kNumTracks; ++i) if (app.SwMuted(-1, i)) ++muted; }
            std::snprintf(m1, sizeof m1, "LIVE  %d MUTED", muted);
            line1 = m1;
            std::snprintf(l2, sizeof l2, "FILL %s%s", app.LiveFillPending() ? "> " : "", lk::Upper(FillName(app)).substr(0, 14).c_str());
            std::snprintf(l3, sizeof l3, "RISER %s%s", app.sequencer.IsRiserPending() ? "> " : "", lk::Upper(RiserName(app)).substr(0, 13).c_str());
        }
        if (ScenesPage()) {   // approved mockup launchkey_oled (its Shift screen): what the pads mean now and what plays
            const int ps = playing ? sq.PlayPatternIndex() : scene;
            line1 = "PADS: SCN+CHORD";
            if (ps >= 0 && ps < kNumLiveScenes) std::snprintf(l2, sizeof l2, "TOP  SCENE > %02d", ps + 1); else std::snprintf(l2, sizeof l2, "TOP  SCENES 1-8");
            if (app.project.ChordBankOn(app.chordLane)) std::snprintf(l3, sizeof l3, "LOW  CHORD > %d", std::clamp(sq.ChordSceneCur(app.chordLane), 0, kNumChordScenes - 1) + 1);
            else std::snprintf(l3, sizeof l3, "LOW  CHORDS 1-8");
        }
        if (CustomPads()) {   // the person's pad page (text screen only with the pictures off)
            const lklayout::PadPage* pp = CustomPadPage();
            line1 = "PADS " + (pp != nullptr ? pp->name : std::string());
        }
        if (padMode_ <= 2 && lkscreens::G().screens.rest[static_cast<size_t>(std::clamp(padMode_, 0, 2))].Changed())   // the screen editor: the person's lines
            { std::string a2 = l2, a3 = l3; lkscreens::Rest(lkscreens::G(), padMode_, Tokens(app), line1, a2, a3);
              std::snprintf(l2, sizeof l2, "%s", a2.c_str()); std::snprintf(l3, sizeof l3, "%s", a3.c_str()); }
        if (arpOn_) {   // the mockup's ARP screen: CHORD + mode, rate / order / octaves, gate / smooth
            const ChordPlay& cp = ChordPlayOf(pat, app.chordLane);
            line1 = std::string("CHORD  ") + ChordPlayModeName(cp.mode);
            std::snprintf(l2, sizeof l2, "%s  %s  %d OCT", ChordPlayRateName(cp.rate), ChordPlayOrderName(cp.order), cp.octaves);
            std::snprintf(l3, sizeof l3, "GATE %d%%%s", cp.gate, cp.smooth ? "  SMOOTH" : "");
        }
        // The knob overview (approved mockup launchkey_knob_overview): on the instruments pad page the screen at rest shows the 8 knobs
        // of the page; a turned knob shows its own picture for a moment, then the overview comes back (the person, 2026-12-08). The
        // instruments page has no text screen at rest any more (the person, 2026-12-08: remove the text screens); old saved lines
        // for it are ignored.
        if (OverviewOn() || LiveScreenOn() || ScenesScreenOn() || SeqScreenOn() || PadsScreenOn()) {
            if (heldTrack_ >= 0 && holdUntil_ < 0.0 && picKnob_ < 0 && resendKnob_ < 0 && now - knobAt_ > kOverviewBack) heldTrack_ = -1;
            if (heldTrack_ < 0 && picKnob_ < 0 && now - picAt_ >= kPicGap) {
                lk::Bitmap bm;
                // FUNC on the LIVE / scenes pages: the new knob page's 8 knobs for a moment, then the page's own screen (the person, 2026-12-09)
                // The LIVE, scenes and own pad pages show the knobs' pictures at rest, not a pad picture (the person, 2026-12-10);
                // only the SEQ page keeps its steps picture.
                if (now >= peekUntil_ && SeqScreenOn()) DrawSeqFor(app, bm); else DrawOverviewFor(app, knobTitle, bm);
                const lk::Bytes msg = lk::BitmapMessage(0x20, bm);
                std::string key(msg.begin(), msg.end());
                if (key != overviewSent_) {
                    overviewSent_ = std::move(key);
                    Out(msg);
                    ++overviewsSent_;
                    picAt_ = now;
                    restText_.clear();   // back on another pad page: the text is written again
                    restPending_ = false;
                }
            }
            return;
        }
        overviewSent_.clear();   // the overview is drawn again when it comes back
        const std::string rest = line1 + "\n" + l2 + "\n" + l3;
        if (heldTrack_ < 0 && rest != restText_) {   // text would replace the held picture
            restText_ = rest;
            Out(lk::ConfigureDisplay(0x20, 0x02));   // three lines (again each time: a mode change on the device may reset it)
            Out(lk::DisplayText(0x20, 0, line1));
            Out(lk::DisplayText(0x20, 1, l2));
            Out(lk::DisplayText(0x20, 2, l3));
            restPending_ = true;   // brought up below, once no knob screen is up (that would cancel it)
        }
        BringUpRest(now);
    }

    int PicturesSent() const { return picturesSent_; }
    int OverviewsSent() const { return overviewsSent_; }
    // The knob overview is the screen at rest on the instruments pad page (the screen editor has no lines for that page any more).
    bool OverviewOn() const { return overviewOn_ && padMode_ == 0; }
    // The LIVE pad page's own screen at rest (the instruments, their steps and playheads, mute and solo), 2026-12-09.
    bool LiveScreenOn() const { return overviewOn_ && padMode_ == 1; }
    bool ScenesScreenOn() const { return overviewOn_ && padMode_ == 2; }
    bool SeqScreenOn() const { return overviewOn_ && padMode_ == 3; }
    bool PadsScreenOn() const { return overviewOn_ && padMode_ == 4; }   // the person's pad page: its own picture
    // Under the scene lock.
    void DrawScenesFor(AppState& app, lk::Bitmap& bm, double now) const {
        const Sequencer& sq = app.sequencer;
        const bool playing = sq.IsPlaying(), bank = app.project.ChordBankOn(app.chordLane);
        std::array<lk::SlotCell, 16> c;
        for (int i = 0; i < 8; ++i) {
            lk::SlotCell& s = c[static_cast<size_t>(i)];
            s.label = std::to_string(i + 1);
            s.empty = !SceneHasNotes(app.project.patterns[static_cast<size_t>(i)]);
            s.on = playing && sq.PlayPatternIndex() == i;
            s.pending = playing && sq.PendingScene() == i;
            s.edit = i == app.project.currentPattern;
        }
        for (int k = 0; k < 8; ++k) {
            lk::SlotCell& s = c[static_cast<size_t>(8 + k)];
            s.label = "C" + std::to_string(k + 1);
            s.empty = app.ChordSceneEmpty(k);
            s.on = bank && !s.empty && sq.ChordSceneCur(app.chordLane) == k;
            s.pending = bank && sq.PendingChordScene() == k;
            s.edit = bank && k == app.project.ChordSceneEdit(app.chordLane);
        }
        char right[16];
        std::snprintf(right, sizeof right, "%d BPM", static_cast<int>(std::lround(playing ? sq.PlayBpm() : app.CurrentPattern().bpm)));
        lk::DrawScenes(bm, bank ? "SCENES+CHORDS" : "SCENES", right, c, std::fmod(now, 0.5) < 0.25);
    }
    // Under the scene lock.
    void DrawLiveFor(AppState& app, lk::Bitmap& bm) const {
        const Sequencer& sq = app.sequencer;
        const bool playing = sq.IsPlaying();
        AppState::ArmScope arm(app, app.ArmedScene());   // like the LIVE pads: a coming scene's own mutes
        const int scene = app.project.currentPattern;
        const int shown = playing ? std::clamp(sq.PlayPatternIndex(), 0, kNumPatterns - 1) : scene;
        const Pattern& p = app.project.patterns[static_cast<size_t>(shown)];
        const bool anySolo = app.SwAnySolo(-1);
        std::array<lk::LiveCell, kNumTracks> cells;
        for (int t = 0; t < kNumTracks; ++t) {
            const Track& tr = p.tracks[static_cast<size_t>(t)];
            lk::LiveCell& c = cells[static_cast<size_t>(t)];
            c.name = TrackNameTiny(t);
            c.steps = std::max(1, tr.useOwnLength ? tr.length : p.masterLength);
            c.notes = app.TrackHasNotes(shown, t);
            c.muted = app.SwMuted(-1, t) || (anySolo && !app.SwSolo(-1, t));
            c.solo = app.SwSolo(-1, t);
            c.pos = playing ? sq.StepForTrack(t) : -1;
        }
        const int liveScene = std::clamp(AppState::IsBrickSlot(scene) ? app.project.liveScene : scene, 0, kNumLiveScenes - 1);
        char title[24], right[24];
        std::snprintf(title, sizeof title, "LIVE SCN %02d", (playing ? shown : liveScene) + 1);
        std::snprintf(right, sizeof right, "%d BPM", static_cast<int>(std::lround(playing ? sq.PlayBpm() : p.bpm)));
        lk::DrawLive(bm, title, right, cells);
    }
    void SetOverview(bool on) { overviewOn_ = on; overviewSent_.clear(); restText_.clear(); }   // tests: off = the text screen at rest
    static constexpr double kOverviewBack = 1.5;   // a turned knob's picture, then the overview again after this long
    static constexpr double kFuncPeek = 2.5;       // FUNC on the LIVE / scenes pages: the knob page's overview this long
    double peekUntil_ = -1.0;
    int custom_ = 0;     // the person's knob pages: which page of the ring (LaunchkeyLayout.h)
    int customPad_ = 0;  // the person's pad pages: which page of the ring
    bool padsCustom_ = false;   // the pad pages in use are the person's
    std::array<bool, 16> holdOn_{};              // a HOLD pad held down: its job goes off at the release
    std::array<lklayout::Pad, 16> holdJob_{};
    int layoutGroup_ = 0;   // the group of track_ (another group = the first of its pages)
    int track_ = 0;      // the selected instrument, as of the last Handle / Update (its group picks the pages)
    // The 8 knobs of the page in use (knobs 1-2, the EQ or ARP) of the selected instrument. Under the scene lock.
    void DrawOverviewFor(AppState& app, const std::string& title, lk::Bitmap& bm) const {
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const lk::KnobOwner o = lk::OwnerOf(track);
        const bool drumLike = o == lk::KnobOwner::Drum || o == lk::KnobOwner::Sampler;
        std::array<lk::OverviewCell, 8> cells;
        for (int i = 0; i < 8; ++i) {
            const int slot = SlotFor(i);
            if (slot < 0) continue;
            const lk::Knob kn = lk::ReadKnob(app, track, slot);
            lk::OverviewCell& c = cells[static_cast<size_t>(i)];
            c.active = kn.active;
            // The person's name (their page, else the screen editor's) as typed, up to 5 letters (sem 2026-12-11: ORDER / SMOOTH
            // came out as the program's ORDR / SMTH); the program's own names keep their 4-letter forms.
            std::string mine = CellName(slot);
            if (mine.empty()) { const std::string ed = lkscreens::NameFor(lkscreens::G(), slot, drumLike, kn.name); if (ed != kn.name) mine = ed; }
            c.name = mine.empty() ? lk::ShortName(kn.name) : lk::Upper(mine).substr(0, 5);
            c.value = lk::ShortValue(kn.text);
            c.norm = kn.norm;
        }
        const std::string page = PageName();
        const std::string t = title.rfind("EQ  ", 0) == 0 ? title.substr(4) : title.rfind("LFO  ", 0) == 0 ? title.substr(5) : title;   // the page says EQ / LFO already
        const std::string shownTitle = arpOn_ ? std::string("CHORD") : songOn_ ? std::string("SONG") : t;
        if (Four()) {   // 4 knobs: the half in use, the volume at the right edge
            const int h = Half(app);
            std::array<lk::OverviewCell, 4> four;
            for (int i = 0; i < 4; ++i) four[static_cast<size_t>(i)] = cells[static_cast<size_t>(i + 4 * h)];
            const lk::Knob v = lk::ReadKnob(app, track, lk::kVolumeSlot);
            lk::DrawOverview4(bm, shownTitle, SecondHalf(app) ? page + " " + std::to_string(h + 1) + "/2" : page, four, v.active ? v.norm : -1.0f);
            return;
        }
        lk::DrawOverview(bm, shownTitle, page, cells);
    }
    bool PictureHeld() const { return heldTrack_ >= 0; }
    static constexpr double kPicGap = 0.06;      // seconds between two pictures (~16 per second)
    static constexpr double kPicResend = 0.3;    // the last picture once more, this long after the turn

    // The screen editor (Settings > MIDI Map... > SCREEN) is open: the screen it shows is on the device, sent again when it changes.
    // Returns true while it is (the rest of Update waits). When the window closes, the screen at rest is written again.
    bool Preview(AppState& app, double now) {
        const lkscreens::State& g = lkscreens::G();
        if (!g.preview.on) {
            if (previewWas_) { previewWas_ = false; previewSent_.clear(); heldTrack_ = -1; holdUntil_ = -1.0; restText_.clear(); }
            return false;
        }
        previewWas_ = true;
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        std::array<std::string, 3> lines;
        lk::Bitmap bm;
        bool pic = false;
        if (g.preview.knob) {
            const int slot = std::clamp(g.preview.index, 0, lkscreens::kSlots - 1);
            pic = lk::KnobPicture(app, track, slot, bm);
            if (!pic && lkscreens::IsSeqSlot(slot)) {   // a SEQ knob: its name (and the program's own) on the text screen
                lines = {lkscreens::NameFor(g, slot, false, lkscreens::SeqName(slot - lkscreens::kSeqSlot0)), "SEQ KNOB", ""};
            } else if (!pic) {
                const lk::Knob kn = lk::ReadKnob(app, track, slot);
                const lk::KnobOwner o = lk::OwnerOf(track);
                lines = {lkscreens::NameFor(g, slot, o == lk::KnobOwner::Drum || o == lk::KnobOwner::Sampler, kn.name), kn.text, ""};
            }
        } else {
            const int page = std::clamp(g.preview.index, 0, lkscreens::kRestPages - 1);
            const lkscreens::RestScreen& r = g.screens.rest[static_cast<size_t>(page)];
            const std::array<std::string, 3> tpl = r.Changed() ? r.lines : lkscreens::StandardRest(page);
            const lkscreens::Tokens t = Tokens(app);
            for (size_t i = 0; i < 3; ++i) lines[i] = lkscreens::Expand(tpl[i], t, r.Changed() ? lkscreens::kLineMax : 20);
        }
        std::string key;
        if (pic) { const lk::Bytes msg = lk::BitmapMessage(0x20, bm); key.assign(msg.begin(), msg.end()); }
        else key = "T" + lines[0] + "\n" + lines[1] + "\n" + lines[2];
        if (key == previewSent_) return true;
        if (pic && now - previewAt_ < kPicGap) return true;   // a picture at most every kPicGap (MY DRAWING sends while you draw)
        previewSent_ = key;
        previewAt_ = now;
        if (pic) {
            Out(lk::BitmapMessage(0x20, bm));
        } else {
            Out(lk::ConfigureDisplay(0x20, 0x02));
            for (int i = 0; i < 3; ++i) Out(lk::DisplayText(0x20, i, lk::AsciiOnly(lines[static_cast<size_t>(i)]) ? lines[static_cast<size_t>(i)] : std::string("?")));
        }
        Out(lk::ShowDisplay(0x20));
        return true;
    }

    // Review of #101: the screen at rest written while a knob screen was up is brought up later, else a picture under it stayed.
    void BringUpRest(double now) {
        if (restPending_ && heldTrack_ < 0 && now - knobAt_ > 1.5) { Out(lk::ShowDisplay(0x20)); restPending_ = false; }
    }

    static bool SceneHasNotes(const Pattern& p) {
        for (const Track& t : p.tracks) for (const Step& s : t.steps) if (s.active) return true;
        return false;
    }

private:
    void Out(const lk::Bytes& b) { if (send_ && !b.empty()) send_(b.data(), static_cast<int>(b.size())); }
    void Light(int idx, int note, int colour, bool flash, std::array<int, 3> rgb = {-1, -1, -1}) {
        const int key = (colour & 0x7F) | (flash ? 0x80 : 0)   // colour, flash, then 7 bits per RGB channel (or none)
                        | (rgb[0] >= 0 ? (1 << 8) | ((rgb[0] & 0x7F) << 9) | ((rgb[1] & 0x7F) << 16) | ((rgb[2] & 0x7F) << 23) : 0);
        if (padSent_[static_cast<size_t>(idx)] == key) return;
        padSent_[static_cast<size_t>(idx)] = key;
        // flashing: steady off on channel 1, the colour on channel 2 (a velocity-0 note on channel 2 could read as a note off)
        Out(lk::PadLight(note, flash ? lk::kOff : colour, false));
        if (flash) Out(lk::PadLight(note, colour, true));
        if (rgb[0] >= 0 && !flash && kSendPadRgb) Out(lk::PadRgb(note, rgb));   // off: the device did not take it (Mac test 2026-12-07)
    }
public:
    // The Arp button (approved mockup launchkey_arp): on = the knobs are the CHORD's PLAY layer, CHORD is selected and CHORD LAB opens
    // (its PLAY shows the same setting); off = the knobs come back, the chords keep playing the way they were set. Under the scene lock.
    // The SEQ page's knobs. Screen thread, under the scene lock.
    void SeqKnob(AppState& app, int knob, int delta, double now) {
        if (delta == 0) return;
        knobAt_ = now;
        const int dir = delta > 0 ? 1 : -1;
        auto list = [&](int k) { seqAcc_[static_cast<size_t>(k)] += delta; if (std::abs(seqAcc_[static_cast<size_t>(k)]) < 3) return 0; seqAcc_[static_cast<size_t>(k)] = 0; return dir; };
        int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        Pattern& pat = app.CurrentPattern();
        Track& t = app.StepTrack(pat, track);
        const int len = std::min(lk::kSeqMaxStep, TrackLoopSteps(t, pat)), pages = (len + 15) / 16;
        auto undoOnce = [&]() { if (now - seqUndoAt_ > 0.8) app.PushUndo(); seqUndoAt_ = now; };   // one step per gesture, also when two SEQ knobs turn together (like the sound knobs)
        if (seqFunc_) {   // the instrument's knobs
            switch (knob) {
                case 0:   // HUMANIZE %: applied in Update once the knob rests
                    if (hum_.track != track || hum_.scene != app.project.currentPattern) { hum_.Forget(); hum_.track = track; hum_.scene = app.project.currentPattern; }
                    hum_.pct = std::clamp(hum_.pct + delta, 0, 60); hum_.pending = true; hum_.at = now; return;
                case 1: {   // the instrument's own SWING (left of 0 % = back to the scene's)
                    undoOnce();
                    app.detailOpen = true; app.touchFollow = 1;   // the instrument block's OUTPUT shows SWING
                    float sw = t.swing >= 0.0f ? t.swing : pat.swing;
                    sw += delta * 0.01f;
                    t.swing = sw < 0.0f ? -1.0f : std::min(sw, 0.75f);
                    return;
                }
                case 2: {   // LENGTH in steps (its own length from now on, like the TRACK panel's LEN)
                    undoOnce();
                    app.detailOpen = true; app.touchFollow = 1;   // the instrument block's OUTPUT shows STEPS
                    if (!t.useOwnLength) { t.length = TrackLoopSteps(t, pat); t.useOwnLength = true; }
                    t.length = std::clamp(t.length + delta, 1, kMaxSteps);
                    seqPage_ = std::min(seqPage_, (std::min(lk::kSeqMaxStep, t.length) + 15) / 16 - 1);
                    return;
                }
                default: return;
            }
        }
        if (knob == 0) {   // the instrument
            if (const int d = list(0)) { app.seqCursorTrack = kTrackOrder[(TrackDisplayPos(track) + d + kNumTracks) % kNumTracks]; app.detailOpen = true; hum_.Forget(); seqPage_ = 0; seqSel_ = 0; seqHeld_ = -1; }   // a held pad belonged to the old instrument
            return;
        }
        if (knob == 1) {   // the page of 16 steps
            if (const int d = list(1)) { seqPage_ = std::clamp(seqPage_ + d, 0, std::max(0, pages - 1)); seqSel_ = seqPage_ * 16 + seqSel_ % 16; }
            return;
        }
        if (seqSel_ < 0 || seqSel_ >= len) return;
        Step& st = t.steps[static_cast<size_t>(seqSel_)];
        const bool tieable = t.type == TrackType::Synth || t.type == TrackType::Chord;
        if (knob == 7 && !tieable) return;   // drums and the sampler: no tie / slide
        int d = 0;
        if (knob >= 3) { d = knob == 7 ? dir : list(knob); if (d == 0) return; }   // TIE: one step per detent (long ties)
        undoOnce();
        if (!st.active) {   // a knob on an empty step turns it on (seeded like a click)
            st.active = true;
            if (IsNoteTrackType(t.type) && st.note == 0) st.note = 60;
            if (IsNoteTrackType(t.type) && lastKeyNote_ >= 0) st.note = static_cast<int8_t>(lastKeyNote_);
            if (t.type == TrackType::Chord && st.chordSize == 0) { st.chordSize = 3; st.chordNotes = {60, 64, 67, 71, 0, 0}; }
        }
        hum_.Forget();
        switch (knob) {
            case 2: {   // VEL 1..127 (a free velocity, like the LANE: accent / ghost then follow it)
                st.vel = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(StepVelocity(st) * 127.0f)) + delta, 1, 127));
                st.accent = false; st.ghost = false;
                break;
            }
            case 3: {   // GHOST / NORMAL / ACCENT
                const int cur = StepIsGhost(st) ? 0 : StepIsAccent(st) ? 2 : 1, nv = std::clamp(cur + d, 0, 2);
                st.vel = 0; st.ghost = nv == 0; st.accent = nv == 2;
                break;
            }
            case 4: st.ratchet = static_cast<uint8_t>(std::clamp(static_cast<int>(st.ratchet) + d, 1, 4)); break;
            case 5: {
                int i = 0; for (int k = 0; k < 5; ++k) if (lk::kProbs[k] == st.probability) i = k;
                st.probability = static_cast<uint8_t>(lk::kProbs[std::clamp(i + d, 0, 4)]);   // right = less likely
                break;
            }
            case 6: {
                const auto& l = lk::SeqConds();
                const lk::SeqCond c = l[static_cast<size_t>(std::clamp(lk::SeqCondIndex(st) + d, 0, static_cast<int>(l.size()) - 1))];
                st.cond = c.cond; st.condA = c.a; st.condB = c.b;
                break;
            }
            default: {   // NORMAL -> SLIDE -> TIE 2 .. up to the end of the instrument's loop (like the step popup's LENGTH)
                const int maxTie = std::clamp(TrackLoopSteps(t, pat) - seqSel_, 1, kMaxSteps);
                const int cur = st.lengthSteps > 1 ? st.lengthSteps : st.slide ? 1 : 0, nv = std::clamp(cur + d, 0, std::max(1, maxTie));
                st.slide = nv == 1;
                st.lengthSteps = static_cast<uint8_t>(nv >= 2 ? nv : 1);
                break;
            }
        }
    }
    // A key of the Launchkey was played (main loop, from the keys port): remembered for new steps; with a step's pad held on the
    // SEQ page, that step takes the note and its velocity.
    void KeyNote(AppState& app, int note, int vel) {
        lastKeyNote_ = std::clamp(note, 0, 127);
        if (!SeqPage() || seqHeld_ < 0) return;
        SceneLock lock(app.sequencer.PatternMutex(), "LAUNCHKEY");
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        Track& t = app.StepTrack(app.CurrentPattern(), track);
        if (!IsNoteTrackType(t.type) || seqHeld_ >= kMaxSteps) return;
        // the pad press already made one undo step (ToggleStep): the keys played while it is held belong to it (review of #124)
        Step& st = t.steps[static_cast<size_t>(seqHeld_)];
        st.active = true;
        st.note = static_cast<int8_t>(lastKeyNote_);
        st.vel = static_cast<uint8_t>(std::clamp(vel, 1, 127)); st.accent = false; st.ghost = false;
        app.SetStatus("LAUNCHKEY SEQ: STEP " + std::to_string(seqHeld_ + 1) + " = " + lk::NoteText(lastKeyNote_));
    }
    // Where the DAW shows a knob job that has no instrument tab (sem 2026-12-11: the DAW screen must match the Launchkey): the
    // track's STEPS / EUCLID = the instrument block (OUTPUT: STEPS, SWING) and its row; the master's DRIVE / delay / reverb = MASTER FX.
    // Master VOLUME, the LIVE filter, SONG and the scene's LEN are in the header already.
    static void ShowInDaw(AppState& app, int k) {
        if (lk::IsTrackLenSlot(k) || lk::IsEuclidSlot(k)) { app.detailOpen = true; app.touchFollow = 1; return; }
        const int i = k - lk::kMoreSlot0;
        if (lk::IsProjectSlot(k) && i != lk::kMoreVolume && i != lk::kMoreFilter) {
            if (!app.ToolOpen(AppState::Tool::MasterFx)) app.OpenTool(AppState::Tool::MasterFx);
            midimap::G().wantFxSends = true;
        }
    }
    // SCENE LEN once the knob rests, like the header's LEN field (one undo step, growing repeats the steps). Under the scene lock.
    void ApplySceneLen(AppState& app, double now) {
        lk::SceneLenWish& w = lk::SceneLenWant();
        if (!w.pending || now - knobAt_ < 0.25) return;   // AppState makes a run of LEN changes one resize from where it began
        w.pending = false;
        if (w.scene == app.project.currentPattern) app.SetPatternLength(w.len, true);
    }
    // HUMANIZE once the knob rests. Under the scene lock.
    void ApplyHumanize(AppState& app, double now) {
        if (!hum_.pending || now - hum_.at < 0.5) return;
        hum_.pending = false;
        if (hum_.track < 0 || hum_.scene != app.project.currentPattern) return;
        Pattern& pat = app.CurrentPattern();
        Track& t = app.StepTrack(pat, hum_.track);
        // the notes as they were: taken the first time, and again if something else changed them since
        bool same = hum_.haveBase;
        for (int i = 0; same && i < kMaxSteps; ++i) { const Step& a = t.steps[static_cast<size_t>(i)]; const Step& w = hum_.written[static_cast<size_t>(i)]; same = a.active == w.active && a.vel == w.vel && a.nudge == w.nudge && a.note == w.note; }
        if (!same) { for (int i = 0; i < kMaxSteps; ++i) hum_.base[static_cast<size_t>(i)] = t.steps[static_cast<size_t>(i)]; hum_.haveBase = true; }
        app.PushUndo();
        static std::mt19937 rng{std::random_device{}()};
        std::uniform_real_distribution<float> r(-1.0f, 1.0f);
        const int len = std::min(kMaxSteps, TrackLoopSteps(t, pat));
        for (int i = 0; i < len; ++i) {
            Step& st = t.steps[static_cast<size_t>(i)];
            const Step& b = hum_.base[static_cast<size_t>(i)];
            if (!st.active) continue;
            st.vel = b.vel; st.nudge = b.nudge; st.accent = b.accent; st.ghost = b.ghost;
            if (hum_.pct <= 0) continue;
            const float p = hum_.pct / 100.0f;
            st.vel = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(StepVelocity(b) * 127.0f + r(rng) * 127.0f * p)), 8, 127));
        }
        for (int i = 0; i < kMaxSteps; ++i) hum_.written[static_cast<size_t>(i)] = t.steps[static_cast<size_t>(i)];
        app.SetStatus("LAUNCHKEY SEQ: HUMANIZE " + std::to_string(hum_.pct) + "% (VELOCITY ONLY, THE TIMING STAYS)");
        // the DAW shows it (sem 2026-12-11): the instrument's VELOCITY lane (LANES of a drum / the piano roll's VEL) with this amount
        app.seqCursorTrack = hum_.track; app.detailOpen = true; app.touchFollow = 3;
        app.grooveViewOpen = false; app.deskLanesClosed = false; app.deskRollClosed = false;
        app.showVelocityLane = std::max(2, hum_.pct);
    }
    // The SEQ screen: the 8 knobs of the selected step (or of the instrument with FUNC). Under the scene lock.
    void DrawSeqFor(AppState& app, lk::Bitmap& bm) const {
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const Pattern& pat = app.CurrentPattern();
        const Track& t = app.StepTrack(const_cast<Pattern&>(pat), track);
        const int len = std::min(lk::kSeqMaxStep, TrackLoopSteps(t, pat)), pages = std::max(1, (len + 15) / 16);
        std::array<lk::OverviewCell, 8> c;
        char b[24];
        const std::string name = lk::Upper(lk::TrackName(pat.tracks[static_cast<size_t>(track)]));
        const lk::KnobOwner ow = lk::OwnerOf(track);
        auto names = [&](int first) {   // the screen editor: the person's names of the SEQ knobs
            for (int i = 0; i < 8; ++i) {
                lk::OverviewCell& cell = c[static_cast<size_t>(i)];
                if (!cell.name.empty() && first + i < lkscreens::kSlots)
                    cell.name = lk::ShortName(lkscreens::NameFor(lkscreens::G(), first + i, ow == lk::KnobOwner::Drum || ow == lk::KnobOwner::Sampler, cell.name));
            }
        };
        if (seqFunc_) {
            std::snprintf(b, sizeof b, "%d%%", hum_.pct); c[0] = {"HUM", b, hum_.pct / 60.0f, true};
            if (t.swing < 0.0f) c[1] = {"SWNG", "SCENE", pat.swing / 0.75f, true}; else c[1] = {"SWNG", lk::Pct(t.swing), t.swing / 0.75f, true};
            c[2] = {"LEN", std::to_string(TrackLoopSteps(t, pat)), TrackLoopSteps(t, pat) / static_cast<float>(kMaxSteps), true};
            names(lkscreens::kSeqSlot0 + 8);
            lk::DrawOverview(bm, "SEQ " + name, "TRACK", c);
            return;
        }
        c[0] = {"TRK", lk::ShortValue(name), track / static_cast<float>(kNumTracks - 1), true};
        std::snprintf(b, sizeof b, "%d/%d", seqPage_ + 1, pages); c[1] = {"PAGE", b, pages > 1 ? seqPage_ / static_cast<float>(pages - 1) : 0.0f, true};
        std::string right = "-";
        if (seqSel_ >= 0 && seqSel_ < len) {
            const Step& st = t.steps[static_cast<size_t>(seqSel_)];
            right = "STEP " + std::to_string(seqSel_ + 1) + (st.active && IsNoteTrackType(t.type) ? " " + lk::NoteText(st.note) : std::string());
            const int vel = static_cast<int>(std::lround(StepVelocity(st) * 127.0f));
            c[2] = {"VEL", std::to_string(vel), vel / 127.0f, st.active};
            c[3] = {"ACC", StepIsGhost(st) ? "GHOST" : StepIsAccent(st) ? "ACCNT" : "NORM", StepIsGhost(st) ? 0.0f : StepIsAccent(st) ? 1.0f : 0.5f, st.active};
            c[4] = {"RTCH", std::to_string(st.ratchet), (st.ratchet - 1) / 3.0f, st.active};
            std::snprintf(b, sizeof b, "%d%%", st.probability); c[5] = {"PROB", b, st.probability / 100.0f, st.active};
            char cb[8]; StepCondShort(st, cb, sizeof cb);
            c[6] = {"COND", StepHasCond(st) ? std::string(cb) : std::string("ALL"), lk::SeqCondIndex(st) / static_cast<float>(lk::SeqConds().size() - 1), st.active};
            if (t.type == TrackType::Synth || t.type == TrackType::Chord)
                c[7] = {"TIE", st.lengthSteps > 1 ? "TIE" + std::to_string(st.lengthSteps) : st.slide ? "SLIDE" : "-", st.lengthSteps > 1 ? std::min(1.0f, st.lengthSteps / static_cast<float>(kMaxSteps)) : st.slide ? 0.05f : 0.0f, st.active};
        }
        names(lkscreens::kSeqSlot0);
        lk::DrawOverview(bm, "SEQ " + name, right, c);
    }
    void SetLfo(AppState& app, double now) {
        lfoOn_ = true;
        DropPicture();
        midimap::G().wantPanelTab = "OSC / LFO";   // the LFO is there
        app.detailOpen = true;
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const bool smp = lk::OwnerOf(track) == lk::KnobOwner::Sampler;
        app.SetStatus(std::string("LAUNCHKEY KNOBS LFO: RATE, DEPTH, SHAPE, TARGET, ") + (smp ? "DECAY, SUSTAIN, RELEASE, FLT ENV" : "FLT ENV, GLIDE, DETUNE (WITH UNISON), SUB") +
                      ". FUNC = " + (IsChordTrackIndex(track) ? "ARP" : "SONG"));
        if (!overviewOn_) TempScreen("LFO", "RATE DEPTH SHAPE..", now);
    }
    void SetSong(AppState& app, bool on, double now) {
        if (on == songOn_) return;
        songOn_ = on;
        DropPicture();
        if (!on) return;
        app.SetStatus("LAUNCHKEY KNOBS SONG: BPM, SWING, KEY, SCALE (THE KEY AND SCALE ALSO SET THE CHORD KEYS). FUNC = KNOBS 1");
        if (!overviewOn_) TempScreen("SONG", "BPM SWING KEY SCALE", now);
    }
    void SetArp(AppState& app, bool on, double now) {
        if (on == arpOn_) return;
        arpOn_ = on;
        half_ = 0;
        arpAcc_.fill(0);
        DropPicture();
        if (on) {
            browse_.kind = 0;
            if (!IsChordTrackIndex(app.seqCursorTrack)) app.seqCursorTrack = app.ChordTi();   // CHORD 2: the ARP of the chord track in use
            app.detailOpen = true; app.touchFollow = 4;
            arpOpenedLab_ = !app.ChordLabOpen();
            if (arpOpenedLab_) app.OpenTool(AppState::Tool::ChordLab);
            const ChordPlay& cp = ChordPlayOf(app.CurrentPattern(), app.chordLane);
            app.SetStatus(std::string("LAUNCHKEY ARP: KNOBS = MODE RATE GATE OCTAVES ORDER SMOOTH STEPS ROTATE (CHORD LAB > PLAY). NOW ") + ChordPlayModeName(cp.mode) + ". FUNC = KNOBS BACK");
            if (!overviewOn_) TempScreen("ARP KNOBS", ChordPlayModeName(cp.mode), now);   // overview: the ARP page's 8 knobs at once
        } else {
            if (arpOpenedLab_ && app.ChordLabOpen()) app.CloseTool(AppState::Tool::ChordLab);
            arpOpenedLab_ = false;
            app.SetStatus("LAUNCHKEY ARP: KNOBS BACK (THE CHORDS KEEP THEIR PLAY MODE)");
            if (!overviewOn_) TempScreen("KNOBS BACK", ChordPlayModeName(ChordPlayOf(app.CurrentPattern(), app.chordLane).mode), now);
        }
    }
    // An ARP knob turned: the lists move one entry per 3 detents, GATE 1 % per detent, SMOOTH on to the right / off to the left.
    void TurnArp(AppState& app, int i, int delta) {
        ChordPlay& cp = ChordPlayOf(app.CurrentPattern(), app.chordLane);
        if (i == 2) { cp.gate = static_cast<uint8_t>(std::clamp(cp.gate + delta, 10, 100)); return; }
        int& acc = arpAcc_[static_cast<size_t>(std::clamp(i, 0, lk::kArpAll - 1))];
        acc += delta;
        const int steps = acc / 3;
        if (steps == 0) return;
        acc -= steps * 3;
        auto step = [&](uint8_t& v, int n) { v = static_cast<uint8_t>(std::clamp(static_cast<int>(v) + steps, 0, n - 1)); };
        switch (i) {
            case 0: step(cp.mode, kNumChordPlayModes); break;
            case 1: { uint8_t rk = static_cast<uint8_t>(ChordPlayRateRank(cp.rate)); step(rk, kNumChordPlayRates); cp.rate = static_cast<uint8_t>(ChordPlayRateAt(rk)); break; }   // musical order
            case 3: { uint8_t o = static_cast<uint8_t>(cp.octaves - 1); step(o, 3); cp.octaves = static_cast<uint8_t>(o + 1); break; }
            case 4: step(cp.order, kNumChordPlayOrders); break;
            case 7: {   // ROTATE: one hit per 3 detents, round the loop (STEPS, or 16)
                const int loop = cp.stepLen >= 2 ? cp.stepLen : 16;
                cp.rotate = static_cast<uint8_t>((((cp.rotate % loop) + steps) % loop + loop) % loop);
                break;
            }
            case 6: {   // STEPS: OFF, 2 .. 16 (format 25)
                const int len = std::clamp((cp.stepLen < 2 ? 1 : cp.stepLen) + steps, 1, 16);
                cp.stepLen = static_cast<uint8_t>(len < 2 ? 0 : len);
                break;
            }
            default: cp.smooth = steps > 0; break;
        }
        cp.Clamp();
    }
    // Bottom pads 7 / 8 (the person's map of 2026-12-07): pad 7 = the preset list (synths and chord: the preset category; drums: the
    // kit), pad 8 = the sound in it (synths: a preset of the category; drums: the drum's sample in its kit). Mac test of 2026-12-08:
    // > sends nothing on a Mini, so each press loads at once (one Undo step each; the person: "pads pick and load at once").
    // Under the scene lock.
    struct Browse { int kind = 0, track = -1, cat = 0, item = 0; };   // kind 0 = nothing waits, 1 = pad 7's list, 2 = pad 8's list
    static std::vector<int> CategoryPresets(int cat) {   // the built-in presets of category `cat` (indexes into AllSynthPresets())
        std::vector<int> out;
        const auto& all = AllSynthPresets();
        for (size_t i = 0; i < all.size(); ++i) if (std::string(all[i].category) == kSynthCategories[std::clamp(cat, 0, kNumSynthCategories - 1)]) out.push_back(static_cast<int>(i));
        return out;
    }
    static std::string KitShort(const std::string& path) { const size_t sl = path.find_last_of('/'); return sl == std::string::npos ? path : path.substr(sl + 1); }
    void StepBrowse(AppState& app, int kind, double now) {
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        const lk::KnobOwner o = lk::OwnerOf(track);
        const bool remembered = browse_.track == track;   // this instrument's last pick (the category / preset it came from)
        char b[48];
        if (o == lk::KnobOwner::Sampler) { app.SetStatus("LAUNCHKEY: THE SAMPLER HAS NO PRESETS HERE (SAMPLE BROWSER: SOUND PANEL)"); TempScreen("SAMPLER", "NO PRESETS", now); return; }
        if (o == lk::KnobOwner::Drum) {
            const int scene = app.project.currentPattern;
            if (kind == 1) {   // the next kit
                const auto& kits = app.KitFolders();
                if (kits.empty()) { app.SetStatus("LAUNCHKEY: NO KITS IN kits/"); TempScreen("KIT", "NO KITS", now); return; }
                int cur = -1;
                for (size_t k = 0; k < kits.size(); ++k) if (kits[k] == app.TrackKitFolder(scene, track)) cur = static_cast<int>(k);
                const int i = (cur + 1) % static_cast<int>(kits.size());
                const std::string kit = kits[static_cast<size_t>(i)];
                browse_ = {1, track, 0, i};
                ConfirmBrowse(app, now);
                std::snprintf(b, sizeof b, "KIT %d/%d", i + 1, static_cast<int>(kits.size()));
                app.SetStatus("LAUNCHKEY " + std::string(b) + ": " + lk::Upper(KitShort(kit)) + " LOADED. PAD 7 = NEXT KIT, PAD 8 = NEXT SAMPLE, CMD+Z = BACK");
                TempScreen(b, lk::Upper(KitShort(kit)), now);
            } else {   // the drum's next sample in its kit
                const int n = app.SceneKitVariantCount(scene, track);
                if (n <= 0) { app.SetStatus("LAUNCHKEY: THIS DRUM HAS NO SAMPLES IN ITS KIT"); TempScreen("SAMPLE", "NONE", now); return; }
                const int cur = std::clamp(static_cast<int>(app.CurrentPattern().tracks[static_cast<size_t>(track)].defaultVariant), 0, n - 1);
                const int i = (cur + 1) % n;
                browse_ = {2, track, 0, i};
                ConfirmBrowse(app, now);
                std::snprintf(b, sizeof b, "SAMPLE %d/%d", i + 1, n);
                const std::string nm = lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)]));
                app.SetStatus("LAUNCHKEY " + nm + " " + b + ". CMD+Z = BACK");
                TempScreen(b, nm, now);
            }
            return;
        }
        // synths and the chord: pad 7 = the next category (its first preset), pad 8 = the next preset of the category
        int cat = remembered ? browse_.cat : 0, item = remembered ? browse_.item : -1;
        if (kind == 1) { cat = remembered ? (cat + 1) % kNumSynthCategories : 0; item = 0; }
        else item += 1;
        const std::vector<int> list = CategoryPresets(cat);
        if (list.empty()) { browse_ = {0, track, cat, 0}; TempScreen(kSynthCategories[cat], "EMPTY", now); return; }
        item = ((item % static_cast<int>(list.size())) + static_cast<int>(list.size())) % static_cast<int>(list.size());
        browse_ = {kind, track, cat, item};
        ConfirmBrowse(app, now);
        const std::string name = AllSynthPresets()[static_cast<size_t>(list[static_cast<size_t>(item)])].name;
        std::snprintf(b, sizeof b, "%s %d/%d", kSynthCategories[cat], item + 1, static_cast<int>(list.size()));
        app.SetStatus("LAUNCHKEY PRESET " + std::string(b) + ": " + lk::Upper(name) + ". PAD 7 = NEXT CATEGORY, PAD 8 = NEXT PRESET, CMD+Z = BACK");
        TempScreen(b, lk::Upper(name), now);
    }
    // Loads the pick in browse_ into the instrument it was made for (kind back to 0; track / cat / item stay for the next press).
    void ConfirmBrowse(AppState& app, double /*now*/) {
        const Browse c = browse_;
        browse_.kind = 0;
        if (c.track < 0 || c.track >= kNumTracks) return;
        const lk::KnobOwner o = lk::OwnerOf(c.track);
        Track& tr = app.CurrentPattern().tracks[static_cast<size_t>(c.track)];
        if (o == lk::KnobOwner::Drum && c.kind == 1) {
            const auto& kits = app.KitFolders();
            if (c.item < 0 || c.item >= static_cast<int>(kits.size())) return;
            const std::string kit = kits[static_cast<size_t>(c.item)];
            const int keep = app.seqCursorTrack;
            app.seqCursorTrack = c.track;   // LoadKitFolder changes the selected drum's own kit when it has one
            app.LoadKitFolder(kit);
            app.seqCursorTrack = keep;
        } else if (o == lk::KnobOwner::Drum) {
            if (c.item < 0 || c.item >= app.SceneKitVariantCount(app.project.currentPattern, c.track)) return;
            app.PushUndo();
            for (Step& st : tr.steps) st.variant = kAutoVariant;   // every step follows it, like a pick in the sample browser
            tr.defaultVariant = static_cast<uint8_t>(c.item);
            char b[32];
            std::snprintf(b, sizeof b, "SAMPLE %d", c.item + 1);
            app.SetStatus("LAUNCHKEY " + lk::Upper(lk::TrackName(tr)) + ": " + b);
        } else if (o == lk::KnobOwner::Synth || o == lk::KnobOwner::Chord) {
            const std::vector<int> list = CategoryPresets(c.cat);
            if (c.item < 0 || c.item >= static_cast<int>(list.size())) return;
            const SynthPresetData& pr = AllSynthPresets()[static_cast<size_t>(list[static_cast<size_t>(c.item)])];
            const bool chord = o == lk::KnobOwner::Chord;
            const int idx = chord ? AppState::ChordPatchIdx(ChordLaneOfTrack(c.track)) : c.track - kNumDrumTracks;
            app.PushSoundUndo();
            app.EditedPatch(chord, idx) = pr.patch;
            app.PushEditedPatchToEngine(chord, idx);
            app.SetStatus("LAUNCHKEY " + lk::Upper(lk::TrackName(tr)) + ": " + lk::Upper(pr.name));
        }
    }
    const Browse& BrowseState() const { return browse_; }
private:
    // REC MIDI: the keys write notes into the selected instrument while the loop plays (the Rec button; a job for own pad pages). Under the scene lock.
    // ---- what pads do (the program's pages and the person's) ----
    void SelectTrack(AppState& app, int t) {
        browse_.kind = 0;   // another instrument: a waiting choice is dropped
        app.seqCursorTrack = std::clamp(t, 0, kNumTracks - 1);
        app.detailOpen = true; app.touchFollow = 1;   // its sound controls come up in the DAW
        app.SetStatus("LAUNCHKEY: " + lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(app.seqCursorTrack)])));
    }
    static void ScenePad(AppState& app, int scene) {
        if (app.sequencer.IsSongModeActive()) { app.SelectScenePad(scene, false, false); desktop::LaunchOrSwitchScene(app, scene); }   // like a click in CHAIN
        else app.ScenePadInput(scene, AppState::PadGesture::Click);
    }
    void LfoPad(AppState& app, double now) {   // the selected instrument's LFO on / off
        const int track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        if (lk::LfoState(app, track) < 0) { app.SetStatus("LAUNCHKEY: DRUMS HAVE NO LFO"); return; }
        app.PushUndo();
        const int on = lk::ToggleLfo(app, track, lfoLast_[static_cast<size_t>(track)]);
        midimap::G().wantPanelTab = "OSC / LFO"; app.detailOpen = true;   // the DAW shows the LFO
        app.SetStatus(std::string("LAUNCHKEY LFO ") + (on ? "ON" : "OFF") + ": " + lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(track)])) +
                      (on ? ". RATE / DEPTH: OSC / LFO TAB" : ""));
        TempScreen(on ? "LFO ON" : "LFO OFF", "", now);
    }
    // The LIVE page's pads 7 / 8 / 15 / 16 (index 6, 7, 14, 15): choose fill, FILL, choose riser, RISER.
    void LivePad(AppState& app, int pad, double now) {
        if (pad == 6) {   // the next fill (like > beside FILL): RANDOM, then the drum breaks; or the next own fill sample
            if (app.liveFillSampleMode) app.StepLiveFill(1);
            else { const int n = kNumDrumBreaks + 1; app.rndBreakIndex = (std::clamp(app.rndBreakIndex, 0, n - 1) + 1) % n; }
            TempScreen("FILL", lk::Upper(FillName(app)), now);
        } else if (pad == 7) {   // FILL (a second press while queued cancels, like the button)
            if (app.LiveFillPending()) app.CancelLiveFill(); else app.ArmLiveFill();
        } else if (pad == 14) {   // the next riser (like > beside RISER)
            app.StepLiveRiser(1);
            TempScreen("RISER", lk::Upper(RiserName(app)), now);
        } else if (pad == 15) {   // RISER
            if (app.sequencer.IsRiserPending()) app.CancelPendingRiser(); else app.TriggerRiser();
        }
    }
    // Is the job "on" now (its pad lit bright; HOLD turns it off at the release only when it is)?
    bool PadOn(AppState& app, const lklayout::Pad& p) {
        using K = lklayout::PadKind;
        const int t = std::clamp(p.arg, 0, kNumTracks - 1);
        switch (p.kind) {
            case K::Select: return app.seqCursorTrack == t;
            case K::Mute: { AppState::ArmScope arm(app, app.ArmedScene()); return app.SwMuted(-1, t); }
            case K::Solo: { AppState::ArmScope arm(app, app.ArmedScene()); return app.SwSolo(-1, t); }
            case K::Lfo: return lk::LfoState(app, std::clamp(app.seqCursorTrack, 0, kNumTracks - 1)) > 0;
            case K::Stutter: return app.engine.GetMixer().repeaterWantOn;
            case K::Drop: { AppState::ArmScope arm(app, app.ArmedScene()); return app.SwDropOn(-1); }
            case K::RecMidi: return app.NoteRecArmed();
            case K::Fill: return app.LiveFillPending() || app.LiveFillActive();
            case K::Riser: return app.sequencer.IsRiserPending() || app.engine.Risers().AnyActive();
            case K::PlayStop: return app.sequencer.IsPlaying();
            case K::Scene: return app.sequencer.IsPlaying() ? app.sequencer.PlayPatternIndex() == p.arg : app.project.currentPattern == p.arg;
            case K::Chords: return app.project.ChordBankOn(app.chordLane) && app.sequencer.ChordSceneCur(app.chordLane) == p.arg && !app.ChordSceneEmpty(p.arg);
            case K::KnobPage: return CustomPage() != nullptr && custom_ == p.arg;
            case K::LayoutPick: return lklayout::G().layouts.current == p.arg;
            case K::PresetList: return browse_.kind == 1;
            case K::NextSound: return browse_.kind == 2;
            case K::BrowseAuto: return lkbrowse::G().autoOn;
            default: return false;
        }
    }
    // Does the job (a press; a HOLD pad also at its release).
    void RunPad(AppState& app, const lklayout::Pad& p, double now) {
        using K = lklayout::PadKind;
        const int t = std::clamp(p.arg, 0, kNumTracks - 1);
        switch (p.kind) {
            case K::None: return;
            case K::Select: SelectTrack(app, t); return;
            case K::Mute: { AppState::ArmScope arm(app, app.ArmedScene()); app.LiveSwitch(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t)); return; }
            case K::Solo: { AppState::ArmScope arm(app, app.ArmedScene()); app.LiveSwitch(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t)); return; }
            case K::Scene: ScenePad(app, std::clamp(p.arg, 0, kNumLiveScenes - 1)); return;
            case K::Chords: app.LaunchChordScene(std::clamp(p.arg, 0, kNumChordScenes - 1)); return;
            case K::RecMidi: ToggleRecMidi(app, now); return;
            case K::Lfo: LfoPad(app, now); return;
            case K::PresetList: StepBrowse(app, 1, now); return;
            case K::NextSound: StepBrowse(app, 2, now); return;
            case K::NextFill: LivePad(app, 6, now); return;
            case K::Fill: LivePad(app, 7, now); return;
            case K::NextRiser: LivePad(app, 14, now); return;
            case K::Riser: LivePad(app, 15, now); return;
            case K::Stutter: app.ToggleRepeater(); return;
            case K::Drop: { AppState::ArmScope arm(app, app.ArmedScene()); app.LiveSwitch(AppState::QueuedSwitch::Drop, 0); return; }
            case K::PlayStop: app.TransportToggle(); return;
            case K::Undo: app.SetStatus(app.Undo() ? app.lastUndoLabel : "NOTHING TO UNDO"); return;
            case K::Redo: app.SetStatus(app.Redo() ? app.lastUndoLabel : "NOTHING TO REDO"); return;
            case K::Apply: {   // like RANDOM / KIT > APPLY: the chosen typical beat (0 = a random one)
                const int idx = app.rndGenreIndex;
                if (idx <= 0) { std::uniform_int_distribution<int> pick(0, kNumGenrePatterns - 1); app.ApplyGenrePattern(pick(AppState::RngEngine())); }
                else if (idx - 1 < kNumGenrePatterns) app.ApplyGenrePattern(idx - 1);
                else { const auto& names = app.CustomPatternNamesCached(); const int ci = idx - 1 - kNumGenrePatterns;
                       if (ci >= 0 && ci < static_cast<int>(names.size())) app.ApplyCustomPattern(names[static_cast<size_t>(ci)]); }
                app.SetStatus("LAUNCHKEY: RANDOM APPLY");
                return;
            }
            case K::KnobPage: {   // straight to the person's knob page (STANDARD: knobs 1 / 2)
                if (const lklayout::Layout* l = lklayout::G().layouts.Cur(); l != nullptr && !KnobRing(*l, track_).empty()) {
                    const int n = static_cast<int>(KnobRing(*l, track_).size());
                    if (p.arg >= n) { app.SetStatus("LAUNCHKEY: NO KNOB PAGE " + std::to_string(p.arg + 1)); return; }
                    if (arpOn_) SetArp(app, false, now);
                    eqOn_ = lfoOn_ = songOn_ = false; knobPage_ = 0;
                    custom_ = p.arg;
                    DropPicture();
                    if (overviewOn_ && padMode_ != 0) peekUntil_ = now + kFuncPeek;
                    if (const lklayout::Page* cp = CustomPage()) app.SetStatus("LAUNCHKEY KNOBS " + cp->name);
                    return;
                }
                if (eqOn_ || lfoOn_ || songOn_) { eqOn_ = lfoOn_ = songOn_ = false; DropPicture(); }
                SetKnobPage(app, std::clamp(p.arg, 0, 1), now);
                return;
            }
            case K::LayoutPick: {
                lklayout::State& g = lklayout::G();
                if (p.arg >= static_cast<int>(g.layouts.list.size())) { app.SetStatus("LAUNCHKEY: NO LAYOUT " + std::to_string(p.arg + 1)); return; }
                ReleaseHolds(app, now);
                g.layouts.current = p.arg; ++g.version; g.dirty = true;
                custom_ = 0; customPad_ = 0;
                SyncPads();
                app.SetStatus("LAUNCHKEY LAYOUT " + g.layouts.list[static_cast<size_t>(p.arg)].name);
                return;
            }
            case K::Slices: case K::FitTo: case K::LayOut: SamplePad(app, p.kind, now); return;
            case K::BrowseHear: case K::BrowseAuto: case K::BrowseTake: case K::BrowseFav:   // on another page: they open the browser
                if (!BrowseOn()) OpenBrowse(app, now); else RunBrowsePad(app, p, now);
                return;
            case K::BrowseClose: if (BrowseOn()) RunBrowsePad(app, p, now); return;
            default: return;
        }
    }
    // A held HOLD pad when the pad page or the layout changes: its job goes off (no release would come for it).
    void ReleaseHolds(AppState& app, double now) {
        for (size_t i = 0; i < holdOn_.size(); ++i) if (holdOn_[i]) { holdOn_[i] = false; if (PadOn(app, holdJob_[i])) RunPad(app, holdJob_[i], now); }
    }
    // A pad's light: the person's colour (bright when on, its dim shade when off) or AUTO (the program's colours).
    void PadLight(AppState& app, const lklayout::Pad& p, int sel, int& col, bool& flash) {
        using K = lklayout::PadKind;
        flash = false;
        if (p.kind == K::None) { col = p.colour > 0 ? lk::PadDim(lk::PadPalette(p.colour)) : lk::kOff; return; }
        const bool on = PadOn(app, p);
        const int t = std::clamp(p.arg, 0, kNumTracks - 1);
        int bright = lk::kWhite, dim = lk::kDimWhite;
        switch (p.kind) {
            case K::Select: bright = lk::TrackPadColour(t, true); dim = lk::TrackPadColour(t, false); break;
            case K::Mute: {   // like the LIVE page: the colour while heard, its dark shade when muted, off with no notes
                AppState::ArmScope arm(app, app.ArmedScene());
                flash = app.SwQueued(AppState::QueuedSwitch::Mute, static_cast<uint16_t>(t));
                if (p.colour == 0 && !app.TrackHasNotes(app.project.currentPattern, t)) { col = lk::kOff; return; }
                const bool heard = !on && !(app.SwAnySolo(-1) && !app.SwSolo(-1, t));
                const int c = p.colour > 0 ? lk::PadPalette(p.colour) : lk::TrackPadColour(t, true);
                col = heard || flash ? c : lk::PadDim(c);
                return;
            }
            case K::Solo: bright = lk::TrackPadColour(t, true); dim = lk::TrackPadColour(t, false); flash = app.SwQueued(AppState::QueuedSwitch::Solo, static_cast<uint16_t>(t)); break;
            case K::Scene: bright = lk::kGreen; dim = SceneHasNotes(app.project.patterns[static_cast<size_t>(std::clamp(p.arg, 0, kNumPatterns - 1))]) ? lk::kGreenDim : lk::kOff;
                           flash = app.sequencer.IsPlaying() && app.sequencer.PendingScene() == p.arg; break;
            case K::Chords: bright = lk::kPurple; dim = app.ChordSceneEmpty(p.arg) ? lk::kOff : lk::kPurpleDim; flash = app.project.ChordBankOn(app.chordLane) && app.sequencer.PendingChordScene(app.chordLane) == p.arg; break;
            case K::RecMidi: bright = lk::kRed; dim = lk::kRedDim; flash = on; break;
            case K::Lfo: if (lk::LfoState(app, sel) < 0) { col = lk::kOff; return; } break;
            case K::Fill: flash = app.LiveFillPending(); break;
            case K::Riser: flash = app.sequencer.IsRiserPending(); break;
            case K::PresetList: case K::NextSound: flash = on; break;
            case K::Stutter: bright = lk::kRed; dim = lk::kRedDim; break;
            case K::Drop: bright = 57; dim = 59; break;
            case K::PlayStop: bright = lk::kGreen; dim = lk::kGreenDim; break;
            case K::Apply: bright = 13; dim = 15; break;
            case K::KnobPage: bright = lk::kAmber; dim = lk::kAmberDim; break;
            case K::LayoutPick: bright = 45; dim = 47; break;
            case K::BrowseHear: bright = dim = lk::kGreen; break;
            case K::BrowseAuto: bright = lk::kAmber; dim = lk::kGreenDim; break;
            case K::BrowseTake: bright = dim = lk::kWhite; break;
            case K::BrowseFav: bright = dim = lk::kPurple; break;
            case K::BrowseClose: bright = dim = lk::kRed; break;
            case K::Slices: case K::FitTo: case K::LayOut:
                if (lk::SampleTgtOf(app, sel) < -1) { col = lk::kOff; return; }   // a drum / a synth with no sample
                bright = dim = lk::kAmber; break;
            default: break;
        }
        if (p.colour > 0) { bright = lk::PadPalette(p.colour); dim = lk::PadDim(bright); }
        col = on || flash ? bright : dim;
    }
public:
    // The person's pad page at rest: its 16 pads, short names, the ones that are on inverted. Under the scene lock.
    void DrawPadsFor(AppState& app, lk::Bitmap& bm, double now) {
        const lklayout::PadPage* pp = CustomPadPage();
        std::array<lk::PadCell, 16> c;
        if (pp != nullptr)
            for (int i = 0; i < 16; ++i) {
                const lklayout::Pad& p = pp->pads[static_cast<size_t>(i)];
                lk::PadCell& cell = c[static_cast<size_t>(i)];
                cell.empty = p.kind == lklayout::PadKind::None;
                if (cell.empty) continue;
                lk::PadShort(p, cell.top, cell.bot);
                cell.on = PadOn(app, p);
                if (p.kind == lklayout::PadKind::Mute) cell.on = !cell.on && app.TrackHasNotes(app.project.currentPattern, std::clamp(p.arg, 0, kNumTracks - 1));   // like the pads: lit = heard
            }
        char right[16];
        const bool playing = app.sequencer.IsPlaying();
        std::snprintf(right, sizeof right, "%d BPM", static_cast<int>(std::lround(playing ? app.sequencer.PlayBpm() : app.CurrentPattern().bpm)));
        lk::DrawPadPage(bm, pp != nullptr ? pp->name : std::string("PADS"), right, c, std::fmod(now, 0.5) < 0.25);
    }
    // The job's words for the window and the status line: SELECT KICK, SCENE 3, KNOB PAGE 2. Reads track names: under the scene lock.
    static std::string PadJobName(AppState& app, const lklayout::Pad& p) {
        using K = lklayout::PadKind;
        std::string s = lk::PadKindName(p.kind);
        if (p.kind == K::Select || p.kind == K::Mute || p.kind == K::Solo)
            s += " " + lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(std::clamp(p.arg, 0, kNumTracks - 1))]));
        else if (lklayout::PadHasArg(p.kind)) s += " " + std::to_string(p.arg + 1);
        return s;
    }
private:
    void ToggleRecMidi(AppState& app, double now) {
        app.ToggleNoteRec();
        const bool on = app.NoteRecArmed();
        TempScreen(on ? "REC MIDI ON" : "REC MIDI OFF",
                   on ? lk::Upper(lk::TrackName(app.CurrentPattern().tracks[static_cast<size_t>(std::clamp(app.seqCursorTrack, 0, kNumTracks - 1))])) + " " + app.NoteRecSummary() : std::string(), now);
    }
    void TempScreen(const std::string& a, const std::string& b, double now) {   // two lines on the global temporary screen for a moment
        Out(lk::ConfigureDisplay(0x21, 0x01));
        Out(lk::DisplayText(0x21, 0, a));
        Out(lk::DisplayText(0x21, 1, lk::AsciiOnly(b) ? b : std::string("?")));
        Out(lk::ShowDisplay(0x21));
        knobAt_ = now;   // a temporary screen is up: the screen at rest waits
    }
    // The names the LIVE panel shows beside FILL and RISER.
    static std::string FillName(AppState& app) {
        if (app.liveFillSampleMode) return app.project.liveFillSamples.empty() ? std::string("NO SAMPLES") : app.LiveFillPicked();
        const auto& breaks = AllDrumBreaks();
        return app.rndBreakIndex <= 0 || breaks.empty() ? std::string("RANDOM") : std::string(breaks[std::min<size_t>(static_cast<size_t>(app.rndBreakIndex - 1), breaks.size() - 1)].name);
    }
    static std::string RiserName(AppState& app) {
        const int ri = app.rndRiserIndex - 1;
        if (app.rndRiserIndex <= 0) return "RANDOM";
        return ri < RiserPlayer::kMaxSounds && !app.engine.Risers().NameAt(ri).empty() ? app.engine.Risers().NameAt(ri) : std::string("NOT LOADED");
    }
    // Knob page 0 = FILTER RESO LEVEL PAN + the envelope / sample, 1 = REVERB .. PAN DEPTH: status line and a moment on the screen.
    void SetKnobPage(AppState& app, int page, double now) {
        if (page == knobPage_) return;
        knobPage_ = page;
        half_ = 0;
        app.SetStatus(page ? "LAUNCHKEY KNOBS 2: REVERB DELAY WIDTH SPREAD DRIVE CHORUS PAN RATE PAN DEPTH. FUNC = EQ"
                           : "LAUNCHKEY KNOBS 1: FILTER RESO LEVEL PAN + ENVELOPE / SAMPLE. FUNC = KNOBS 2");
        // The overview is up (instruments pads): FUNC goes straight to the next page's 8 knobs, no text screen (the person, 2026-12-08)
        if (overviewOn_) { DropPicture(); return; }   // every pad page has a picture screen at rest
        TempScreen(page ? "KNOBS 2: FX" : "KNOBS 1: SOUND", page ? "REVERB DELAY WIDTH.." : "FILTER RESO LEVEL..", now);
    }
    static constexpr bool kSendPadRgb = false;   // the RGB pad message (padID = the DAW note, assumed) changed nothing on a Mini
    void DropPicture() { heldTrack_ = -1; picKnob_ = -1; resendKnob_ = -1; restText_.clear(); overviewSent_.clear(); }
    void ShowKnob(const lk::Knob& kn, int k, bool show, int slot, int track) {
        const int target = 0x15 + k;
        const lk::KnobOwner o = lk::OwnerOf(track);
        Out(lk::ConfigureDisplay(target, 0x01));   // name + text value, and the Launchkey's own "raw value" screen off (bits 5, 6 clear)
        Out(lk::DisplayText(target, 0, lk::KnobName(slot, o == lk::KnobOwner::Drum || o == lk::KnobOwner::Sampler, kn.name)));   // the person's / the screen editor's name
        Out(lk::DisplayText(target, 1, kn.text));
        if (show) Out(lk::ShowDisplay(target));
    }

    Send send_;
    bool connected_ = false;
    std::array<int, kNumTracks> lfoLast_ = MakeLfoLast();   // each instrument's LFO target before it was switched off (CUTOFF first)
    static std::array<int, kNumTracks> MakeLfoLast() { std::array<int, kNumTracks> a{}; a.fill(1); return a; }
    bool eqOn_ = false;           // FUNC's third knob page: the knobs are the channel EQ of the selected instrument
    bool arpOn_ = false;          // the Arp button: the knobs are the CHORD's PLAY layer
    bool lfoOn_ = false;          // FUNC's LFO page (after the EQ): LFO RATE DEPTH SHAPE TARGET + 4 sound knobs
    bool songOn_ = false;         // FUNC's SONG page (the last): BPM SWING KEY SCALE
    int listSlot_ = -1, listAcc_ = 0;   // a list knob's detents not yet a whole step
    // the SEQ pad page
    int seqPage_ = 0;             // which 16 steps the pads are
    int seqSel_ = 0;              // the selected step (the last pad pressed): knobs 3-8 change it
    int seqHeld_ = -1;            // the step whose pad is held (a key then sets its note)
    bool seqFunc_ = false;        // FUNC: the instrument's knobs (HUMANIZE, SWING, LENGTH)
    std::array<int, 8> seqAcc_{}; // list knobs' detents not yet a whole step
    int lastKeyNote_ = -1;        // the last key played (a new step on a synth takes it)
    double seqUndoAt_ = -100.0;
    // HUMANIZE (like the LANE panel's button, the person 2026-12-09): the knob sets a percent, half a second after the last detent
    // the instrument's notes get a random push in time and velocity, always from the notes as they were before (not piled up).
    struct Humanize {
        int pct = 0, track = -1, scene = -1;
        bool pending = false;
        double at = 0.0;
        std::array<Step, kMaxSteps> base{}, written{};
        bool haveBase = false;
        void Forget() { haveBase = false; pct = 0; pending = false; }
    } hum_;
    bool arpOpenedLab_ = false;   // SetArp opened CHORD LAB (so Arp off closes it again)
    bool arpMomentary_ = false;   // the Arp button sent a 0 at release (a press, not a state)
    double arpOnAt_ = -100.0;     // when the Arp button last sent 127
    std::array<int, lk::kArpAll> arpAcc_{};   // detents not yet a whole step of a list knob
    Browse browse_;               // top pad 8 / bottom pad 8: the preset / sound waiting for >
    int padMode_ = 0;             // the pads (pad arrows): 0 = instruments, 1 = the LIVE mutes, fill and riser, 2 = scenes (top) and chords (bottom), 3 = SEQ, 4 = a page of the person's (CustomPadPage)
    std::string unknownSeen_;     // the last DAW-port message the app did not know (status line, tests)
    int countShown_ = 0;          // REC MIDI: the count-in number on the screen
    int knobPage_ = 0;            // the knob page: 0 = FILTER RESO LEVEL PAN A D S R, 1 = REVERB DELAY WIDTH SPREAD DRIVE CHORUS PAN RATE PAN DEPTH
    std::array<int, 16> padSent_{};
    std::string restText_;
    std::string overviewSent_;   // the knob overview last sent (its bitmap message), empty = send it again
    int overviewsSent_ = 0;
    bool overviewOn_ = true;
    int undoTrack_ = -1;
    double undoAt_ = -100.0;
    int picKnob_ = -1, picTrack_ = 0;   // the knob whose picture waits, -1 = none
    double knobAt_ = -100.0;   // when a knob last turned
    int resendKnob_ = -1, resendTrack_ = 0;   // the last picture sent, to send once more; -1 = none
    double picAt_ = -100.0;
    bool restPending_ = false;   // the screen at rest was written but not yet brought up
    int buttonsSent_ = -1;
    int half_ = 0;               // 4-knob mode: 0 = knobs 1-4 of the page on the knobs 1-4, 1 = its knobs 5-8
    bool halfLock_ = false;      // stepping pages inside the ▲ path: no halves
    int funcIdx_ = -1;           // which of FUNC's own pages is on the knobs, -1 = none (the arrows' page)
    bool arrowStep_ = false;
    bool backStep_ = false;
    bool browseWant_ = false, browseShown_ = false;   // the SAMPLES browser: asked to open (not open yet) / its screen is on the device
    double browseAt_ = -100.0;
    int browseSent_ = -1;                              // the browser's version last drawn
    int browsePage_ = 0;                               // the SAMPLES knob page (KNOB PAGES group SAMPLES)
    double browseHoldUntil_ = -1.0;                    // a SAMPLES knob's / pad's picture is up: the list waits until then
    static constexpr double kBrowseHold = 1.5;
    std::array<int, 3> browseAcc_{};                   // knob detents waiting (TYPE / SOURCE: one step per 3)      // ▲ is stepping back (the ▶ button's CC used inside only, never from the device)     // an arrow is stepping the ring through FUNC's code: no FUNC page toggle       // the PLAY / REC lights last sent
    int heldTrack_ = -1;   // the instrument whose knob picture holds the screen at rest, -1 = none (the text)
    double holdUntil_ = -1.0;            // the screen editor's SHOW IT: when a held picture goes, -1 = until something else
    bool previewWas_ = false;            // the screen editor's preview was on the device
    std::string previewSent_;            // what the preview last sent (sent again only when it changes)
    double previewAt_ = -100.0;          // when the preview last sent a picture
    int picturesSent_ = 0;
};

} // namespace t8
