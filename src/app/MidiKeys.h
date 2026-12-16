#pragma once
// MIDI keys (Launchkey Mini MK4, part 1): the keys of a MIDI keyboard play the SELECTED instrument.
//
//  - a drum track: any key strikes that drum (the key's velocity, the track's tune / decay / sample edit);
//  - BASS / SYNTH 2 / SYNTH 3: one note at a time (they are monophonic): the newest held key sounds, releasing it goes back to
//    the one still held, the last release stops the note;
//  - CHORD: the WHITE keys play the chords of the project key: C = I, D = II ... B = VII (triads, built like CHORD LAB's),
//    the key's octave sets the chord's octave; black keys do nothing. With a PLAY mode (ARP, STRUM, RHYTHM...) the loop plays it
//    in time while PLAY runs; STOPPED, the key plays it at once on its own clock while held (FREE PLAY, Sequencer::FreeChordOn);
//  - SAMPLER: a key plays the sample at that note (one-shot: the sampler has no note-off).
//
// Threads. OnMessage runs on the MIDI driver's thread (CoreMIDI), so a key is heard at once even when the screen is slow or
// hidden. The screen thread publishes what the keys should play (KeyTarget) with SetTarget once per frame. The held-note
// bookkeeping is guarded by mu_; the engine is called AFTER mu_ is released, under the scene lock (the same lock the screen holds
// when it replaces a patch, so a note never reads a patch that is half written). Lock order is therefore never mu_ -> scene lock,
// and the screen may call SetTarget / Panic while it holds the scene lock. Nothing here runs on the audio thread.
#include "app/NoteRec.h"
#include "core/AudioEngine.h"
#include "core/Chords.h"
#include "core/Sequencer.h"
#include "core/Types.h"
#include <algorithm>
#include <array>
#include <cassert>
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
    bool chordViaPlay = false;   // CHORD while the loop plays a PLAY mode (ARP, STRUM, RHYTHM): a key starts the chord through PLAY, in time
    bool chordFree = false;      // CHORD while STOPPED and the edited scene has a PLAY mode: FREE PLAY, the key plays it at once while held
    bool operator==(const KeyTarget& o) const {
        return track == o.track && chordViaPlay == o.chordViaPlay && chordFree == o.chordFree && drumVariant == o.drumVariant && drum.tune == o.drum.tune && drum.decay == o.drum.decay &&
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
        const Actions a = on ? PressLocked(m.d1, m.d2) : ReleaseLocked(m.d1);
        Run(a, engine, scene);
    }

    // Releases everything the keys hold (device unplugged, app closing). Any thread, but NEVER with the scene lock held
    // (runMu_ is taken before the scene lock).
    void Panic(AudioEngine& engine, SceneMutex& scene) {
        assert(!scene.HeldByThisThread());   // review of #98: from inside a panel this would deadlock with the MIDI thread
        std::lock_guard<std::mutex> order(runMu_);
        PanicOrdered(engine, scene);
    }

    // Once at start (before any key): where a chord through PLAY is queued (Kind::ChordLive). Null = such chords are only auditioned.
    void SetSequencer(Sequencer* s) { seq_ = s; }
    // Once at start: REC MIDI (app/NoteRec.h). While it is armed and the loop plays, every sound a key starts or ends is also
    // handed to it, in the same scene lock as the sound (so its place is where the sound starts). Null = nothing is recorded.
    void SetRecorder(NoteRecorder* r) { rec_ = r; }
    // For tests and the info line.
    int HeldCount() { std::lock_guard<std::mutex> lk(mu_); return heldN_; }
    KeyTarget Target() { std::lock_guard<std::mutex> lk(mu_); return target_; }

    static bool IsWhiteKey(int note) { static const bool w[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1}; return w[((note % 12) + 12) % 12]; }
    static int WhiteDegree(int note) { static const int d[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6}; return d[((note % 12) + 12) % 12]; }
    // The chord's anchor octave for a key: middle C (60) plays the chords where CHORD LAB builds them (octave 3).
    static int ChordOctaveOf(int note) { const int o = note / 12 - 2; return o < KeyTarget::kChordOctLo ? KeyTarget::kChordOctLo : (o > KeyTarget::kChordOctHi ? KeyTarget::kChordOctHi : o); }

private:
    struct Held { int8_t note = 0; int8_t track = -1; };
    enum class Kind { None, Drum, SynthOn, SynthOff, ChordOn, ChordFreeOn, ChordOff, ChordLive, Sampler };
    struct Action {
        Kind kind = Kind::None;
        int track = -1, note = 0;
        float vel = 0.0f;
        DrumVoiceParams drum; int variant = 0;
        int8_t notes[kMaxChordVoices] = {}; int count = 0;
    };
    // One key can mean up to: the forgotten oldest key's release + the key's own sound (press), or one sound per instrument (release).
    struct Actions {
        static constexpr int kMax = kNumSynthTracks + 3;   // CHORD 2: a release can let go of both chord tracks
        Action a[kMax]; int n = 0;
        Action& Add() { return a[n < kMax ? n++ : kMax - 1]; }
    };

    // What sounds is kept apart from which keys are down, so nothing can sound that a release or a panic does not know about:
    // soundNote_[s] = the note synth s plays because of a key (-1 = none), chordKey_[lane] = the key whose chord sounds on that chord
    // track (CHORD / CHORD 2; -1 = none).
    void PanicOrdered(AudioEngine& engine, SceneMutex& scene) {
        bool synthOn[kNumSynthTracks] = {}, chordOn = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (int s = 0; s < kNumSynthTracks; ++s) { synthOn[s] = soundNote_[s] >= 0; soundNote_[s] = -1; }
            for (int& k : chordKey_) { chordOn = chordOn || k >= 0; k = -1; }
            heldN_ = 0;
        }
        SceneLock lock(scene, "MIDI KEYS");
        for (int s = 0; s < kNumSynthTracks; ++s) if (synthOn[s]) engine.SynthNoteOff(s);
        if (chordOn) engine.ChordAuditionOff();
        if (chordOn && seq_) for (int l = 0; l < kNumChordTracks; ++l) seq_->FreeChordOff(l);
    }

    // Under mu_: what a key press means now, with the bookkeeping done.
    Actions PressLocked(int note, int velocity) {
        std::lock_guard<std::mutex> lk(mu_);
        Actions out;
        const int t = target_.track;
        const float vel = static_cast<float>(velocity) / 127.0f;
        if (t < 0 || t >= kNumTracks) return out;
        if (t < kNumDrumTracks) { Action& a = out.Add(); a.kind = Kind::Drum; a.track = t; a.vel = vel; a.drum = target_.drum; a.variant = target_.drumVariant; return out; }
        if (t == kSamplerTrackIndex) { Action& a = out.Add(); a.kind = Kind::Sampler; a.track = t; a.note = note; a.vel = vel; return out; }
        if (IsChordTrackIndex(t)) {   // CHORD or CHORD 2: the same white-key chords, each on its own chord track
            const int lane = ChordLaneOfTrack(t);
            const int deg = WhiteDegree(note);
            if (deg < 0) return out;                                 // black keys: nothing on the chord track
            const int o = ChordOctaveOf(note) - KeyTarget::kChordOctLo;
            const int count = target_.chordCount[o][deg];
            if (count <= 0) return out;
            if (target_.chordViaPlay) {   // the Launchkey Arp mockup: the chord goes through the scene's PLAY (like a CHORD LAB click
                Action& a = out.Add();    // while the loop plays): from the next beat until the next chord of the loop; a key up does nothing
                a.kind = Kind::ChordLive; a.track = t; a.note = note; a.vel = vel; a.count = count;
                std::memcpy(a.notes, target_.chordNotes[o][deg], sizeof a.notes);
                return out;
            }
            Remember(note, t, out);
            Action& a = out.Add();
            a.kind = target_.chordFree ? Kind::ChordFreeOn : Kind::ChordOn; a.track = t; a.note = note; a.vel = vel; a.count = count;
            std::memcpy(a.notes, target_.chordNotes[o][deg], sizeof a.notes);
            chordKey_[lane] = note;
            return out;
        }
        Remember(note, t, out);                                      // a synth: the newest key sounds
        const int s = t - kNumDrumTracks;
        lastVel_[s] = vel;
        soundNote_[s] = note;
        Action& a = out.Add();
        a.kind = Kind::SynthOn; a.track = t; a.note = note; a.vel = vel;
        return out;
    }
    // A key up releases every entry of that note (on whatever instrument each started).
    Actions ReleaseLocked(int note) {
        std::lock_guard<std::mutex> lk(mu_);
        Actions out;
        bool touched[kNumTracks] = {};
        int w = 0;
        for (int i = 0; i < heldN_; ++i) {
            if (held_[i].note == note) { if (held_[i].track >= 0 && held_[i].track < kNumTracks) touched[held_[i].track] = true; continue; }
            held_[w++] = held_[i];
        }
        heldN_ = w;
        for (int l = 0; l < kNumChordTracks; ++l) {
            const int ct = ChordTrackOfLane(l);
            if (touched[ct] && chordKey_[l] == note) { chordKey_[l] = -1; Action& a = out.Add(); a.kind = Kind::ChordOff; a.track = ct; }
        }
        for (int s = 0; s < kNumSynthTracks; ++s) if (touched[kNumDrumTracks + s]) AfterSynthKeyGone(s, note, out);
        return out;
    }
    // A key of synth s went away (released or forgotten): if it was the sounding one, go back to the newest key still down, else stop.
    void AfterSynthKeyGone(int s, int note, Actions& out) {
        if (soundNote_[s] != note) return;                           // an older key: the newer one keeps sounding
        const int t = kNumDrumTracks + s;
        for (int i = heldN_ - 1; i >= 0; --i)
            if (held_[i].track == t) {
                soundNote_[s] = held_[i].note;
                Action& a = out.Add(); a.kind = Kind::SynthOn; a.track = t; a.note = held_[i].note; a.vel = lastVel_[s];
                return;
            }
        soundNote_[s] = -1;
        Action& a = out.Add(); a.kind = Kind::SynthOff; a.track = t;
    }
    void Remember(int note, int track, Actions& out) {
        for (int i = 0; i < heldN_; ++i)                             // the same key on the same instrument again (no release seen)
            if (held_[i].note == note && held_[i].track == track) { for (int j = i; j + 1 < heldN_; ++j) held_[j] = held_[j + 1]; --heldN_; break; }
        if (heldN_ >= kMaxHeld) {                                    // full: the oldest key is forgotten, and released if it still sounds
            const Held old = held_[0];
            for (int j = 0; j + 1 < heldN_; ++j) held_[j] = held_[j + 1];
            --heldN_;
            if (IsChordTrackIndex(old.track) && chordKey_[ChordLaneOfTrack(old.track)] == old.note) { chordKey_[ChordLaneOfTrack(old.track)] = -1; Action& a = out.Add(); a.kind = Kind::ChordOff; a.track = old.track; }
            else if (old.track >= kNumDrumTracks && old.track < kChordTrackIndex) AfterSynthKeyGone(old.track - kNumDrumTracks, old.note, out);
        }
        held_[heldN_].note = static_cast<int8_t>(note); held_[heldN_].track = static_cast<int8_t>(track); ++heldN_;
    }
    void Run(const Actions& acts, AudioEngine& engine, SceneMutex& scene) {
        if (acts.n == 0) return;
        SceneLock lock(scene, "MIDI KEYS");
        for (int i = 0; i < acts.n; ++i) {
            const Action& a = acts.a[i];
            switch (a.kind) {
                case Kind::Drum:     engine.TriggerDrum(static_cast<DrumSlot>(a.track), a.vel, a.variant, a.drum); break;
                case Kind::Sampler:  engine.SamplerNoteOn(a.note, a.vel); break;
                case Kind::SynthOn:  engine.SynthNoteOn(a.track - kNumDrumTracks, a.note, a.vel, false); break;
                case Kind::SynthOff: engine.SynthNoteOff(a.track - kNumDrumTracks); break;
                case Kind::ChordOn:      // a FREE PLAY chord still running on this track (its key was replaced) lets go first
                    if (seq_) seq_->FreeChordOff(ChordLaneOfTrack(a.track));
                    engine.ChordAuditionOn(a.notes, a.count, a.vel, ChordLaneOfTrack(a.track));
                    break;
                case Kind::ChordFreeOn:  // FREE PLAY (stopped): the scene's PLAY at once on its own clock; a plain audition if it cannot
                    engine.ChordAuditionOff(ChordLaneOfTrack(a.track));
                    if (!seq_ || !seq_->FreeChordOn(a.notes, a.count, a.vel, ChordLaneOfTrack(a.track))) {
                        if (seq_) seq_->FreeChordOff(ChordLaneOfTrack(a.track));
                        engine.ChordAuditionOn(a.notes, a.count, a.vel, ChordLaneOfTrack(a.track));
                    }
                    break;
                case Kind::ChordOff:
                    engine.ChordAuditionOff(ChordLaneOfTrack(a.track));
                    if (seq_) seq_->FreeChordOff(ChordLaneOfTrack(a.track));
                    break;
                case Kind::ChordLive:   // review of #114: a key in the frame after Stop is dropped (Play would fire it late); no held audition
                    if (seq_ && seq_->IsPlaying()) seq_->QueueLiveChord(a.notes, a.count, a.vel, ChordLaneOfTrack(a.track));
                    break;
                case Kind::None: break;
            }
            if (rec_ && seq_ && rec_->armed.load(std::memory_order_relaxed) && seq_->IsPlaying()) Record(a);
        }
    }
    // REC MIDI: what this sound means for the pattern (under the scene lock, so the sequencer's place is read safely; no allocation).
    void Record(const Action& a) {
        NoteRecEvent e;
        switch (a.kind) {
            case Kind::Drum:      e.kind = NoteRecEvent::Hit; break;
            case Kind::Sampler:   e.kind = NoteRecEvent::Hit; e.note = static_cast<int8_t>(a.note); break;   // one-shot: no key up, one step long
            case Kind::SynthOn:   e.kind = NoteRecEvent::On; e.note = static_cast<int8_t>(a.note); break;
            case Kind::ChordOn:
            case Kind::ChordFreeOn: e.kind = NoteRecEvent::On; break;
            case Kind::ChordLive: e.kind = NoteRecEvent::OnBeat; break;
            case Kind::SynthOff:
            case Kind::ChordOff:  e.kind = NoteRecEvent::Off; break;
            case Kind::None:      return;
        }
        if (a.kind == Kind::ChordOn || a.kind == Kind::ChordFreeOn || a.kind == Kind::ChordLive) {
            e.count = static_cast<uint8_t>(std::clamp(a.count, 0, kMaxChordVoices));
            std::memcpy(e.notes, a.notes, sizeof e.notes);
        }
        e.track = static_cast<int8_t>(a.track);
        e.vel = static_cast<uint8_t>(std::clamp(static_cast<int>(a.vel * 127.0f + 0.5f), 1, 127));
        e.pattern = seq_->PlayPatternIndex();
        e.tick = seq_->TickPosNow();
        rec_->Push(e);
    }

    Sequencer* seq_ = nullptr;                // set once before the MIDI thread starts (SetSequencer)
    NoteRecorder* rec_ = nullptr;             // set once before the MIDI thread starts (SetRecorder)
    std::mutex runMu_;                        // one key at a time from press to sound (taken before mu_ and the scene lock)
    std::mutex mu_;                           // the fields below
    KeyTarget target_;
    Held held_[kMaxHeld];
    int heldN_ = 0;
    int chordKey_[kNumChordTracks] = {-1, -1};   // the white key whose chord sounds now, per chord track (CHORD 2: [1])
    int soundNote_[kNumSynthTracks] = {-1, -1, -1};
    float lastVel_[kNumSynthTracks] = {0.8f, 0.8f, 0.8f};
};

} // namespace t8
