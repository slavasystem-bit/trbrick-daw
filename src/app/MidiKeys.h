#pragma once
// MIDI keys (Launchkey Mini MK4, part 1): the keys of a MIDI keyboard play the SELECTED instrument.
//
//  - a drum track: any key strikes that drum (the key's velocity, the track's tune / decay / sample edit);
//  - BASS / SYNTH 2 / SYNTH 3: one note at a time (they are monophonic): the newest held key sounds, releasing it goes back to
//    the one still held, the last release stops the note;
//  - CHORD: the WHITE keys play the chords of the project key: C = I, D = II ... B = VII (triads, built like CHORD LAB's),
//    the key's octave sets the chord's octave; black keys do nothing;
//  - SAMPLER: a key plays the sample at that note (one-shot: the sampler has no note-off).
//
// Threads. OnMessage runs on the MIDI driver's thread (CoreMIDI), so a key is heard at once even when the screen is slow or
// hidden. The screen thread publishes what the keys should play (KeyTarget) with SetTarget once per frame. The held-note
// bookkeeping is guarded by mu_; the engine is called AFTER mu_ is released, under the scene lock (the same lock the screen holds
// when it replaces a patch, so a note never reads a patch that is half written). Lock order is therefore never mu_ -> scene lock,
// and the screen may call SetTarget / Panic while it holds the scene lock. Nothing here runs on the audio thread.
#include "core/AudioEngine.h"
#include "core/Chords.h"
#include "core/Sequencer.h"
#include "core/Types.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace t8 {

// One channel message from a MIDI byte stream (running status, real-time bytes and SysEx are skipped).
struct MidiMsg {
    uint8_t status = 0, d1 = 0, d2 = 0;
    int Type() const { return status & 0xF0; }
    int Channel() const { return status & 0x0F; }
};

// Splits raw MIDI bytes into channel messages. One parser per input port (it keeps running status between packets).
class MidiParser {
public:
    template <class F> void Feed(const uint8_t* bytes, int len, F&& onMsg) {
        for (int i = 0; i < len; ++i) {
            const uint8_t b = bytes[i];
            if (b >= 0xF8) continue;                                   // real-time (clock, start, stop...) never breaks a message
            if (b == 0xF0) { inSysex_ = true; continue; }
            if (inSysex_) {
                if (b == 0xF7) { inSysex_ = false; continue; }
                if (!(b & 0x80)) continue;                             // SysEx data
                inSysex_ = false;                                      // a status byte ends an unterminated SysEx; it is read below
            }
            if (b & 0x80) {
                if (b >= 0xF0) { status_ = 0; have_ = 0; continue; }   // system common: ends running status, data ignored
                status_ = b; have_ = 0; continue;
            }
            if (status_ == 0) continue;                                // data with no status
            data_[have_++] = b;
            if (have_ >= Needed(status_)) {
                MidiMsg m; m.status = status_; m.d1 = data_[0]; m.d2 = have_ > 1 ? data_[1] : 0;
                have_ = 0;
                onMsg(m);
            }
        }
    }
    static int Needed(uint8_t status) { const int t = status & 0xF0; return (t == 0xC0 || t == 0xD0) ? 1 : 2; }
private:
    uint8_t status_ = 0;
    uint8_t data_[2] = {0, 0};
    int have_ = 0;
    bool inSysex_ = false;
};

// What the keys play now: built by the screen thread from the app's state (AppState::MidiKeyTarget) and handed over whole.
struct KeyTarget {
    static constexpr int kChordOctLo = 1, kChordOctHi = 6, kChordOcts = kChordOctHi - kChordOctLo + 1;
    int track = -1;                       // -1 = the keys are silent
    DrumVoiceParams drum;                 // a drum track: how it is struck
    int drumVariant = 0;
    int8_t chordNotes[kChordOcts][7][kMaxChordVoices] = {};   // CHORD: degree I..VII at each anchor octave
    uint8_t chordCount[kChordOcts][7] = {};
    bool operator==(const KeyTarget& o) const {
        return track == o.track && drumVariant == o.drumVariant && drum.tune == o.drum.tune && drum.decay == o.drum.decay &&
               drum.level == o.drum.level && drum.keyRoot == o.drum.keyRoot && drum.edit == o.drum.edit &&
               std::memcmp(chordNotes, o.chordNotes, sizeof chordNotes) == 0 && std::memcmp(chordCount, o.chordCount, sizeof chordCount) == 0;
    }
    bool operator!=(const KeyTarget& o) const { return !(*this == o); }
    // The 7 diatonic triads of a key / scale at every anchor octave (BuildChord allocates: screen thread only).
    void BuildChords(int keyRoot, int scaleIndex) {
        for (int o = 0; o < kChordOcts; ++o)
            for (int d = 0; d < 7; ++d) {
                const Chord c = BuildChord(keyRoot, scaleIndex, d + 1, false, kChordOctLo + o);
                int n = 0;
                for (int note : c.notes) if (n < kMaxChordVoices && note >= 0 && note <= 127) chordNotes[o][d][n++] = static_cast<int8_t>(note);
                chordCount[o][d] = static_cast<uint8_t>(n);
            }
    }
};

class MidiKeyPlayer {
public:
    static constexpr int kMaxHeld = 16;

    // Screen thread, once per frame (cheap when nothing changed). Keys already held keep sounding on the instrument they started
    // on and are released there; only new keys go to the new target.
    void SetTarget(const KeyTarget& t) {
        std::lock_guard<std::mutex> lk(mu_);
        if (t != target_) target_ = t;
    }

    // MIDI thread: one message from the keys port. Note on / off on any channel; everything else is ignored here.
    void OnMessage(const MidiMsg& m, AudioEngine& engine, SceneMutex& scene) {
        const int type = m.Type();
        const bool on = type == 0x90 && m.d2 > 0, off = type == 0x80 || (type == 0x90 && m.d2 == 0);
        if (!on && !off) {
            if (type == 0xB0 && (m.d1 == 123 || m.d1 == 120)) Panic(engine, scene);   // All Notes Off / All Sound Off
            return;
        }
        std::lock_guard<std::mutex> order(runMu_);                    // the bookkeeping and the sound happen in the same order
        Action a = on ? PressLocked(m.d1, m.d2) : ReleaseLocked(m.d1);
        Run(a, engine, scene);
    }

    // Releases everything the keys hold (device unplugged, app closing). Any thread, but NEVER with the scene lock held
    // (runMu_ is taken before the scene lock).
    void Panic(AudioEngine& engine, SceneMutex& scene) {
        std::lock_guard<std::mutex> order(runMu_);
        PanicOrdered(engine, scene);
    }

    // For tests and the info line.
    int HeldCount() { std::lock_guard<std::mutex> lk(mu_); return heldN_; }
    KeyTarget Target() { std::lock_guard<std::mutex> lk(mu_); return target_; }

    static bool IsWhiteKey(int note) { static const bool w[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1}; return w[((note % 12) + 12) % 12]; }
    static int WhiteDegree(int note) { static const int d[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6}; return d[((note % 12) + 12) % 12]; }
    // The chord's anchor octave for a key: middle C (60) plays the chords where CHORD LAB builds them (octave 3).
    static int ChordOctaveOf(int note) { const int o = note / 12 - 2; return o < KeyTarget::kChordOctLo ? KeyTarget::kChordOctLo : (o > KeyTarget::kChordOctHi ? KeyTarget::kChordOctHi : o); }

private:
    struct Held { int8_t note = 0; int8_t track = -1; };
    void PanicOrdered(AudioEngine& engine, SceneMutex& scene) {
        bool synthOn[kNumSynthTracks] = {}, chordOn = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (int i = 0; i < heldN_; ++i) {
                const Held& h = held_[i];
                if (h.track >= kNumDrumTracks && h.track < kChordTrackIndex) synthOn[h.track - kNumDrumTracks] = true;
                if (h.track == kChordTrackIndex) chordOn = true;
            }
            heldN_ = 0; chordKey_ = -1;
        }
        SceneLock lock(scene, "MIDI KEYS");
        for (int s = 0; s < kNumSynthTracks; ++s) if (synthOn[s]) engine.SynthNoteOff(s);
        if (chordOn) engine.ChordAuditionOff();
    }

    enum class Kind { None, Drum, SynthOn, SynthOff, ChordOn, ChordOff, Sampler };
    struct Action {
        Kind kind = Kind::None;
        int track = -1, note = 0;
        float vel = 0.0f;
        DrumVoiceParams drum; int variant = 0;
        int8_t notes[kMaxChordVoices] = {}; int count = 0;
    };

    // Under mu_: what a key press means now, with the bookkeeping done.
    Action PressLocked(int note, int velocity) {
        std::lock_guard<std::mutex> lk(mu_);
        Action a;
        const int t = target_.track;
        a.track = t; a.note = note; a.vel = static_cast<float>(velocity) / 127.0f;
        if (t < 0 || t >= kNumTracks) return a;
        if (t < kNumDrumTracks) { a.kind = Kind::Drum; a.drum = target_.drum; a.variant = target_.drumVariant; return a; }
        if (t == kSamplerTrackIndex) { a.kind = Kind::Sampler; return a; }
        if (t == kChordTrackIndex) {
            const int deg = WhiteDegree(note);
            if (deg < 0) return a;                                   // black keys: nothing on the chord track
            const int o = ChordOctaveOf(note) - KeyTarget::kChordOctLo;
            a.count = target_.chordCount[o][deg];
            if (a.count <= 0) return a;
            std::memcpy(a.notes, target_.chordNotes[o][deg], sizeof a.notes);
            Remember(note, t);
            chordKey_ = note;
            a.kind = Kind::ChordOn;
            return a;
        }
        Remember(note, t);                                           // a synth: the newest key sounds
        lastVel_[t - kNumDrumTracks] = a.vel;
        a.kind = Kind::SynthOn;
        return a;
    }
    Action ReleaseLocked(int note) {
        std::lock_guard<std::mutex> lk(mu_);
        Action a;
        int idx = -1;
        for (int i = heldN_ - 1; i >= 0; --i) if (held_[i].note == note) { idx = i; break; }
        if (idx < 0) return a;                                       // a drum / sampler key, or one pressed before a panic
        const int t = held_[idx].track;
        for (int i = idx; i + 1 < heldN_; ++i) held_[i] = held_[i + 1];
        --heldN_;
        a.track = t;
        if (t == kChordTrackIndex) {
            if (chordKey_ != note) return a;                         // an older chord key: the newer chord keeps sounding
            chordKey_ = -1;
            a.kind = Kind::ChordOff;
            return a;
        }
        if (t < kNumDrumTracks || t >= kChordTrackIndex) return a;
        for (int i = heldN_ - 1; i >= 0; --i)                        // another key of the same synth is still down: back to it
            if (held_[i].track == t) { a.kind = Kind::SynthOn; a.note = held_[i].note; a.vel = lastVel_[t - kNumDrumTracks]; return a; }
        a.kind = Kind::SynthOff;
        return a;
    }
    void Remember(int note, int track) {
        for (int i = 0; i < heldN_; ++i) if (held_[i].note == note) { for (int j = i; j + 1 < heldN_; ++j) held_[j] = held_[j + 1]; --heldN_; break; }
        if (heldN_ >= kMaxHeld) { for (int j = 0; j + 1 < heldN_; ++j) held_[j] = held_[j + 1]; --heldN_; }   // the oldest is forgotten
        held_[heldN_].note = static_cast<int8_t>(note); held_[heldN_].track = static_cast<int8_t>(track); ++heldN_;
    }
    void Run(Action& a, AudioEngine& engine, SceneMutex& scene) {
        if (a.kind == Kind::None) return;
        SceneLock lock(scene, "MIDI KEYS");
        switch (a.kind) {
            case Kind::Drum:     engine.TriggerDrum(static_cast<DrumSlot>(a.track), a.vel, a.variant, a.drum); break;
            case Kind::Sampler:  engine.SamplerNoteOn(a.note, a.vel); break;
            case Kind::SynthOn:  engine.SynthNoteOn(a.track - kNumDrumTracks, a.note, a.vel, false); break;
            case Kind::SynthOff: engine.SynthNoteOff(a.track - kNumDrumTracks); break;
            case Kind::ChordOn:  engine.ChordAuditionOn(a.notes, a.count, a.vel); break;
            case Kind::ChordOff: engine.ChordAuditionOff(); break;
            case Kind::None: break;
        }
    }

    std::mutex runMu_;                        // one key at a time from press to sound (taken before mu_ and the scene lock)
    std::mutex mu_;                           // the fields below
    KeyTarget target_;
    Held held_[kMaxHeld];
    int heldN_ = 0;
    int chordKey_ = -1;                       // the white key whose chord sounds now
    float lastVel_[kNumSynthTracks] = {0.8f, 0.8f, 0.8f};
};

} // namespace t8
