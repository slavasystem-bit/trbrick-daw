#pragma once
// Core data types shared across the engine: steps, tracks, patterns, project.
// Kept as plain structs (no virtual dispatch) so the audio thread can copy
// small chunks of this cheaply and predictably.

#include "ArrangeTypes.h"
#include "ChannelMix.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <array>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
#include <cstdio>

namespace t8 {

constexpr int kMaxSteps        = 64;   // "up to 64 steps" per the spec
constexpr int kNumDrumTracks   = 6;    // Kick, Snare, Clap, Closed HH, Open HH, Perc
constexpr int kNumSynthTracks  = 3;
// Phase 6: one dedicated, genuinely POLYPHONIC track for chords (up to 4
// simultaneous notes -- see Step::chordSize/chordNotes below and
// ChordVoice.h) -- separate from, and untouched by, the 3 monophonic synth
// tracks above. Kept to exactly 1 for now (see ChordVoice's voice-pool
// size) rather than generalizing to N chord tracks -- one simultaneous
// chord/pad voice covers the overwhelming majority of groovebox use, and
// keeping this a single fixed slot (like the drum slots) avoids a second
// dynamic-count UI surface on top of the 3 synth tracks'.
// CHORD 2 (2026-12): a second chord track, a full copy of the first (own sound, PLAY layer, chord loop and chord bank). It is the
// 12th track, stored AFTER the sampler (index 11) so every older index (0..10) and every older project stays as it was; the UI
// shows it right after CHORD (see kTrackOrder).
constexpr int kNumChordTracks  = 2;
// v44.50: the SAMPLER is the 11th track, placed after the first chord so every older index (0..9) and every older project stays as it was.
constexpr int kNumSamplerTracks = 1;
constexpr int kNumTracks       = kNumDrumTracks + kNumSynthTracks + kNumChordTracks + kNumSamplerTracks; // 12
constexpr int kChordTrackIndex = kNumDrumTracks + kNumSynthTracks;   // 9
constexpr int kSamplerTrackIndex = kChordTrackIndex + 1;             // 10
constexpr int kChord2TrackIndex = kSamplerTrackIndex + 1;            // 11
// Chord tracks by "lane": lane 0 = CHORD (track 9), lane 1 = CHORD 2 (track 11). -1 / track -1 for anything else.
inline constexpr int ChordTrackOfLane(int lane) { return lane == 1 ? kChord2TrackIndex : kChordTrackIndex; }
inline constexpr int ChordLaneOfTrack(int track) { return track == kChordTrackIndex ? 0 : track == kChord2TrackIndex ? 1 : -1; }
inline constexpr bool IsChordTrackIndex(int track) { return ChordLaneOfTrack(track) >= 0; }
// The order the instruments are shown in (lists, mixer, menus): CHORD 2 right after CHORD, the sampler last.
constexpr int kTrackOrder[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 10};
// Where track `t` sits in kTrackOrder (its place on screen).
inline constexpr int TrackDisplayPos(int t) { return t == kChord2TrackIndex ? 10 : t == kSamplerTrackIndex ? 11 : t; }
// v44.22 (S1a): two kinds of scene slots share one array. The first kNumLiveScenes are the LIVE scenes (the jam sketch pad,
// like a TR-8 pattern bank). The next kNumBrickSlots are hidden slots, one per brick of the track: THROW copies the scene
// into a free brick slot, so a brick keeps its own notes and later edits of the LIVE scene do not change it.
constexpr int kNumLiveScenes   = 16;
constexpr int kNumBrickSlots   = 64;   // == kMaxChainSteps (static_assert below the chain definition)
constexpr int kNumPatterns     = kNumLiveScenes + kNumBrickSlots;   // every slot: live scenes + brick slots
// v44.23 (S1b): one more hidden slot after them holds the SOUND OF THE TRACK (only its sound parts matter: synth / chord patches, kick, kit,
// drum voices). It is never played and never listed by the loops over kNumPatterns.
constexpr int kTrackSoundSlot  = kNumPatterns;
constexpr int kNumSlotsTotal   = kNumPatterns + 1;
constexpr int kSampleRate      = 44100;
constexpr int kMaxKitVariants  = 8;    // alt takes per drum slot (kick_2.wav, kick_3.wav, ...)

// Chord = Phase 6's dedicated polyphonic track (see kNumChordTracks above
// and Step::chordSize/chordNotes) -- a genuine 3rd track type alongside
// Drum/Synth, not a special slotIndex on TrackType::Synth, so the existing
// per-synth-track code (Piano Roll's single-note editing, the 3 melodic
// randomizers, SynthNoteOn/Off's kNumSynthTracks-sized arrays) stays
// completely untouched and doesn't need to reason about multi-note steps.
enum class TrackType : uint8_t { Drum = 0, Synth = 1, Chord = 2, Sampler = 3 };
// v44.50: tracks whose steps carry ONE pitch (Step::note): the three synths and the sampler. The piano roll, note editing and the note
// field of the step editor treat them alike.
inline bool IsNoteTrackType(TrackType t) { return t == TrackType::Synth || t == TrackType::Sampler; }

// C2 part 3b: ChordOutputMode / ArpStyle (the CHORDS tab's baked STACK / ARPEGGIO) are gone: see ChordPlay below.

enum class DrumSlot : uint8_t {
    Kick = 0, Snare = 1, Clap = 2, ClosedHat = 3, OpenHat = 4, Perc = 5
};

inline const char* DrumSlotName(DrumSlot s) {
    switch (s) {
        case DrumSlot::Kick:      return "Kick";
        case DrumSlot::Snare:     return "Snare";
        case DrumSlot::Clap:      return "Clap";
        case DrumSlot::ClosedHat: return "ClosedHH";
        case DrumSlot::OpenHat:   return "OpenHH";
        case DrumSlot::Perc:      return "Perc";
    }
    return "?";
}
// Short filename stem used to find sample files in a kit folder, e.g. "kick.wav" / "kick_2.wav"
inline const char* DrumSlotFileStem(DrumSlot s) {
    switch (s) {
        case DrumSlot::Kick:      return "kick";
        case DrumSlot::Snare:     return "snare";
        case DrumSlot::Clap:      return "clap";
        case DrumSlot::ClosedHat: return "chh";
        case DrumSlot::OpenHat:   return "ohh";
        case DrumSlot::Perc:      return "perc";
    }
    return "?";
}

enum class Waveform : uint8_t { Sine = 0, Triangle = 1, Saw = 2, Square = 3 };
inline const char* WaveformName(Waveform w) {
    switch (w) {
        case Waveform::Sine:     return "Sine";
        case Waveform::Triangle: return "Tri";
        case Waveform::Saw:      return "Saw";
        case Waveform::Square:   return "Sqr";
    }
    return "?";
}

// One step in a track's pattern. Drum tracks use {active, accent, variant};
// synth tracks additionally use {note, lengthSteps, slide}.
constexpr uint8_t kAutoVariant = 255;   // Step::variant meaning "use the track's default sample"

// Chord tones one step can carry (v44.43: six, was four) and the size of the ChordVoice pool.
constexpr int kMaxChordVoices = 6;

struct Step {
    bool    active   = false;
    bool    accent   = false;   // louder / brighter hit, TR-8 style
    uint8_t variant  = 255;     // which alt sample to play (drum tracks) - index into kit variants; 255 = AUTO: the track's defaultVariant
    int8_t  note     = 60;      // MIDI note number (synth tracks), 60 = C4
    uint8_t lengthSteps = 1;    // note length in steps (synth tracks, for tied/held notes)
    bool    slide    = false;   // glide into this note from the previous one (synth tracks, 303-style)
    // Ratchet / step-repeat: 1 = a normal single hit (the default, and the
    // only value that existed before this field). 2/3/4 = retrigger this
    // step that many times, evenly spaced within its own duration, without
    // spilling into the next step -- the classic TR-8/Elektron "roll" for
    // quick live fills. See Sequencer::FireTick/RenderAndAdvance for the
    // sample-accurate sub-step scheduling this drives.
    uint8_t ratchet  = 1;        // 1..4

    // Phase 6: Chord track only (TrackType::Chord) -- ignored by Drum/Synth
    // steps exactly the way `note` is already ignored by Drum steps above.
    // chordSize=0 means "nothing to play" even if `active` is true (the
    // Sequencer's Chord branch checks this, not `active` alone, so an
    // accidentally-toggled-on empty chord step stays silent instead of
    // firing a phantom note) -- 1..6 means that many of chordNotes[] sound
    // together, using the SAME shared `active`/`accent`/`lengthSteps`/
    // `slide`/`ratchet` fields above for timing/feel, just like a normal
    // synth step. chordNotes defaults to a plain C major triad (root
    // position) purely so a step manually toggled on from the Sequencer
    // tab (which seeds chordSize=3 on first toggle -- see SequencerView.cpp)
    // has a sensible sound rather than silence; the Chords tab overwrites
    // both fields wholesale when applying a real progression.
    uint8_t chordSize = 0;                       // 0..kMaxChordVoices (v44.43: six voices, was four)
    std::array<int8_t, kMaxChordVoices> chordNotes{60, 64, 67, 71, 0, 0}; // MIDI notes, ascending

    // Step probability: the odds this step actually fires when its turn
    // comes up, checked once per trigger against a fresh random roll (see
    // Sequencer::FireTick). 100 = the old, only-ever-existing behavior
    // (always fires if active) -- every pre-existing pattern/save loads
    // with every step still firing every time, byte-for-byte the same as
    // before this field existed. Restricted to the 5 values a live
    // performer actually reaches for (100/75/50/25/0) rather than a free
    // 0-100 range, so it stays a single quick D-pad cycle to dial in
    // rather than a fiddly percentage; 0 is a legitimate value (step is
    // toggled on but never actually plays until raised back up -- useful
    // as a "silenced but still there" placeholder while composing).
    uint8_t probability = 100;   // one of 100/75/50/25/0

    // Step condition (trig condition): WHICH passes of the track's loop the step plays on, checked before the probability roll.
    // A pass is one run through the track's length, counted from PLAY / the scene's launch (in song mode: the brick's repeats).
    // cond is a StepCond; condA (1..condB) and condB (2, 3, 4 or 8) are only used by ONLY / ALL BUT ("plays on pass A of every B"
    // / "on every pass but A of every B"). Default ALWAYS = the step plays every pass, exactly as before this field existed.
    uint8_t cond  = 0;
    uint8_t condA = 4;   // default: the last of 4, so ALL BUT alone already means "every loop but the 4th"
    uint8_t condB = 4;

    // v39 microtiming: the hit is moved by nudge percent of a step (+ = later / laid back, - = earlier / pushed).
    // Negative values work on drum tracks only (the sequencer looks one tick ahead for them); synth and chord
    // tracks are clamped to >= 0. Stored in whole percent, -50..+50.
    int8_t nudge = 0;
    // v39 ghost note: a quiet in-between hit (velocity ~0.45, so the velocity-tone of the drums and synths makes it
    // darker as well). Mutually exclusive with accent.
    bool   ghost = false;
    // v40 free velocity 1..127 (the velocity lane of the drum / piano-roll editor). 0 = not set: the step then plays the
    // classic way (accent 1.0, ghost 0.45, else 0.8). When set it wins over both flags.
    uint8_t vel = 0;
};

enum class StepCond : uint8_t { Always = 0, Only = 1, AllBut = 2, First = 3, NotFirst = 4, Fill = 5, NotFill = 6 };
constexpr int kNumStepConds = 7;
constexpr uint8_t kStepCondBs[4] = {2, 3, 4, 8};
inline bool StepCondValidB(int b) { return b == 2 || b == 3 || b == 4 || b == 8; }
// Brings a loaded / edited condition into range (an unknown kind becomes ALWAYS, B snaps to 4, A into 1..B).
inline void StepCondSanitize(Step& s) {
    if (s.cond >= kNumStepConds) s.cond = 0;
    if (!StepCondValidB(s.condB)) s.condB = 4;
    s.condA = static_cast<uint8_t>(std::clamp(static_cast<int>(s.condA), 1, static_cast<int>(s.condB)));
}
inline bool StepHasCond(const Step& s) { return s.cond != 0 && s.cond < kNumStepConds; }
inline bool StepCondUsesFill(const Step& s) { return s.cond == static_cast<uint8_t>(StepCond::Fill) || s.cond == static_cast<uint8_t>(StepCond::NotFill); }
// Does the step's condition let it play on this pass? pass >= 0 (0 = the first pass), fill = a fill sounds right now.
inline bool StepCondPasses(const Step& s, int pass, bool fill) {
    pass = std::max(0, pass);
    const int b = StepCondValidB(s.condB) ? s.condB : 4;
    const int a = std::clamp(static_cast<int>(s.condA), 1, b);
    switch (static_cast<StepCond>(s.cond)) {
    case StepCond::Only:     return pass % b == a - 1;
    case StepCond::AllBut:   return pass % b != a - 1;
    case StepCond::First:    return pass == 0;
    case StepCond::NotFirst: return pass != 0;
    case StepCond::Fill:     return fill;
    case StepCond::NotFill:  return !fill;
    default:                 return true;
    }
}
// The short mark the grid prints on the cell: "4:4", "!4:4" (all but), "1ST", "!1ST", "FILL", "!FIL". Empty for ALWAYS.
inline void StepCondShort(const Step& s, char* buf, size_t n) {
    if (n == 0) return;
    buf[0] = 0;
    const int b = StepCondValidB(s.condB) ? s.condB : 4;
    const int a = std::clamp(static_cast<int>(s.condA), 1, b);
    switch (static_cast<StepCond>(s.cond)) {
    case StepCond::Only:     std::snprintf(buf, n, "%d:%d", a, b); break;
    case StepCond::AllBut:   std::snprintf(buf, n, "!%d:%d", a, b); break;
    case StepCond::First:    std::snprintf(buf, n, "1ST"); break;
    case StepCond::NotFirst: std::snprintf(buf, n, "!1ST"); break;
    case StepCond::Fill:     std::snprintf(buf, n, "FILL"); break;
    case StepCond::NotFill:  std::snprintf(buf, n, "!FIL"); break;
    default: break;
    }
}
// The same in words, for the info line.
inline void StepCondWords(const Step& s, char* buf, size_t n) {
    if (n == 0) return;
    const int b = StepCondValidB(s.condB) ? s.condB : 4;
    const int a = std::clamp(static_cast<int>(s.condA), 1, b);
    switch (static_cast<StepCond>(s.cond)) {
    case StepCond::Only:     std::snprintf(buf, n, "ONLY %d:%d - plays on loop %d of every %d", a, b, a, b); break;
    case StepCond::AllBut:   std::snprintf(buf, n, "ALL BUT %d:%d - plays on every loop but the %d%s of every %d", a, b, a, a == 1 ? "st" : a == 2 ? "nd" : a == 3 ? "rd" : "th", b); break;
    case StepCond::First:    std::snprintf(buf, n, "FIRST - plays only on the first loop after PLAY or a launch"); break;
    case StepCond::NotFirst: std::snprintf(buf, n, "NOT FIRST - plays on every loop but the first after PLAY or a launch"); break;
    case StepCond::Fill:     std::snprintf(buf, n, "FILL - plays only while a fill sounds (a BREAK, DROP or SAMPLE fill silences the drum steps anyway)"); break;
    case StepCond::NotFill:  std::snprintf(buf, n, "NOT FILL - silent while a fill sounds"); break;
    default:                 std::snprintf(buf, n, "ALWAYS - plays on every loop"); break;
    }
}

constexpr float kDefaultVelocity = 0.8f;
constexpr float kGhostVelocityValue = 0.45f;
inline float StepVelocity(const Step& s) {
    if (s.vel > 0) return static_cast<float>(s.vel) / 127.0f;
    return s.accent ? 1.0f : (s.ghost ? kGhostVelocityValue : kDefaultVelocity);
}
// What the grid shows: a free velocity counts as accent when it is at the top and as ghost when it is very soft.
inline bool StepIsAccent(const Step& s) { return s.vel > 0 ? s.vel >= 124 : s.accent; }
inline bool StepIsGhost(const Step& s) { return s.vel > 0 ? s.vel <= 60 : (s.ghost && !s.accent); }

// v44.52: how the sample of an instrument is played. The same six settings, the same card and the same ranges on a drum track and on the
// sampler (the sampler's patch carries them under its own names).  Defaults leave a drum sample exactly as recorded.
struct SampleEdit {
    float start = 0.0f;       // 0..0.95: where in the sample the sound starts (fraction of its length)
    float length = 1.0f;      // 0.02..1: how much of the rest plays (1 = to the end), faded out at the end
    float attackMs = 0.0f;    // 0..200; 0 = the sample's own start (drums keep their 0.6 ms click guard)
    int8_t fineCents = 0;     // -100..100
    int8_t gainDb = 0;        // -24..12
    bool reverse = false;
    // Sample KEY on a drum track (format 21): the track plays copies of its kit samples shifted by this many semitones that keep their
    // length, put into the scene's kit bank by AppState::SyncSceneKits (made off the audio thread). Saved as drumKey=, not in sedit=.
    // The SAMPLER and the SAMPLE engines keep their KEY in their own patch; there this field is not used.
    int8_t keySemi = 0;       // -12..12
    bool IsDefault() const { return start == 0.0f && length == 1.0f && attackMs == 0.0f && fineCents == 0 && gainDb == 0 && !reverse; }   // the sedit= fields (not KEY)
    bool operator==(const SampleEdit& o) const { return start == o.start && length == o.length && attackMs == o.attackMs && fineCents == o.fineCents && gainDb == o.gainDb && reverse == o.reverse && keySemi == o.keySemi; }
    bool operator!=(const SampleEdit& o) const { return !(*this == o); }
};

struct Track : ChannelMix {
    TrackType type = TrackType::Drum;
    std::string name;
    int slotIndex = 0; // DrumSlot index if type==Drum, synth index (0-2) if type==Synth

    std::array<Step, kMaxSteps> steps{};
    int length = 16;          // 1..kMaxSteps, this track's own pattern length (in steps of the track's grid, see TrackGrid)
    bool useOwnLength = false; // if false, follow the pattern's master length instead
    // Own grid (format 23): 0 = SCENE, the track follows the grid of its scene (Pattern::stepsPerBeat), as before. Otherwise the steps per
    // beat of the track's own grid (one of kGridChoices): its steps, its length, nudges and note lengths count in that grid while the
    // scene and the other tracks keep theirs (a bass in 1/8 triplets under drums in 1/16). The chord track always follows the scene.
    uint8_t grid = 0;

    // v44.55: EUCLID ON - the melody (or beat) of this track is kept in `euclidOrig` (only its active steps, with their step index) and the
    // steps of the track are DERIVED from it: the notes in order are spread over `euclidHits` hits evenly placed on `euclidSteps` steps
    // (rotated by `euclidRotate`), cycling through the notes when there are more hits than notes. Turning it off puts the original back.
    // See core/Euclid.h (EuclidMelodyApply) and AppState::EuclidMelodyOn / EuclidMelodyOff.
    bool euclidOn = false;
    uint8_t euclidHits = 3, euclidSteps = 8;
    int8_t euclidRotate = 0;
    std::vector<std::pair<uint8_t, Step>> euclidOrig;

    // v43.1: the sample variant (0-based) that steps without their own choice play -- new steps, genre beats, randomizers.
    // The default kit (acid_v2) starts with kick 1, snare 2, hat 1, perc 3.
    uint8_t defaultVariant = 0;
    // v44.26: a drum instrument can have a kit of its own (a folder like "kits/808"); empty = it plays from the kit of the scene.
    std::string kitFolder;

    // v39: this track's own swing (0..0.75) instead of the pattern's; < 0 = follow the pattern swing.
    float swing = -1.0f;
    bool  grooveOn = true;   // v42: this track follows the pattern's groove

    // volume / pan, sends, insert FX, autopan, stereo and the channel EQ: see ChannelMix (ChannelMix.h).
    bool  mute   = false;
    bool  solo   = false;

    // Drum-track-only voice shaping (ignored for synth tracks).
    float drumTune  = 0.0f; // semitones, -24..+24
    float drumDecay = 1.0f; // 0.25..2.0, see DrumVoiceParams::decay
    SampleEdit edit;        // v44.52: START / LENGTH / ATTACK / FINE / GAIN / REVERSE of the sample (same as the sampler's)
};

// Project-wide (not per-pattern) effects settings -- one shared delay
// engine and one shared reverb engine for the whole set, plus a master-bus
// distortion/drive stage. Individual tracks control how much of their own
// signal reaches the delay/reverb via ChannelMix::delaySend/reverbSend;
// these are the "how the effect itself sounds" knobs, deliberately global
// rather than per-pattern so dialing in a good delay/reverb once holds
// across the whole set instead of needing to be redone per pattern bank.
// Tempo-synced delay time divisions (FX tab's DELAY TIME row) -- fraction
// of a WHOLE NOTE (4 beats/one 4-4 bar), the standard way delay divisions
// are expressed. Straight divisions down to 1/16, plus 1/3, 1/6 and 1/12
// for a triplet feel and 3/4 for a dotted-half-ish stretch -- covers what
// a live performer would actually reach for without an overwhelming list.
// Longest first so DELAY TIME's Left/Right cycling reads top-to-bottom as
// "slower -> faster", matching how the row's value visibly shortens.
struct DelayDivision { const char* label; float wholeNoteFraction; };
constexpr DelayDivision kDelayDivisions[] = {
    {"1/1", 1.0f}, {"3/4", 0.75f}, {"1/2", 0.5f}, {"1/3", 1.0f / 3.0f},
    {"1/4", 0.25f}, {"1/6", 1.0f / 6.0f}, {"1/8", 0.125f}, {"1/12", 1.0f / 12.0f}, {"1/16", 0.0625f},
};
constexpr int kNumDelayDivisions = 9;
// Index 6 ("1/8") is the default -- at the default 120bpm this comes out
// to 0.25s, exactly matching FxSettings::delayTimeSec's old fixed default,
// so a fresh project sounds identical to before this became tempo-synced.
constexpr int kDefaultDelayDivisionIndex = 6;

// Converts a kDelayDivisions index + the current tempo into actual
// seconds for DelayEffect::Process to use. Clamped well inside
// DelayEffect's ~2.0s hard buffer ceiling (see Effects.cpp) so even an
// extreme combination (1/1 at a very low bpm) degrades to a long-but-safe
// echo instead of silently over-running the delay line.
inline float DelayDivisionSeconds(int index, float bpm) {
    index = std::clamp(index, 0, kNumDelayDivisions - 1);
    float safeBpm = std::max(20.0f, bpm);
    float secondsPerBeat = 60.0f / safeBpm;
    float seconds = kDelayDivisions[index].wholeNoteFraction * 4.0f * secondsPerBeat;
    return std::clamp(seconds, 0.02f, 1.9f);
}

// Repeater/stutter density (live performance; see Mixer::repeaterDensityIndex).
// Expressed as a fraction of ONE STEP (a 16th note, same "step" every other
// per-step feature in this app means) rather than a whole note like the
// delay divisions above -- a repeater's captured window is meant to be
// short (glitchy), so anchoring to the smallest existing musical unit
// keeps the numbers intuitive: "1" repeats a whole step, "1/16" repeats a
// sixteenth of one step, a very fast micro-stutter.
struct RepeaterDensity { const char* label; float stepFraction; };
constexpr RepeaterDensity kRepeaterDensities[] = {
    {"1", 1.0f}, {"1/2", 0.5f}, {"1/4", 0.25f}, {"1/8", 0.125f}, {"1/16", 0.0625f},
    // Longer capture windows (beat-repeat of 2 / 4 / 6 / 8 whole steps) --
    // appended AFTER the original five so the existing index order is unchanged.
    {"2", 2.0f}, {"4", 4.0f}, {"6", 6.0f}, {"8", 8.0f},
};
constexpr int kNumRepeaterDensities = 9;
// Order the desktop LIVE picker lists them in (shortest window first).
constexpr int kRepeaterDensityDisplayOrder[kNumRepeaterDensities] = {4, 3, 2, 1, 0, 5, 6, 7, 8};

// Master bus (see MasterChain.h, Limiter.h): the "finished track" chain
// (HPF -> 3-band tone -> tape-style saturation -> compressor -> stereo width -> mono bass),
// then master volume, the optional master DRIVE and the always-present look-ahead true-peak limiter.
struct MasterChainSettings {
    bool  chainOn   = false;   // HPF / tone / saturation / width / limiter
    int   chainPreset = -1;    // last preset applied (kMasterPresetNames), -1 = custom
    float hpfHz     = 20.0f;   // 20 = off
    float lowDb     = 0.0f;    // low shelf  @ 120 Hz, -9..+9
    float midDb     = 0.0f;    // bell       @ 1.5 kHz, -9..+9
    float highDb    = 0.0f;    // high shelf @ 9 kHz,  -9..+9
    float width     = 1.0f;    // 0 = mono, 1 = as is, 2 = extra wide
    float saturation= 0.0f;    // 0..1 soft tape / tube saturation
    bool  limiterOn = true;    // look-ahead true-peak limiter at the ceiling (independent of chainOn)
    float ceilingDb = -1.0f;   // -6..0 dBTP
    float monoBassHz = 120.0f; // everything below this is summed to the centre (0 = off); independent of chainOn

    bool  compOn    = false;   // the compressor works on its own, chain on or off
    int   compPreset= -1;      // GLUE / PUNCH / SOFT, -1 = custom
    float compThreshDb = -16.0f; // -40..0
    float compRatio = 2.0f;    // 1..10
    float compAttackMs = 25.0f;  // 1..100
    float compReleaseMs = 180.0f;// 20..800
    float compMakeupDb = 1.5f; // 0..12
    float compMix   = 1.0f;    // 0..1, below 1 = parallel compression
    float compScHpfHz = 80.0f; // high-pass in the detector only, so the bass does not trigger the pumping (20 = off)
};
constexpr int kNumCompPresets = 3;
constexpr int kNumMasterPresets = 4;
extern const char* const kCompPresetNames[kNumCompPresets];     // GLUE, PUNCH, SOFT
extern const char* const kMasterPresetNames[kNumMasterPresets];  // CLEAN, WARM, LOUD, LO-FI
void ApplyCompPreset(MasterChainSettings& m, int preset);
void ApplyMasterPreset(MasterChainSettings& m, int preset);

// Built-in kick (v34): a sine with an exponential pitch sweep and a short click, instead of (or on top of) the kit's
// sample. Project-wide like the rest of FxSettings.
struct KickSynthSettings {
    int   mode = 0;           // 0 = SAMPLE (kit kick only), 1 = SYNTH (built-in kick only), 2 = LAYER (both)
    float pitchHz = 52.0f;    // fundamental the sweep settles on, 35..90 Hz (ignored while keyLock is on)
    bool  keyLock = true;     // tune the fundamental to the project key's root note (40..80 Hz range)
    float sweep = 4.0f;       // start pitch = fundamental x sweep (1..10)
    float sweepMs = 40.0f;    // how fast the pitch falls, 5..150 ms
    float decayMs = 380.0f;   // time to -60 dB, 80..1200 ms
    float click = 0.30f;      // 0..1 noise transient
    float drive = 0.25f;      // 0..1 saturation of the body
    float level = 0.85f;      // 0..1, layer / synth level
};

// Sidechain pumps: up to kNumPumps independent "duckers". Each one is started by a SOURCE -- every hit / note-on of one
// instrument (track 0..kNumTracks-1, muted or not, so a muted kick can still drive it) or a steady beat (kPumpSourceEvery4 /
// 8 / 16, fired by the sequencer on the grid while it plays) -- and turns every instrument with a non-zero depth[] down by that
// much for a moment: down over ATTACK, stays down for HOLD, comes back over RELEASE (milliseconds, or a note length that follows
// the tempo when releaseDiv >= 0) along the chosen curve. Where several pumps duck one instrument, the deepest dip wins at every
// sample. See core/Pump.h for the envelope and AudioEngine::Render for where it is applied (pre-insert, on the raw dry buffer).
constexpr int kNumPumps = 4;
constexpr int kPumpSourceEvery4  = kNumTracks;       // a steady 1/4 beat, no instrument needed
constexpr int kPumpSourceEvery8  = kNumTracks + 1;
constexpr int kPumpSourceEvery16 = kNumTracks + 2;
constexpr int kNumPumpSources    = kNumTracks + 3;
enum class PumpCurve : int { Line = 0, Smooth = 1, Hard = 2 };
constexpr int kNumPumpCurves = 3;
// RELEASE as a note length (releaseDiv = index), in sixteenths: 1/32, 1/16, 1/8, 1/4, 1/2.
constexpr int kNumPumpReleaseDivs = 5;
inline float PumpReleaseDivSixteenths(int div) {
    static const float k[kNumPumpReleaseDivs] = {0.5f, 1.0f, 2.0f, 4.0f, 8.0f};
    return k[div < 0 ? 0 : (div >= kNumPumpReleaseDivs ? kNumPumpReleaseDivs - 1 : div)];
}
inline const char* PumpReleaseDivName(int div) {
    static const char* k[kNumPumpReleaseDivs] = {"1/32", "1/16", "1/8", "1/4", "1/2"};
    return k[div < 0 ? 0 : (div >= kNumPumpReleaseDivs ? kNumPumpReleaseDivs - 1 : div)];
}
struct PumpSettings {
    bool  on = false;
    int   source = 0;            // 0..kNumTracks-1 = that instrument's hits, kPumpSourceEvery4/8/16 = a steady beat
    float attackMs = 3.0f;       // 2..50: how fast it goes down (2 ms = the fastest that never clicks, see kPumpMinAttackMs)
    float holdMs = 0.0f;         // 0..500: how long it stays down
    float releaseMs = 100.0f;    // 10..1000: how long it takes to come back (when releaseDiv < 0)
    int   releaseDiv = -1;       // -1 = releaseMs, 0..kNumPumpReleaseDivs-1 = a note length that follows the tempo
    int   curve = 0;             // PumpCurve: the shape of the way back
    std::array<float, kNumTracks> depth{};   // 0..1 per instrument: how deep it is turned down (0 = not in this pump)
};
// The pumps of a new project: pump 1 is the classic Kick -> Bass at 50 % (off), which is what an old project's default
// sidechain (amount 0.5, release 0.2 s) converts to; the others are empty, with handy sources picked in advance.
inline std::array<PumpSettings, kNumPumps> DefaultPumps() {
    std::array<PumpSettings, kNumPumps> p{};
    p[0].source = 0;                         // Kick
    p[0].depth[kNumDrumTracks] = 0.5f;       // Bass (synth 1)
    p[1].source = 1;                         // Snare
    p[2].source = kPumpSourceEvery4;
    p[3].source = 2;                         // Clap
    return p;
}

struct FxSettings {
    // The actual value DelayEffect::Process reads, and what gets written
    // to the save file -- but no longer hand-tweaked directly. Continuously
    // recomputed from delayDivisionIndex (below) and the CURRENT pattern's
    // bpm every audio block (see Sequencer::RenderAndAdvance), so the
    // delay always tracks tempo changes/pattern switches automatically
    // instead of drifting out of sync with the music. An old save's raw
    // delayTimeSec is honored for exactly one block before being
    // overwritten by that sync, which is fine -- delayDivisionIndex's own
    // default reproduces the old fixed default at the old fixed bpm
    // anyway (see kDefaultDelayDivisionIndex above).
    float delayTimeSec   = 0.25f;
    // Which musical division DELAY TIME is set to -- see kDelayDivisions.
    // This, not delayTimeSec, is what the FX tab's DELAY TIME row actually
    // edits (Left/Right or, in this row's case, Up/Down cycles through
    // kDelayDivisions -- see FxView.cpp).
    int   delayDivisionIndex = kDefaultDelayDivisionIndex;
    float delayFeedback  = 0.35f;  // 0..0.9, how many repeats decay out
    float delayLevel     = 0.35f;  // 0..1, master return gain (0 = bypassed even if tracks send to it)
    float delayTone      = 0.7f;   // v37: 0..1, brightness of the repeats (0 dark, 1 bright)
    bool  delayPingPong  = false;  // v37: repeats bounce left / right
    float reverbSize     = 0.5f;   // 0..0.97, room size / decay length
    float reverbLevel    = 0.35f;  // 0..1, master return gain (0 = bypassed)
    float reverbDamp     = 0.5f;   // v37: 0..1, how fast the highs die away in the tail (0 bright, 1 dark)
    float reverbPreMs    = 12.0f;  // v37: 0..120 ms pre-delay
    float distortionDrive= 0.0f;   // 0..1, master-bus saturation amount

    // Sidechain "pumps" (replaces the old single Kick -> Bass sidechainEnabled / Amount / Release, see PumpSettings above).
    // Project-wide, like the rest of FxSettings. A project saved before the pumps existed is converted into pump 1 on load.
    std::array<PumpSettings, kNumPumps> pumps = DefaultPumps();

    MasterChainSettings master;     // master compressor + "finished track" chain
    KickSynthSettings kick;         // built-in kick synth (Kick track)
};

// The sample variant a drum step really plays.
inline int StepVariant(const Track& t, const Step& s) { return s.variant == kAutoVariant ? t.defaultVariant : s.variant; }

// v42 groove: a bar of 16 steps, each with a timing push (percent of a step, +- 50) and a velocity offset (in 1/127 units).
// It is a live layer on the pattern (Pattern::groove + grooveAmount): the sequencer adds amount * groove to every step of the
// tracks that have `grooveOn`, so the amount can be moved while playing and the steps themselves stay untouched
// (BAKE writes it into the steps). It repeats every 16 ticks, whatever the pattern length.
struct GrooveStep { int8_t nudge = 0; int8_t vel = 0; };
struct Groove {
    std::string name;
    std::array<GrooveStep, 16> steps{};
    bool IsFlat() const { for (const auto& g : steps) if (g.nudge != 0 || g.vel != 0) return false; return true; }
};

constexpr int kGridChoices[4] = {3, 4, 6, 8};          // valid Pattern::stepsPerBeat values
inline const char* GridLabel(int spb) { return spb == 8 ? "1/32" : spb == 6 ? "1/16T" : spb == 3 ? "1/8T" : "1/16"; }
inline int ClampGrid(int spb) { for (int g : kGridChoices) if (g == spb) return spb; return 4; }

// ---- Synth patch (moved above Pattern in v44.5.4: every scene carries its own sound) ----
// What an LFO (see SynthPatch below) modulates, if anything. Off is the
// default/fast-path -- SubtractiveSynth::Render skips the modulation math
// entirely when a patch's lfoTarget is Off, so patches that don't use
// this cost nothing extra. WtPosition (Phase 5b) is meaningful only for
// the Wavetable engine -- SubtractiveSynth/FMSynth simply never match it
// in their own target switches, so it's a safe no-op on those two engines
// (same convention FMSynth already established for Cutoff being a no-op
// there: shared field, per-engine relevance).
enum class LfoTarget : uint8_t { Off = 0, Cutoff = 1, Pitch = 2, Volume = 3, WtPosition = 4 };
inline const char* LfoTargetName(LfoTarget t) {
    switch (t) {
        case LfoTarget::Off:        return "OFF";
        case LfoTarget::Cutoff:     return "CUTOFF";
        case LfoTarget::Pitch:      return "PITCH";
        case LfoTarget::Volume:     return "VOLUME";
        case LfoTarget::WtPosition: return "WT POS";
    }
    return "?";
}
constexpr int kNumLfoTargets = 5;
// The one reader of what LfoTargetName writes (project files and preset files). v44.44: before, each reader had its own list
// and neither knew "WT POS", so an LFO on the wavetable position came back as OFF after a save. Case does not matter.
inline LfoTarget LfoTargetFromText(const std::string& s) {
    auto same = [](const std::string& a, const char* b) {
        size_t i = 0; for (; i < a.size() && b[i]; ++i) if (std::toupper(static_cast<unsigned char>(a[i])) != std::toupper(static_cast<unsigned char>(b[i]))) return false;
        return i == a.size() && b[i] == 0;
    };
    for (int i = 0; i < kNumLfoTargets; ++i) if (same(s, LfoTargetName(static_cast<LfoTarget>(i)))) return static_cast<LfoTarget>(i);
    return LfoTarget::Off;
}

// Phase 5: which DSP engine a given synth patch plays through. Lives ON
// SynthPatch (not a separate parallel array) so per-synth-slot engine
// choice reuses the existing "one patch per synth slot, project-wide"
// persistence/UI model -- see SynthVoice for the dispatch wrapper that
// actually reads this at NoteOn/Render time.
enum class SynthEngineType : uint8_t { Subtractive = 0, FM = 1, Wavetable = 2, Sample = 3 };   // v44.53: SAMPLE plays a sample of the project at the pitch of the note
constexpr int kNumSynthEngineTypes = 4;
inline const char* SynthEngineTypeName(SynthEngineType t) {
    switch (t) {
        case SynthEngineType::Subtractive: return "SUBTRACTIVE";
        case SynthEngineType::FM:          return "FM";
        case SynthEngineType::Wavetable:   return "WAVETABLE";
        case SynthEngineType::Sample:      return "SAMPLE";
    }
    return "?";
}

// One FM operator: a pure-sine phase-modulation oscillator. `ratio`
// multiplies the voice's base frequency (so ratio=1 tracks the played
// note, ratio=2 is an octave up, ratio=0.5 an octave down, etc. -- the
// classic DX7-style "coarse" control, here left continuous rather than
// integer-snapped for a wider timbral range). `level` is 0..1 and means
// different things depending on the operator's role in the currently
// selected algorithm (see FMSynth): output-volume weight for a carrier,
// or phase-modulation-index scale for a modulator. See FMSynth.h for the
// 4 fixed algorithms and how ratio/level are actually consumed.
struct FMOperator {
    float ratio = 1.0f;  // 0.25..16.0 -- wide enough for classic high-ratio
                          // bell/e-piano modulator ratios (e.g. 11, 14)
                          // without reaching all the way to a full DX7's
                          // 31.99 ceiling, which this simplified engine
                          // doesn't need.
    float level = 0.5f;  // 0..1
};

// v44.53: what the SAMPLE engine of a synth / chord track plays and how. Plain data (no std::string) so that a SynthPatch stays trivially
// copyable: the audio thread copies and compares patches (memcmp). The file is a name inside <project folder>/samples/; empty = none.
// The meaning of the fields is the one of SamplerPatch (see below); ATTACK / sustain / release come from the synth's own envelope.
struct SynthSample {
    static constexpr int kFileMax = 96;
    char file[kFileMax] = {};
    std::array<uint16_t, 32> marks{};   // HITS marks in 1/65535 of the whole sample, ascending
    float start = 0.0f;                 // 0..0.95
    float decay = 1.0f;                 // LENGTH: 0.02..1
    int8_t root = 60;
    int8_t tuneCents = 0;
    int8_t gainDb = 0;
    int8_t fitBars = -1;                // -1 off, 0 AUTO, 1 / 2 / 4 / 8 / 16
    uint8_t mode = 0;                   // 0 ONE-SHOT, 1 SLICES, 2 LOOP (a note starts the loop from its beginning)
    uint8_t slices = 8;                 // 4 / 8 / 16 / 32, 0 = HITS
    uint8_t markCount = 0;
    uint8_t reverse = 0;
    int8_t keySemi = 0;                 // Sample KEY (format 21): -12..12 semitones that keep the length (AppState::SampleForKey makes the copy)
    uint8_t pad_[3] = {};               // explicit, so that the struct has no padding bytes of unknown value
    // Writes the name (cut to what fits, the rest of the array cleared so that memcmp of two patches stays meaningful).
    void SetFile(const std::string& f) {
        std::memset(file, 0, sizeof(file));
        std::memcpy(file, f.data(), std::min<size_t>(f.size(), kFileMax - 1));
    }
    std::string File() const { size_t n = 0; while (n < kFileMax && file[n]) ++n; return std::string(file, n); }
    bool HasFile() const { return file[0] != 0; }
};

struct SynthPatch {
    Waveform waveform = Waveform::Saw;
    float cutoffHz   = 900.0f;   // filter cutoff
    float resonance  = 0.15f;    // 0..0.99
    float envAmount  = 0.5f;     // filter envelope amount, 0..1
    float attack     = 0.005f;   // seconds
    float decay      = 0.15f;    // seconds
    float sustain    = 0.6f;     // 0..1
    float release    = 0.08f;    // seconds
    float filterDecay= 0.2f;     // seconds, separate decay for the filter envelope (acid-style)
    float glideTime  = 0.0f;     // seconds, portamento
    float volume     = 0.50f;    // matches the Mixer tab's default synth-channel fader level

    // Live automation LFO (Phase 3) -- one simple, free-running LFO per
    // synth voice, modulating a single selectable parameter continuously
    // during playback. Deliberately just 4 knobs (target/rate/depth/
    // shape), not a step-sequenced automation lane -- see
    // SubtractiveSynth::Render for how each target is actually applied.
    LfoTarget lfoTarget = LfoTarget::Off;
    float lfoRateHz = 2.0f;             // 0.05..20 Hz
    float lfoDepth  = 0.3f;             // 0..1, how strongly it modulates the target
    Waveform lfoShape = Waveform::Sine; // reuses the oscillator's own Waveform enum/shapes

    // Phase 5: which engine this patch plays through, and the FM-specific
    // parameters (ignored by SubtractiveSynth, and vice versa for the
    // fields above being ignored by FMSynth -- both engines share the
    // ADSR/glide/volume/LFO fields above so switching engineType on an
    // existing patch keeps its envelope/LFO feel intact). Defaults keep
    // every pre-Phase-5 patch (presets, saved projects) unchanged.
    SynthEngineType engineType = SynthEngineType::Subtractive;
    int fmAlgorithm = 0;              // 0..3, see FMSynth::kNumFmAlgorithms
    std::array<FMOperator, 4> fmOps{};
    float fmIndexScale = 8.0f;        // v44: modulation range in CYCLES per unit of modulator level (the phase is added in cycles, so 8 = up to 50 rad: the original, very dense
                                      // range, kept for old patches; 0.25..2 gives the usual FM bell / piano / bass indices)
    float fmModEnv = 0.0f;            // v44: 0..1 how much the modulation depth follows the amp envelope (0 = constant, as before; 1 = the sound gets
                                      // darker as the note fades -- what makes FM bells and electric pianos ring instead of buzzing)

    // Phase 5b: Wavetable-engine-specific parameters (ignored by the other
    // two engines). `wavetableBank` selects which built-in single-cycle
    // wavetable set to scan through (see Wavetables.h), `wtPosition` is
    // where in that bank to read from (0=first frame, 1=last frame,
    // continuously interpolated in between -- the classic wavetable
    // "scan" knob). WavetableSynth reuses cutoffHz/resonance/envAmount/
    // filterDecay above for its own post-oscillator filter -- same filter
    // block as SubtractiveSynth, just fed by a wavetable lookup instead of
    // a formulaic waveform -- so those fields do double duty across both
    // engines rather than needing a separate copy.
    int wavetableBank = 0;     // 0..kNumWavetableBanks-1
    float wtPosition = 0.0f;   // 0..1

    // v26 "thickening" -- every default means OFF, so older patches / projects sound exactly as before.
    // Shared by all three engines (applied around the engine in SynthVoice):
    int   unisonVoices  = 1;      // 1..kMaxUnisonVoices detuned copies of the voice
    float unisonDetune  = 0.25f;  // 0..1  (1 = the outer copies are +-40 cents)
    float unisonSpread  = 0.7f;   // 0..1  stereo width of the copies
    float subLevel      = 0.0f;   // 0..1  sine / square oscillator below the note
    int   subOctave     = 1;      // 1 or 2 octaves below
    float noiseLevel    = 0.0f;   // 0..1
    float drive         = 0.0f;   // 0..1  soft saturation after the filter
    bool  phaseSync     = false;  // v30: restart the oscillator phases on every new note (with a ~1.5 ms declick duck)
    // Subtractive engine only:
    Waveform osc2Wave   = Waveform::Saw;
    float osc2Level     = 0.0f;   // 0..1  second oscillator (0 = off)
    int   osc2Semi      = 0;      // -24..+24
    int   osc2Detune    = 7;      // cents -50..+50
    bool  filter24      = false;  // false = 12 dB / oct, true = 24 dB / oct
    bool  acid          = false;  // v37: ACID filter (diode-style, accent opens the filter, linear 60 ms slide); overrides filter24
    float drift         = 0.0f;   // v37: 0..1 slow analog wander of pitch and cutoff (all engines' pitch is untouched, see SubtractiveSynth)
    float keytrack      = 0.0f;   // 0..1  cutoff follows the played note
    // v44.53: the SAMPLE engine (engineType == Sample): the sample and how it plays. Ignored by the other engines.
    SynthSample sample;
};

// v44.50: the sound of the SAMPLER track. One sample per scene (a file name inside the project's samples/ folder; empty = none).
// ONE-SHOT plays the sample at the pitch of the step's note (`root` plays it unchanged); later modes add slices and loops.
constexpr float kSamplerFilterOpenHz = 20000.0f;   // the top of the sampler's CUTOFF: OPEN, the filter is out of the sound
constexpr int kNumSamplerFilterTypes = 4;
constexpr float kSamplerReleaseEnd = 4.0f;       // the top of the sampler's RELEASE: END, the sample plays to its end
constexpr int kNumSamplerLfoTargets = 4, kNumSamplerLfoShapes = 4;
inline const char* SamplerLfoTargetName(int t) { static const char* const n[kNumSamplerLfoTargets] = {"OFF", "CUTOFF", "PITCH", "VOLUME"}; return t >= 0 && t < kNumSamplerLfoTargets ? n[t] : "OFF"; }
inline const char* SamplerLfoShapeName(int t) { static const char* const n[kNumSamplerLfoShapes] = {"SINE", "TRI", "SAW", "SQUARE"}; return t >= 0 && t < kNumSamplerLfoShapes ? n[t] : "SINE"; }
inline const char* SamplerFilterTypeName(int t) { static const char* const n[kNumSamplerFilterTypes] = {"LOW 12", "LOW 24", "ACID", "HIGH 12"}; return t >= 0 && t < kNumSamplerFilterTypes ? n[t] : "LOW 12"; }
struct SamplerPatch {
    std::string file;            // name inside <project folder>/samples/, empty = no sample
    int8_t root = 60;            // MIDI note that plays the sample at its original pitch
    float start = 0.0f;          // 0..0.95, where in the sample the sound starts (fraction of its length)
    float attackMs = 1.0f;       // 0..2000 (ENV ATTACK; up to 200 before format 17)
    float decay = 1.0f;          // 0.02..1: fraction of the sample that plays (1 = to the end), faded out at the end
    bool poly = false;           // false: a new hit cuts the previous one (mono); true: up to 4 hits sound together
    bool reverse = false;
    int8_t tuneCents = 0;        // v44.51: -100..100 (fine tune, on top of the note)
    int8_t gainDb = 0;           // v44.51: -24..12 (library samples come at any level)
    // v44.52: ONE-SHOT (a note plays the sample at its pitch), SLICES (the played part is cut into `slices` equal parts: ROOT plays the
    // first, ROOT+1 the second ...; no transposing) and LOOP (the sample plays by itself with the scene, over whole bars).
    uint8_t mode = 0;            // 0 ONE-SHOT, 1 SLICES, 2 LOOP
    uint8_t slices = 8;          // 4, 8, 16 or 32 equal parts, or 0 = HITS: the parts run between the marks below (v44.52.1)
    // v44.52.1: marks of the HITS slices, in 1/65535 of the whole sample, ascending; slice i runs from mark i to mark i + 1 (the last to the
    // end of the played part). Found by the program (FIND HITS) and corrected by hand on the waveform.
    uint8_t markCount = 0;
    std::array<uint16_t, 32> marks{};
    int8_t fitBars = -1;         // -1 = native speed, 0 = AUTO (the nearest whole number of bars at the project tempo), 1 / 2 / 4 / 8 / 16 bars
    // Sampler FILTER (format 15): the same filter as the synths, on every hit of the SAMPLER track. The defaults leave it out of the
    // sound (cutoff at kSamplerFilterOpenHz, the very top, no resonance), so a project from before plays exactly as it did. The SAMPLE
    // engine of a synth never uses these: it has the synth's own filter.
    float cutoffHz = kSamplerFilterOpenHz;   // 20..20000 Hz (the top = OPEN)
    float resonance = 0.0f;      // 0..0.99
    uint8_t filterType = 0;      // 0 LOW 12, 1 LOW 24, 2 ACID, 3 HIGH 12
    float filterEnv = 0.0f;      // 0..1: how far each hit opens the filter (ENV AMT)
    float filterDecay = 0.2f;    // 0.01..2 s: how fast it closes again (F.DECAY)
    float keytrack = 0.0f;       // 0..1: higher notes open it further
    // Sampler ENV + LFO (format 17). ENV: the level of each hit: ATTACK (attackMs above), DECAY to SUSTAIN, held while the step lasts,
    // then RELEASE. RELEASE at the top (kSamplerReleaseEnd) = END: the step's length is not used and the sample plays to its end, which
    // with SUSTAIN 100 % is exactly the sampler from before. A LOOP keeps playing and is not shaped by the ENV (the LFO does move it).
    float envDecay = 0.3f;       // 0.005..4 s
    float sustain = 1.0f;        // 0..1
    float release = kSamplerReleaseEnd;   // 0.005..4 s, kSamplerReleaseEnd = END
    uint8_t lfoTarget = 0;       // 0 OFF, 1 CUTOFF, 2 PITCH, 3 VOLUME
    float lfoRate = 2.0f;        // 0.05..20 Hz
    float lfoDepth = 0.3f;       // 0..1
    uint8_t lfoShape = 0;        // 0 SINE, 1 TRIANGLE, 2 SAW, 3 SQUARE
    // Sample KEY (format 18; the SAMPLE engines of the synths too since format 21): the SAMPLER track plays a copy of the sample shifted by this many semitones that keeps its length (and so
    // its tempo), prepared off the audio thread (core/PitchShift.h, AppState::SampleForKey). Notes, ROOT and FINE still pitch it like a record.
    int8_t keySemi = 0;          // -12..12
    bool EnvLfoIsDefault() const { return envDecay == 0.3f && sustain == 1.0f && release == kSamplerReleaseEnd && lfoTarget == 0 && lfoRate == 2.0f && lfoDepth == 0.3f && lfoShape == 0; }
    bool ReleaseIsEnd() const { return release >= kSamplerReleaseEnd; }
    bool FilterIsDefault() const { return cutoffHz == kSamplerFilterOpenHz && resonance == 0.0f && filterType == 0 && filterEnv == 0.0f && filterDecay == 0.2f && keytrack == 0.0f; }
    bool operator==(const SamplerPatch& o) const {
        return file == o.file && root == o.root && start == o.start && attackMs == o.attackMs && decay == o.decay && poly == o.poly && reverse == o.reverse && tuneCents == o.tuneCents && gainDb == o.gainDb
            && mode == o.mode && slices == o.slices && fitBars == o.fitBars && markCount == o.markCount && std::equal(marks.begin(), marks.begin() + markCount, o.marks.begin())
            && cutoffHz == o.cutoffHz && resonance == o.resonance && filterType == o.filterType && filterEnv == o.filterEnv && filterDecay == o.filterDecay && keytrack == o.keytrack
            && envDecay == o.envDecay && sustain == o.sustain && release == o.release && lfoTarget == o.lfoTarget && lfoRate == o.lfoRate && lfoDepth == o.lfoDepth && lfoShape == o.lfoShape
            && keySemi == o.keySemi;
    }
    bool operator!=(const SamplerPatch& o) const { return !(*this == o); }
};

// v44.53: the SAMPLE engine of a synth keeps its settings in a SynthSample (plain data); the editor and the voice work with a SamplerPatch.
// ATTACK is the synth's own envelope there (attackMs 0), the voice is mono (a new note always restarts the sample).
inline void FillSamplerPatch(SamplerPatch& p, const SynthSample& s) {   // everything but the file name (no allocation: for the audio thread)
    p.root = s.root; p.start = s.start; p.attackMs = 0.0f; p.decay = s.decay; p.poly = false; p.reverse = s.reverse != 0;
    p.tuneCents = s.tuneCents; p.gainDb = s.gainDb; p.mode = s.mode; p.slices = s.slices; p.markCount = s.markCount; p.marks = s.marks; p.fitBars = s.fitBars;
    p.keySemi = s.keySemi;
}
inline SamplerPatch ToSamplerPatch(const SynthSample& s) { SamplerPatch p; FillSamplerPatch(p, s); p.file = s.File(); return p; }
inline void FromSamplerPatch(SynthSample& s, const SamplerPatch& p) {
    s.SetFile(p.file); s.root = p.root; s.start = p.start; s.decay = p.decay; s.reverse = p.reverse ? 1 : 0;
    s.tuneCents = p.tuneCents; s.gainDb = p.gainDb; s.mode = p.mode; s.slices = p.slices; s.markCount = p.markCount; s.marks = p.marks; s.fitBars = p.fitBars;
    s.keySemi = static_cast<int8_t>(std::clamp<int>(p.keySemi, -12, 12));
}

// C2 (CHORD LAB v2, the PLAY layer): HOW the chords of a scene sound. The chord steps hold only WHAT sounds (the notes and how long);
// the sequencer plays them through these settings at playback, so the loop, a live chord and the lab all go through one performer.
// The default (STACK, gate 100 %, 1 octave, voices as written) plays exactly as before the layer existed.
enum class ChordPlayMode : uint8_t { Stack = 0, Arp = 1, Strum = 2, Rhythm = 3 };
constexpr int kNumChordPlayModes = 4;
inline const char* ChordPlayModeName(int m) {
    static const char* const k[kNumChordPlayModes] = {"STACK", "ARP", "STRUM", "RHYTHM"};
    return k[std::clamp(m, 0, kNumChordPlayModes - 1)];
}
// Rates are saved by index, so new ones are added at the end: 5 = 1/16T, 6 = 1/8T (format 25). Lists show them in musical order
// (ChordPlayRateAt / ChordPlayRateRank): 1/32, 1/16T, 1/16, 1/8T, 1/8, 1/4, 1/2.
constexpr int kNumChordPlayRates = 7;
inline const char* ChordPlayRateName(int r) {
    static const char* const k[kNumChordPlayRates] = {"1/32", "1/16", "1/8", "1/4", "1/2", "1/16T", "1/8T"};
    return k[std::clamp(r, 0, kNumChordPlayRates - 1)];
}
inline double ChordPlayRateBeats(int r) {   // a quarter note is one beat
    static const double k[kNumChordPlayRates] = {0.125, 0.25, 0.5, 1.0, 2.0, 1.0 / 6.0, 1.0 / 3.0};
    return k[std::clamp(r, 0, kNumChordPlayRates - 1)];
}
inline int ChordPlayRateAt(int rank) {   // the rate at place `rank` of the musical order, shortest first
    static const int k[kNumChordPlayRates] = {0, 5, 1, 6, 2, 3, 4};
    return k[std::clamp(rank, 0, kNumChordPlayRates - 1)];
}
inline int ChordPlayRateRank(int r) {   // the place of rate `r` in the musical order
    static const int k[kNumChordPlayRates] = {0, 2, 4, 5, 6, 1, 3};
    return k[std::clamp(r, 0, kNumChordPlayRates - 1)];
}
// PEDAL (format 25): the lowest note comes back between all the others, 1-3-1-5-1-8
constexpr int kNumChordPlayOrders = 5;
inline const char* ChordPlayOrderName(int o) {
    static const char* const k[kNumChordPlayOrders] = {"UP", "DOWN", "UP-DN", "RND", "PEDAL"};
    return k[std::clamp(o, 0, kNumChordPlayOrders - 1)];
}
struct ChordPlay {
    uint8_t mode = 0;      // ChordPlayMode
    uint8_t rate = 1;      // index into ChordPlayRate*: ARP / RHYTHM = one hit per rate, STRUM = the time from the first note to the last
    uint8_t gate = 100;    // 10..100 %: how long a note holds of its hit (STACK / STRUM: of the chord)
    uint8_t octaves = 1;   // 1..3: ARP climbs this many octaves; the other modes double the chord this many octaves up (6 voices at most)
    uint8_t order = 0;     // ARP and STRUM: UP / DOWN / UP-DN / RND
    bool smooth = false;   // SMOOTH VOICES: each chord takes the inversion nearest the chord before it
    // STEPS (format 25), ARP and RHYTHM: the hits of a chord follow a pattern of stepLen steps (0 = off, every hit plays; 2..16).
    // Bit i of stepMask = step i plays; a cleared bit is a rest. The pattern starts again with each chord; a rest does not move the ARP
    // order on (after it comes the note that hit would have had).
    uint8_t stepLen = 0;
    uint16_t stepMask = 0xFFFF;
    // ROTATE (format 26), ARP and RHYTHM: the whole figure (the notes in ORDER and the STEPS rests) moves this many hits later
    // around its loop, like EUCLID's ROTATE: hit k plays what hit k - rotate played (the first hits: the end of the loop). 0..15.
    uint8_t rotate = 0;
    bool StepPlays(int hit) const { return stepLen < 2 || ((stepMask >> (((hit % stepLen) + stepLen) % stepLen)) & 1u) != 0; }
    bool IsDefault() const { return mode == 0 && gate == 100 && octaves == 1 && !smooth; }
    bool operator==(const ChordPlay& o) const { return mode == o.mode && rate == o.rate && gate == o.gate && octaves == o.octaves && order == o.order && smooth == o.smooth && stepLen == o.stepLen && stepMask == o.stepMask && rotate == o.rotate; }
    bool operator!=(const ChordPlay& o) const { return !(*this == o); }
    void Clamp() {
        mode = static_cast<uint8_t>(std::min<int>(mode, kNumChordPlayModes - 1));
        rate = static_cast<uint8_t>(std::min<int>(rate, kNumChordPlayRates - 1));
        gate = static_cast<uint8_t>(std::clamp<int>(gate, 10, 100));
        octaves = static_cast<uint8_t>(std::clamp<int>(octaves, 1, 3));
        order = static_cast<uint8_t>(std::min<int>(order, kNumChordPlayOrders - 1));
        stepLen = static_cast<uint8_t>(stepLen < 2 ? 0 : std::min<int>(stepLen, 16));
        rotate = static_cast<uint8_t>(std::min<int>(rotate, 15));
    }
};

struct Pattern {
    std::string name = "PTN";
    int masterLength = 16; // 1..kMaxSteps
    float bpm = 120.0f;
    float swing = 0.0f;    // 0..0.75, delays every 2nd 16th note
    StepParams params;     // v44.39: parameter rows of a LIVE scene (the same as a brick's), over one pass of the scene; a brick's own are in its ChainStep
    Groove groove;               // v42: the groove layer (timing + velocity per step of the bar)
    float grooveAmount = 0.0f;   // 0..1; 0 = no groove
    // v43 grid: steps per beat. 4 = 1/16 notes (the classic grid), 8 = 1/32, 6 = 1/16 triplets, 3 = 1/8 triplets.
    // A bar is 4 beats = 4 * stepsPerBeat steps. BPM always counts quarter notes.
    int stepsPerBeat = 4;
    // Key / scale the chord track (and, after an ADJUST, the melodic tracks) of
    // this scene were written in; -1 = unknown. Changing the project key does
    // NOT touch written chords -- "ADJUST TO SCALE" uses this as the source.
    int8_t chordsKey = -1;
    int8_t chordsScale = -1;
    ChordPlay chordPlay;         // C2: how the chord track of this scene is played (the PLAY layer)
    // CHORD 2: the same three for the second chord track (format 24)
    int8_t chords2Key = -1;
    int8_t chords2Scale = -1;
    ChordPlay chord2Play;
    // v44.5 arrangement habits of the scene: its role (a tag) and the fill it usually ends with.
    SceneRole role = SceneRole::None;
    FillRule fill;
    // Live decks: the tempo when this scene is launched while another one plays. JUMP (default, as before) = its own bpm from its first
    // beat; KEEP = it plays on at the tempo that is playing, like a continuation of the same song (`bpm` itself is not changed);
    // RAMP = while its launch waits, the tempo glides from the one that plays to its own, and it starts at its own (format 20).
    enum : uint8_t { kLaunchTempoJump = 0, kLaunchTempoKeep = 1, kLaunchTempoRamp = 2, kNumLaunchTempo = 3 };
    uint8_t launchTempo = kLaunchTempoJump;
    // v44.5.4: the SOUND belongs to the scene - the three synth patches, the chord patch, the built-in kick and the drum kit
    // (kitFolder empty = the project's kit, Project::kitFolder). Drum tune / decay already live in the tracks.
    std::array<SynthPatch, kNumSynthTracks> synthPatches{};
    SynthPatch chordPatch;
    SynthPatch chord2Patch;      // CHORD 2 (format 24)
    SamplerPatch samplerPatch;   // v44.50: the sample of the sampler track and how it plays
    KickSynthSettings kick;
    std::string kitFolder;
    // v44.24: for a brick slot, the parts of the sound (bit = part, see SoundParts.h) that are the brick's OWN: they do not follow the sound
    // of the track. 0 = the brick follows the track in everything.
    uint16_t ownSound = 0;
    std::array<Track, kNumTracks> tracks{};

    Pattern();
};
// The per-scene chord data of chord lane 0 (CHORD) or 1 (CHORD 2).
inline SynthPatch& ChordPatchOf(Pattern& p, int lane) { return lane == 1 ? p.chord2Patch : p.chordPatch; }
inline const SynthPatch& ChordPatchOf(const Pattern& p, int lane) { return lane == 1 ? p.chord2Patch : p.chordPatch; }
inline ChordPlay& ChordPlayOf(Pattern& p, int lane) { return lane == 1 ? p.chord2Play : p.chordPlay; }
inline const ChordPlay& ChordPlayOf(const Pattern& p, int lane) { return lane == 1 ? p.chord2Play : p.chordPlay; }
inline int8_t& ChordsKeyOf(Pattern& p, int lane) { return lane == 1 ? p.chords2Key : p.chordsKey; }
inline int8_t& ChordsScaleOf(Pattern& p, int lane) { return lane == 1 ? p.chords2Scale : p.chordsScale; }
inline int ChordsKeyOf(const Pattern& p, int lane) { return lane == 1 ? p.chords2Key : p.chordsKey; }
inline int ChordsScaleOf(const Pattern& p, int lane) { return lane == 1 ? p.chords2Scale : p.chordsScale; }

// Which of the 16 groove positions (sixteenth notes of the bar) a tick belongs to.
// ---- Lengths in musical time (v44.4) -------------------------------------------------------------------------------------
// A scene loops for `masterLength` steps; a step is a beat / stepsPerBeat, so on the triplet grids 64 steps are not a whole number
// of bars. BPM counts quarter notes. A chain slot plays the scene `repeats` times.
inline double PatternBeats(const Pattern& p) { return static_cast<double>(std::max(1, p.masterLength)) / ClampGrid(p.stepsPerBeat); }
inline double PatternBars(const Pattern& p) { return PatternBeats(p) / 4.0; }
inline double PatternSeconds(const Pattern& p) { return PatternBeats(p) * 60.0 / std::max(20.0f, p.bpm); }

// Which of the 16 groove positions (16ths of the bar) step `pos` of a grid with `spb` steps per beat falls in.
inline size_t GroovePosOn(int spb, int pos) { return static_cast<size_t>(((pos < 0 ? 0 : pos) * 4) / std::max(1, spb)) & 15u; }
inline size_t GroovePos(const Pattern& p, int tick) { return GroovePosOn(p.stepsPerBeat, tick); }

// ---- Own grid of a track (format 23) ---------------------------------------------------------------------------------------
// The grid a track's steps are counted in: its own (Track::grid) or, for 0 and for the chord track, the scene's.
inline int TrackGrid(const Track& t, const Pattern& p) {
    return (t.grid == 0 || t.type == TrackType::Chord) ? ClampGrid(p.stepsPerBeat) : ClampGrid(t.grid);
}
// True when the track plays on another grid than its scene (then the sequencer places its steps in time, see Sequencer::FireOwnGrid).
inline bool TrackOnOwnGrid(const Track& t, const Pattern& p) { return TrackGrid(t, p) != ClampGrid(p.stepsPerBeat); }
// How many steps of the track's own grid fit in `sceneSteps` steps of the scene grid, rounded up (a SCENE-length track on its own grid
// covers the time of the scene; when that is not a whole number of its steps the last one is cut short by the scene's restart).
inline int GridStepsIn(int sceneSteps, int sceneSpb, int trackSpb) {
    sceneSpb = std::max(1, sceneSpb); trackSpb = std::max(1, trackSpb);
    return std::max(1, (std::max(0, sceneSteps) * trackSpb + sceneSpb - 1) / sceneSpb);
}
// The loop of a track in steps of its own grid: its own length, or the scene's length (in time) when it follows the scene.
inline int TrackLoopSteps(const Track& t, const Pattern& p) {
    if (t.useOwnLength) return std::clamp(t.length, 1, kMaxSteps);
    return std::clamp(GridStepsIn(p.masterLength, ClampGrid(p.stepsPerBeat), TrackGrid(t, p)), 1, kMaxSteps);
}

// Where inside its own step a hit sounds, as a fraction of a step (v39 / v41): the swing offset (odd steps, the track's own
// swing if it has one) plus the step's nudge. Negative values (pulled ahead) are honoured on drum tracks only. Shared by the
// sequencer and the editor previews so they can never disagree.
// `spb` = the grid the step is counted in (TrackGrid), `pos` = its position on that grid; the result is a fraction of one of ITS steps.
inline double StepHitOffsetOn(const Track& t, const Pattern& p, int spb, int pos, const Step& s) {
    // a straight own grid on a triplet scene (format 23) takes only its own swing: the triplet scene hides its swing control
    const bool sceneTriplet = ClampGrid(p.stepsPerBeat) == 3 || ClampGrid(p.stepsPerBeat) == 6;
    const float sw = std::clamp(t.swing >= 0.0f ? t.swing : (sceneTriplet && spb != ClampGrid(p.stepsPerBeat) ? 0.0f : p.swing), 0.0f, 0.75f);
    // swing delays every second 16th note: on the 1/16 grid that is every odd step (half of the swing, in steps), on the
    // 1/32 grid every odd pair of steps (twice as many steps long). Triplet grids have their own shuffle and take no swing.
    double off = 0.0;
    if (spb == 4) off = (pos & 1) ? sw * 0.5 : 0.0;
    else if (spb == 8) off = ((pos >> 1) & 1) ? static_cast<double>(sw) : 0.0;
    off += static_cast<double>(s.nudge) / 100.0;
    if (t.grooveOn && p.grooveAmount > 0.0f) off += static_cast<double>(p.grooveAmount) * p.groove.steps[GroovePosOn(spb, pos)].nudge / 100.0;
    const double lo = t.type == TrackType::Drum ? -0.5 : 0.0;
    return std::clamp(off, lo, 0.95);
}
inline double StepHitOffset(const Track& t, const Pattern& p, int tick, const Step& s) { return StepHitOffsetOn(t, p, TrackGrid(t, p), tick, s); }

// The velocity a step really plays with: its own value plus the groove layer.
inline float StepPlayVelocityOn(const Track& t, const Pattern& p, int spb, int pos, const Step& s) {
    float v = StepVelocity(s);
    if (t.grooveOn && p.grooveAmount > 0.0f) v += p.grooveAmount * static_cast<float>(p.groove.steps[GroovePosOn(spb, pos)].vel) / 127.0f;
    return std::clamp(v, 0.02f, 1.0f);
}
inline float StepPlayVelocity(const Track& t, const Pattern& p, int tick, const Step& s) { return StepPlayVelocityOn(t, p, TrackGrid(t, p), tick, s); }

// Converts the steps of one track from a grid with `oldSpb` steps per beat to one with `newSpb`, in time: step i sits at i/oldSpb
// beats, so it goes to the nearest step round(i * new / old) (to the other neighbour when that one is taken, else it is merged
// and counted). Note lengths and nudges scale with the step size; an own length keeps its number of bars. Returns the merged notes.
// (v43 SetPatternResolution did this for every track of a scene; format 23 also does it for one track that gets its own grid.)
inline int ConvertTrackGrid(Track& t, int oldSpb, int newSpb) {
    oldSpb = ClampGrid(oldSpb); newSpb = ClampGrid(newSpb);
    if (oldSpb == newSpb) return 0;
    const double ratio = static_cast<double>(newSpb) / oldSpb;
    int merged = 0;
    auto carries = [](const Step& d) { return d.active || d.chordSize > 0 || d.nudge != 0 || d.vel != 0 || d.ghost || d.accent; };
    auto target = [&](int i) { const double exact = i * ratio; const int lo = static_cast<int>(std::floor(exact)); return (exact - lo < 0.5) ? lo : lo + 1; };
    const auto old = t.steps;
    for (auto& st : t.steps) st = Step{};
    for (int i = 0; i < kMaxSteps; ++i) {
        const Step& src = old[static_cast<size_t>(i)];
        if (!carries(src)) continue;
        const double exact = i * ratio;
        const int lo = static_cast<int>(std::floor(exact)), hi = lo + 1;
        const int near = (exact - lo < 0.5) ? lo : hi, other = (near == lo) ? hi : lo;
        int to = -1;
        for (int c : {near, other}) {
            if (c < 0 || c >= kMaxSteps) continue;
            if (!carries(t.steps[static_cast<size_t>(c)])) { to = c; break; }
        }
        if (to < 0) { if (src.active) ++merged; continue; }
        Step& dst = t.steps[static_cast<size_t>(to)];
        dst = src;
        dst.lengthSteps = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(src.lengthSteps * ratio)), 1, 255));
        dst.nudge = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(src.nudge * ratio)), -50, 50));
    }
    for (auto& e : t.euclidOrig) e.first = static_cast<uint8_t>(std::clamp(target(e.first), 0, std::min(255, kMaxSteps - 1)));   // the kept melody moves the same way
    t.length = std::clamp(static_cast<int>(std::lround(static_cast<double>(t.length) * ratio)), 1, kMaxSteps);
    return merged;
}

// ---- Chord bank -----------------------------------------------------------
// Independent chord "scenes": with Project::chordBankOn the chord track plays
// the steps of the SELECTED chord scene instead of the ones stored in the
// pattern, so chords can be launched (quantized) separately from the drum /
// bass scenes and the harmony keeps sounding while the groove changes.
// Only the steps / length live here; volume, pan, sends and mute of the chord
// track still come from the pattern's own chord track.
constexpr int kNumChordScenes = 8;
struct ChordScene {
    std::string name;
    Track track;                 // type Chord; steps + length / useOwnLength
    int8_t key = -1;             // key / scale this progression was written in (-1 unknown)
    int8_t scale = -1;
    ChordScene();
    explicit ChordScene(int lane);   // lane 1 = a scene of the CHORD 2 bank (its track's slotIndex is 1)
};

// ---- Song/chain mode ------------------------------------------------------
// An ordered sequence of pattern banks to auto-play in order, each held for
// a number of full loops before advancing to the next -- the classic
// grid-groovebox "song mode" arrangement feature, distinct from (and not
// replacing) manual scene switching, which stays available at all times. See Sequencer::SetSongModeActive/AdvanceSongChain
// for the playback side and ChainView for the editing UI. This struct
// (and Project::songChain/songChainLength below) is the persisted CHAIN
// DEFINITION; whether song mode is actively driving playback right now is
// separate, ephemeral transport state (see Sequencer), same relationship
// as a pattern's step data (persisted) vs. Sequencer::playing_ (not).
constexpr int kMaxChainSteps = 64;
static_assert(kNumBrickSlots == kMaxChainSteps, "one hidden slot per possible brick");
// Unison copies per synth voice (UNISON 1..16).
constexpr int kMaxUnisonVoices = 16;
struct ChainStep {
    // v44.38: constructors instead of aggregate initialisation: with the parameter rows the struct got big enough for GCC 13 (-O2) to
    // build ChainStep{1, 1, 2} wrongly (the fields after the second came out as zero). Same call sites, same meaning.
    ChainStep() = default;
    ChainStep(int pattern, int rep = 1, int chord = -1) : patternIndex(pattern), repeats(rep), chordScene(chord) {}
    int patternIndex = 0; // 0..kNumPatterns-1, which pattern bank to play
    int repeats = 1;      // 1..99, how many full loops of it before advancing
    int chordScene = -1;  // -1 = leave the chord bank alone, 0..7 = switch the chord bank to this scene when this step starts
    int chordScene2 = -1; // CHORD 2: the same for the bank of the second chord track (format 24)
    // v44.5: overlays on the scene, none of them changes its steps.
    uint16_t muteMask = 0;                  // bit i = track i is silent while this step plays (see ArrangeTypes.h)
    FillMode fillMode = FillMode::Scene;    // the scene's own fill / no fill / the rule below
    FillRule fill;                          // used when fillMode == Own
    int8_t riser = -1;                      // -1 = none, else the index of a riser / transition sound that lands on the first beat of this step
    uint8_t riserBars = 2;                  // how many bars before the step it starts building (1, 2, 4, 8)
    uint8_t trimSteps = 0;                  // 0 = the whole scene per pass; N = every pass is only N steps long
    StepAuto automation;                    // v44.6: level and filter sweeps over the step (see ArrangeTypes.h)
    StepLevels levels;                      // v44.13: level of every instrument, of the transition into the step and of its fill
    StepParams params;                      // v44.38: parameter rows (pan, sends, tune, decay, cutoff, resonance over the step)
};
static_assert(kArrTracks == kNumTracks, "StepLevels must have one lane per track");
// v44.38: ONE mute for a brick. The instruments a brick switches off are the bits of its muteMask (WHO PLAYS, the M and S buttons of the
// sequencer on TRACK, the keys). A scene's own mute / solo flags are the LIVE jam: when a scene becomes a brick they are folded into the
// mask (a solo = every other instrument off) and cleared on the brick's scene.
inline uint16_t SceneMuteMask(const Pattern& p) {
    uint16_t m = 0, solo = 0;
    for (int t = 0; t < kNumTracks; ++t) {
        if (p.tracks[static_cast<size_t>(t)].mute) m |= static_cast<uint16_t>(1u << t);
        if (p.tracks[static_cast<size_t>(t)].solo) solo |= static_cast<uint16_t>(1u << t);
    }
    if (solo) m |= static_cast<uint16_t>(kMuteAllTracks & ~solo);
    return m;
}
inline void ClearSceneMuteFlags(Pattern& p) { for (auto& t : p.tracks) { t.mute = false; t.solo = false; } }
// Steps in one pass of a chain step (the trim, if any, is never longer than the scene), and its length in musical time.
inline int ChainStepLoopSteps(const Pattern& p, const ChainStep& s) {
    const int len = std::max(1, p.masterLength);
    return s.trimSteps > 0 ? std::min<int>(len, s.trimSteps) : len;
}
inline double ChainStepBeats(const Pattern& p, const ChainStep& s) { return static_cast<double>(ChainStepLoopSteps(p, s)) * std::max(1, s.repeats) / ClampGrid(p.stepsPerBeat); }
inline double ChainStepBars(const Pattern& p, const ChainStep& s) { return ChainStepBeats(p, s) / 4.0; }
inline double ChainStepSeconds(const Pattern& p, const ChainStep& s) { return ChainStepBeats(p, s) * 60.0 / std::max(20.0f, p.bpm); }

struct DrumVoiceParams {
    float tune  = 0.0f;   // semitones, -24..+24
    float decay = 1.0f;   // 1.0 = the sample as recorded; below 1 shortens its tail, above 1 lifts the tail (0.25..2.0)
    float level = 0.9f;   // 0..1
    int   keyRoot = -1;   // project key root (0 = C ... 11 = B) for the kick synth's key lock, -1 = unknown
    SampleEdit edit;      // v44.52: where the sample starts / ends, attack, fine tune, gain, direction
};

} // namespace t8
