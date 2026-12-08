#pragma once
// REC MIDI (approved mockup launchkey_note_rec, 2026-12-08): the notes played on the MIDI keys are written into the pattern of the
// instrument they sound on, while the loop plays.
//
// Threads. The MIDI keys (MidiKeys.h) push one event per sound they start or end, on CoreMIDI's thread, WHILE THEY HOLD THE SCENE
// LOCK (the same lock the audio thread holds for a whole block). So the place of the event is read straight from the sequencer:
// the tick it is on plus the part of that tick already rendered. That is exactly where the key's own sound starts (the next block),
// so what is written is where the key was heard against the beat. The screen thread takes the events (AppState::NoteRecFrame),
// also under the scene lock, and writes the steps. The buffer is a fixed array: nothing allocates on the MIDI thread.
#include "core/Types.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace t8 {

enum class NoteRecQuant : uint8_t { Grid = 0, Eighth = 1, Off = 2 };
enum class NoteRecMode : uint8_t { Add = 0, Replace = 1 };

struct NoteRecEvent {
    enum Kind : uint8_t { Hit = 0, On = 1, Off = 2, OnBeat = 3 };   // Hit = a drum, or the sampler (one-shot: one step); OnBeat = a chord through PLAY (no key up: one beat)
    uint8_t kind = Hit;
    int8_t track = -1;
    uint8_t vel = 100;            // 1..127, as played
    int8_t note = 60;             // a synth / the sampler
    uint8_t count = 0;            // a chord: how many of notes[] sound
    int8_t notes[kMaxChordVoices] = {};
    int pattern = -1;             // the scene that played
    double tick = 0.0;            // where the sound starts: the scene's tick with the part of it already played
};

class NoteRecorder {
public:
    static constexpr int kCap = 256;

    // ---- the screen thread (the REC MIDI button, the ▾ menu, the Launchkey pad) --------------------------------------------------
    std::atomic<bool> armed{false};
    NoteRecQuant quant = NoteRecQuant::Grid;
    NoteRecMode mode = NoteRecMode::Add;
    bool countIn = true;          // 1 BAR before the loop starts from a stop (shown, no click: the app has no metronome)
    bool velAsPlayed = true;      // false = FIXED: the step's own classic velocity

    // ---- the MIDI thread, under the scene lock ----------------------------------------------------------------------------------
    void Push(const NoteRecEvent& e) { if (n_ < kCap) buf_[n_++] = e; else ++dropped_; }

    // ---- the screen thread, under the scene lock --------------------------------------------------------------------------------
    int Count() const { return n_; }
    const NoteRecEvent& At(int i) const { return buf_[i]; }
    void Clear() { n_ = 0; }
    int TakeDropped() { const int d = dropped_; dropped_ = 0; return d; }

private:
    NoteRecEvent buf_[kCap];
    int n_ = 0;
    int dropped_ = 0;
};

// ---- where a played note lands (pure, for the tests) ----------------------------------------------------------------------------
inline int RecWrap(long long k, int len) { len = std::max(1, len); const long long m = k % len; return static_cast<int>(m < 0 ? m + len : m); }
// The quantize unit in steps of a grid with spbT steps per beat: GRID = 1 step; 1/8 = half a beat (1/16 -> 2 steps, 1/32 -> 4,
// 1/16T -> 3); on the 1/8T grid one step already is an eighth triplet.
inline int RecUnit(NoteRecQuant q, int spbT) { return (q == NoteRecQuant::Eighth && spbT % 2 == 0) ? std::max(1, spbT / 2) : 1; }

struct RecPlace { int step = 0; int nudge = 0; long long at = 0; };   // at = the step unwrapped (where it starts on P's scale)
// P = the position in the track's own steps (step k starts at P = k), len = the track's loop. OFF keeps the feel with the step's
// nudge (+-50 % of a step); base(k) = where step k sounds anyway without a nudge (swing, groove), in steps, so it is not counted
// twice. Only drums may sound before their step (the sequencer plays negative nudges on drum tracks only): a synth note goes to
// whichever of "this step" and "the next step" it can be placed nearer to.
template <class Base>
inline RecPlace RecPlaceNote(double P, int len, int spbT, NoteRecQuant q, bool drum, Base&& base) {
    RecPlace r;
    if (q != NoteRecQuant::Off) {
        const int u = RecUnit(q, spbT);
        r.at = static_cast<long long>(std::llround(P / u)) * u;
        r.step = RecWrap(r.at, len);
        return r;
    }
    const long long k = static_cast<long long>(std::floor(P));
    const double lo = drum ? -0.5 : 0.0;
    double bestErr = 1e9;
    for (long long c = k; c <= k + 1; ++c) {
        const int s = RecWrap(c, len);
        const double want = P - static_cast<double>(c) - base(s);
        const double got = std::clamp(want, lo, 0.5);
        const double err = std::fabs(want - got);
        if (err < bestErr - 1e-9) { bestErr = err; r.step = s; r.at = c; r.nudge = std::clamp(static_cast<int>(std::lround(got * 100.0)), -50, 50); }
    }
    return r;
}
inline RecPlace RecPlaceNote(double P, int len, int spbT, NoteRecQuant q, bool drum) {
    return RecPlaceNote(P, len, spbT, q, drum, [](int) { return 0.0; });
}
// How many steps a held note lasts: at least one, never past the end of the loop (a note does not wrap round it).
inline int RecLength(double durSteps, int step, int len, NoteRecQuant q, int spbT) {
    const int u = RecUnit(q, spbT);
    long long n = q == NoteRecQuant::Off ? std::llround(durSteps) : std::llround(durSteps / u) * u;
    const int maxLen = std::max(1, std::min(255, std::max(1, len) - step));
    return static_cast<int>(std::clamp<long long>(n, 1, maxLen));
}

} // namespace t8
