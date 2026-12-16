#pragma once
// Transport + step clock. Owns no audio DSP itself -- it drives AudioEngine
// by rendering in sub-chunks between step boundaries so triggers land on
// the exact sample, not just "somewhere in this audio callback".
//
// All 10 tracks share one step clock; each track's own step pointer wraps at
// its own length (useOwnLength/length), giving Elektron-style polymeter for
// free -- e.g. a 3-step perc pattern against a 16-step kick stays in a
// rotating relationship instead of just looping in lockstep, which is a
// nice trick to have live.
#include "Types.h"
#include "Project.h"
#include "AudioEngine.h"
#include "DrumBreaks.h"
#include "ChordPerform.h"
#include <array>
#include <cstring>
#include <mutex>
#include <atomic>
#include <functional>
#include <vector>
#include <random>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cstdio>

namespace t8 {

// v44.44 (audit С1): the scene lock as a type that knows its owner. Everything that changes a scene while the audio thread may read it must hold
// it; before this the rule lived only in a convention (every panel locks for its whole Draw). Operations that change a scene call
// CheckSceneLock(), which counts a violation (and says so once on stderr) instead of letting a data race go unnoticed.
class SceneMutex {
public:
    void lock() { m_.lock(); Acquired(); }
    bool try_lock() { if (!m_.try_lock()) return false; Acquired(); return true; }
    void unlock() {
        if (--depth_ == 0) {
            // N1: how long a thread other than the audio thread kept the lock (the audio thread can wait that long).
            if (owner_.load(std::memory_order_relaxed) != audioThread_.load(std::memory_order_relaxed)) {
                const auto held = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - since_).count();
                const unsigned us = held < 0 ? 0u : static_cast<unsigned>(std::min<long long>(held, 0xFFFFFFFFll));
                heldTotalUs_.fetch_add(us, std::memory_order_relaxed);
                unsigned prev = maxHoldUs_.load(std::memory_order_relaxed);
                while (us > prev) {
                    if (maxHoldUs_.compare_exchange_weak(prev, us, std::memory_order_relaxed)) {
                        maxHoldWho_.store(holder_ ? holder_ : "OTHER", std::memory_order_relaxed);   // diagnostic: may pair with a newer max
                        break;
                    }
                }
            }
            holder_ = nullptr;
            owner_.store(std::thread::id{}, std::memory_order_relaxed);
        }
        m_.unlock();
    }
    bool HeldByThisThread() const { return owner_.load(std::memory_order_relaxed) == std::this_thread::get_id(); }
    // N1: the thread that renders audio says so once (RenderAndAdvance); its own holds are the render itself and are not counted.
    void MarkAudioThread() { audioThread_.store(std::this_thread::get_id(), std::memory_order_relaxed); }
    // Longest time any other thread (the screen, a loader) held the lock since the last reset, in microseconds.
    unsigned MaxHoldUs() const { return maxHoldUs_.load(std::memory_order_relaxed); }
    void ResetMaxHold() { maxHoldUs_.store(0, std::memory_order_relaxed); maxHoldWho_.store("", std::memory_order_relaxed); }
    // N1 (LIVE-5): who held the lock that long ("CONTEXT", "MIXER", ...; "OTHER" = a hold that was not named, "" = none yet).
    // The name comes from the OUTERMOST SceneLock of that hold, so a panel's name covers everything it called while holding it.
    const char* MaxHoldWho() const { return maxHoldWho_.load(std::memory_order_relaxed); }
    // N1 (LIVE-5): total time other threads held the lock, in microseconds (only ever grows). The screen samples it once a
    // second to show how much of the time the sound could not get the lock at once.
    unsigned long long HeldTotalUs() const { return heldTotalUs_.load(std::memory_order_relaxed); }
    // Names the current hold; only the outermost level counts (call right after taking the lock, see SceneLock).
    void NameHolder(const char* who) { if (depth_ == 1) holder_ = who; }
private:
    void Acquired() {
        owner_.store(std::this_thread::get_id(), std::memory_order_relaxed);
        if (++depth_ == 1) since_ = std::chrono::steady_clock::now();
    }
    std::recursive_mutex m_;
    std::atomic<std::thread::id> owner_{};
    std::atomic<std::thread::id> audioThread_{};
    std::atomic<unsigned> maxHoldUs_{0};
    std::atomic<const char*> maxHoldWho_{""};        // string literals only (SceneLock names)
    std::atomic<unsigned long long> heldTotalUs_{0};
    const char* holder_ = nullptr;                   // only touched by the owner
    int depth_ = 0;                                  // only touched by the owner
    std::chrono::steady_clock::time_point since_{};  // only touched by the owner
};


// N1 (LIVE-5): a scene lock with a name, so the XRUN hint can say which panel held the sound longest. Use instead of
// std::lock_guard<SceneMutex> where the screen takes the lock; `who` must be a string literal (it is kept, not copied).
class SceneLock {
public:
    SceneLock(SceneMutex& m, const char* who) : m_(m) { m_.lock(); m_.NameHolder(who); }
    ~SceneLock() { m_.unlock(); }
    SceneLock(const SceneLock&) = delete;
    SceneLock& operator=(const SceneLock&) = delete;
private:
    SceneMutex& m_;
};

// The sample variant a drum track is "set to": the one most of its active steps use (all steps when none is active).
// Live breaks / fills have no steps of their own, so they play this variant instead of always the first sample.
int TrackSampleVariant(const Track& t);

class Sequencer {
public:
    void Init(AudioEngine* engine, Project* project);

    void Play();
    void Stop();
    // Releases every sounding synth / chord note and forgets their scheduled note-offs
    // (playback itself keeps running). Used when the project underneath changes.
    void Panic();
    void TogglePlay();
    bool IsPlaying() const { return playing_.load(); }

    // Renders `numFrames` of audio into `out` (interleaved stereo),
    // triggering steps at the correct sample offsets along the way.
    void RenderAndAdvance(float* out, int numFrames, int sampleRate);

    // N1 (audit v44.58 LIVE-5): the audio callback takes the scene lock itself, waiting at most `maxWaitUs`. True = locked (call
    // UnlockForAudio after rendering; RenderAndAdvance re-locks for free, the lock is recursive). False = the screen (or a loader)
    // still holds it: the callback plays a short fade to silence instead of waiting longer, so the device keeps getting buffers,
    // the watchdog does not restart it, and the stall ends as soon as the lock is free. `waitedUs` = time spent waiting.
    bool LockForAudio(unsigned maxWaitUs, unsigned& waitedUs);
    void UnlockForAudio() { patternMutex_.unlock(); }

    // ---- Live break (see DrumBreaks.h / AppState::UpdateLiveBreakHold) --
    // Launch-quantized, Session-View style: SetLiveBreak only ARMS the
    // break -- it does NOT cut into the bar that's currently playing.
    // FireTick holds it pending until the next bar boundary (tick % 16
    // == 0), and only then substitutes AllDrumBreaks()[breakIndex]'s hits
    // for the 6 DRUM slots' real pattern steps, for EXACTLY one full bar
    // (16 ticks). After that bar it automatically clears itself and
    // reverts to the real pattern on its own -- independent of whether
    // the button that triggered it is still held, and it always plays
    // start to finish once it begins (no early cutoff except an explicit
    // ClearLiveBreak while still pending/mid-bar). Synth tracks are
    // untouched throughout, and the underlying pattern step data is never
    // modified, so once it reverts it's exactly what was already
    // programmed, nothing to undo. Plain atomics rather than the full
    // PatternMutex: this is set from the UI thread on trigger and read
    // every tick from the audio thread, and arming/starting/stopping
    // exactly one tick early or late is inaudible -- not worth adding
    // lock contention to the audio callback.
    void SetLiveBreak(int breakIndex) {
        liveBreakIndex_.store(breakIndex);
        liveSmpPending_.store(false);   // one live fill at a time (a SAMPLE one already playing ends when the break starts)
        liveBreakPending_.store(true);
        // NOTE: liveBreakActive_ is deliberately NOT set here -- FireTick
        // promotes pending -> active only once it sees a bar boundary.
    }
    // Cancels a pending (not yet started) or in-progress break immediately
    // -- used for the RANDOM tab's B=CANCEL on the LIVE BREAK row. NOT
    // called by the normal one-shot live trigger, which is meant to run
    // to completion on its own once it has actually started.
    void ClearLiveBreak() {
        liveBreakPending_.store(false);
        liveBreakActive_.store(false);
    }
    bool IsLiveBreakActive() const { return liveBreakActive_.load(); }
    bool IsLiveBreakPending() const { return liveBreakPending_.load(); }

    // ---- Live SAMPLE fill (LIVE panel, FILL in SAMPLE mode) ----------------------------------------------------------------------
    // Armed like the live break: it starts on the next bar line and plays one of the project's own samples (from the fill sample table,
    // see SetFillSamples) sped up / slowed down to the project tempo (TempoFitRate) for `lenIdx` of kLiveFillLens (1/2 beat .. 2 bars), cut there with the fill voice's short
    // fade; the drums are silent meanwhile. It goes through the same window as a SAMPLE fill of the scene and wins over it. The file
    // name is written under the scene lock (the audio thread reads it under that lock); the flags are atomics for the screen.
    static constexpr int kNumLiveFillLens = 5;   // 1/2 BEAT, 1 BEAT, 2 BEATS, 1 BAR, 2 BARS
    void SetLiveSampleFill(const std::string& file, int lenIdx) {
        SceneLock lock(patternMutex_, "Sequencer::SetLiveSampleFill");
        FillRule r;
        r.when = FillWhen::EveryBars; r.kind = FillKind::Sample; r.sampleFit = 2; r.drumsMute = true;   // 2 = TEMPO (see StartFillSample)
        r.SetSample(file);
        liveSmpRule_ = r;
        liveSmpLen_ = std::clamp(lenIdx, 0, kNumLiveFillLens - 1);
        liveBreakPending_.store(false);   // one live fill at a time (a break already playing ends with its bar)
        liveSmpPending_.store(true);
    }
    void ClearLiveSampleFill() { liveSmpPending_.store(false); liveSmpActive_.store(false); }
    bool IsLiveSampleFillPending() const { return liveSmpPending_.load(); }
    bool IsLiveSampleFillActive() const { return liveSmpActive_.load(); }
    // The length in steps of live fill length `lenIdx` on a bar of `bar` steps.
    static int LiveFillSteps(int lenIdx, int bar) {
        static constexpr int kEighths[kNumLiveFillLens] = {1, 2, 4, 8, 16};   // in eighths of a bar
        return std::max(1, std::max(1, bar) * kEighths[std::clamp(lenIdx, 0, kNumLiveFillLens - 1)] / 8);
    }

    // ---- Riser bar-sync (sixth-revision follow-up) -----------------------
    // Same launch-quantization pattern as SetLiveBreak/liveBreakPending_
    // above: SetPendingRiser only ARMS it, it does NOT fire immediately.
    // FireTick's bar-boundary check (tick % 16 == 0, the same "one bar"
    // convention the live break uses) is what actually calls
    // RiserPlayer::Trigger -- so a riser dropped mid-bar always lands right
    // on the next downbeat alongside the drum pattern, instead of wherever
    // the pad happened to get hit. Unlike a live break there's no ongoing
    // "active for exactly 16 ticks" window to track here: once fired, the
    // riser is a self-contained one-shot that plays for however long its
    // own sample (plus RiserPlayer's release tail) lasts, with no further
    // involvement from the sequencer.
    //
    // v26: the riser is BACK-TIMED. `bars` = which bar line is the drop (1 = the next one that is at
    // least ~0.5 s away, 2 / 4 / 8 = that many bar lines ahead). The sequencer starts the sample
    // late enough (sample-accurately, via RiserPlayer::TriggerAligned) that its loudest moment lands
    // exactly on the drop; if there is less time than the riser is long it is sped up (<= 20 %) or
    // entered part-way through instead of ending after the beat.
    void SetPendingRiser(int riserIndex, int bars = 1, float gain = 1.0f) {   // v44.13: gain = the level of a chain transition
        pendingRiserGain_.store(gain);
        pendingRiserIndex_.store(riserIndex);
        pendingRiserBars_.store(std::max(1, bars));
        riserTicksLeft_.store(-1);
        pendingRiserArmed_.store(true);
    }
    bool IsRiserPending() const { return pendingRiserArmed_.load(); }
    // Ticks (16th notes) until the drop while a riser is pending, -1 if not yet computed / nothing pending.
    int RiserTicksToDrop() const { return pendingRiserArmed_.load() ? riserTicksLeft_.load() : -1; }
    // Cancels a riser that's armed but hasn't actually started yet -- the
    // PERFORM tab's RISER row B press (see RandomView.cpp), symmetrical
    // with ClearLiveBreak above. A no-op if nothing is currently pending.
    void ClearPendingRiser() { pendingRiserArmed_.store(false); riserTicksLeft_.store(-1); }

    // ---- Song/chain mode -------------------------------------------------
    // Auto-advances through Project::songChain (see ChainStep in Types.h)
    // at each pattern-loop boundary -- i.e. whenever globalTick_ wraps past
    // the CURRENTLY PLAYING pattern's own masterLength -- instead of only
    // switching scenes manually (which remains available and
    // unaffected; it just won't be where playback ends up on the NEXT loop
    // boundary once song mode takes over again). Ephemeral transport state,
    // like playing_/globalTick_ above -- NOT persisted; only the chain
    // DEFINITION (Project::songChain/songChainLength) is saved, so song
    // mode always starts back at OFF on load/relaunch.
    //
    // Turning it ON takes effect immediately (same "live, not quantized"
    // convention as manual scene switching) -- jumps straight to
    // chain step 0 and resets the tick counter to 0 for a clean start,
    // rather than waiting for the current bar to finish.
    // v44.10: `startPos` is the chain step to start from (0 = the first).
    void SetSongModeActive(bool active, int startPos = 0) {
        SceneLock lock(patternMutex_, "Sequencer::SetSongModeActive");
        songModeActive_ = active;
        pinnedPlay_.store(-1);
        pendingScene_.store(-1);
        bpmOverride_.store(0.0f);   // the track plays every brick at its own tempo
        rampActive_ = false; rampTarget_ = -1;
        if (active && project_ && project_->songChainLength > 0) {
            songChainPos_ = std::clamp(startPos, 0, project_->songChainLength - 1);
            const ChainStep& step = project_->songChain[static_cast<size_t>(songChainPos_)];
            songChainRepeatsLeft_ = std::max(1, step.repeats);
            songBrickPass_ = 0;
            // The chain drives PLAYBACK only (songPlayPattern_); the pattern
            // being EDITED (project_->currentPattern) is left alone so a
            // live performer can keep working on any scene while the chain
            // runs.
            songPlayPattern_ = std::clamp(step.patternIndex, 0, kNumPatterns - 1);
            if (songFollowsEdit_) project_->currentPattern = songPlayPattern_;
            engine_->GetMixer().SyncFromPattern(project_->patterns[songPlayPattern_]);
            ApplySceneSound(songPlayPattern_);
            for (int l = 0; l < kNumChordTracks; ++l) {   // CHORD 2: each chord lane has its own bank
                const int cs = l == 1 ? step.chordScene2 : step.chordScene;
                if (project_->ChordBankOn(l) && cs >= 0 && cs < kNumChordScenes) {
                    cl_[static_cast<size_t>(l)].pendingScene.store(-1);
                    ApplyChordScene(cs, false, l);
                }
            }
            globalTick_ = 0;
            sceneBaseTick_ = 0;
            samplesIntoStep_ = 0.0;
        } else if (!active && project_) {
            engine_->GetMixer().SyncFromPattern(CurrentPattern());
            ApplySceneSound(project_->currentPattern);
        }
        riserArmedFor_ = -1;
        ApplyStepOverlay();   // v44.5: the mute mask of chain step 0 (or none when song mode goes off)
    }
    // ---- Player (v44.10) ---------------------------------------------------------------------------------------------------
    // PlayChainFrom: starts (or RESTARTS, also in the middle of playing) the chain at step `pos`. `loopBrick` keeps repeating that
    // one step until it is switched off. With no chain it is a plain Play().
    void PlayChainFrom(int pos, bool loopBrick);
    // true: the playing step repeats instead of moving on (its own repeats still count for the length of one pass).
    // v44.28: LOOP over a RANGE of steps lo..hi (a selection of bricks): after step hi the chain goes back to lo. lo < 0 = no range.
    void SetSongLoopRange(int lo, int hi) { songLoopHi_.store(hi); songLoopLo_.store(lo); }
    int SongLoopLo() const { return songLoopLo_.load(); }
    void SetSongLoopStep(bool on) { songLoopStep_.store(on); }
    bool SongLoopStep() const { return songLoopStep_.load(); }
    // true: the track plays once and stops after the last step; false (the old behaviour): it wraps to step 1.
    void SetSongRunOnce(bool on) { songRunOnce_.store(on); }
    bool SongRunOnce() const { return songRunOnce_.load(); }
    // ---- Sound of a scene (v44.5.4) ---------------------------------------------------------------
    // Every scene carries its own synth / chord patches, built-in kick and drum kit. When the played scene changes (launch, chain
    // step, song mode on / off) its sound is loaded into the engine: a patch only when it differs from the one the voice already
    // has (so a chain of scenes with the same sound never disturbs a sounding note), the kick settings with the mixer values,
    // and the kit as an already-built bank (AppState prepares those on the UI thread: SetSceneBanks), swapped with one atomic store.
    void ApplySceneSound(int p) {
        SceneLock lock(patternMutex_, "Sequencer::ApplySceneSound");
        if (!project_ || !engine_) return;
        p = std::clamp(p, 0, kNumPatterns - 1);
        const Pattern& pat = project_->patterns[static_cast<size_t>(p)];
        for (int i = 0; i < kNumSynthTracks; ++i)
            if (!SamePatch(engine_->Synth(i).Patch(), pat.synthPatches[static_cast<size_t>(i)])) engine_->Synth(i).SetPatch(pat.synthPatches[static_cast<size_t>(i)]);
        for (int l = 0; l < kNumChordTracks; ++l)
            if (!SamePatch(engine_->Chord(l).Patch(), ChordPatchOf(pat, l))) engine_->Chord(l).SetPatch(ChordPatchOf(pat, l));
        if (samplesManaged_) {   // v44.50: the sample of the scene (prepared on the UI thread, like the kit banks)
            const SamplePtr& sp = sceneSamples_[static_cast<size_t>(p)];
            const SamplerPatch cur = engine_->SamplerCurrentPatch();
            const SamplePtr was = engine_->SamplerCurrentSample();
            const bool sampleChanged = sp != was;
            const bool newSound = sampleChanged && !SameSampleSource(sp, was);   // KEY: a shifted version of the same sample is not a new sound
            if (sampleChanged || pat.samplerPatch != cur) {
                engine_->SamplerSetTempo(p == PlayPatternIndex() ? PlayBpm() : pat.bpm);
                engine_->SamplerSet(sp, pat.samplerPatch);
                // a LOOP starts again only when its sample (not a KEY version of it) or mode changes; a tweak of START / LENGTH / TUNE is followed live
                if (playing_ && pat.samplerPatch.mode == 2 && (newSound || cur.mode != 2)) { engine_->SamplerLoopRestart(); loopRestarted_ = true; }
            }
        }
        if (samplesManaged_) {   // v44.53: the samples of the SAMPLE engines (synth slots 0..2, chord = 3, chord 2 = 4), handed over the same way
            for (int k = 0; k < kNumSampleEngines; ++k) {
                const SynthPatch& sp = k < kNumSynthTracks ? pat.synthPatches[static_cast<size_t>(k)] : ChordPatchOf(pat, k - kNumSynthTracks);
                const SamplePtr want = sp.engineType == SynthEngineType::Sample ? sceneSynthSamples_[static_cast<size_t>(p)][static_cast<size_t>(k)] : SamplePtr();
                if (want != engine_->SynthSampleCurrent(k)) engine_->SynthSampleSet(k, want);
            }
        }
        engine_->GetMixer().kickSynth = pat.kick;
        if (kitsManaged_) {
            const DrumKit::BankPtr& b = sceneBanks_[static_cast<size_t>(p)] ? sceneBanks_[static_cast<size_t>(p)] : defaultBank_;
            if (b && b != engine_->GetKit()->CurrentBank()) engine_->GetKit()->Activate(b);
        }
    }
    // The kit banks per scene (null = the default bank). Called by AppState whenever a scene's kit changes; the banks must stay
    // referenced by the caller's cache too, so the audio thread never drops the last reference.
    void SetSceneBanks(const std::array<DrumKit::BankPtr, kNumPatterns>& banks, const DrumKit::BankPtr& def) {
        SceneLock lock(patternMutex_, "Sequencer::SetSceneBanks");
        sceneBanks_ = banks; defaultBank_ = def; kitsManaged_ = true;
        if (project_ && engine_) ApplySceneSound(PlayPatternIndex());
    }
    // v44.50: the sample per scene (null = none). Called by AppState whenever a scene's sample or sampler settings change; the samples stay
    // referenced by the caller's cache for the whole session, so the audio thread never drops the last reference.
    void SetSceneSamples(const std::array<SamplePtr, kNumPatterns>& samples) {
        SceneLock lock(patternMutex_, "Sequencer::SetSceneSamples");
        sceneSamples_ = samples; samplesManaged_ = true;
        if (project_ && engine_) ApplySceneSound(PlayPatternIndex());
    }
    // v44.53: the samples of the SAMPLE engines per scene: [scene][0..2 = synths, 3 = chord, 4 = chord 2] (null = none)
    static constexpr int kNumSampleEngines = kNumSynthTracks + kNumChordTracks;
    void SetSceneSynthSamples(const std::array<std::array<SamplePtr, kNumSampleEngines>, kNumPatterns>& samples) {
        SceneLock lock(patternMutex_, "Sequencer::SetSceneSynthSamples");
        sceneSynthSamples_ = samples;
        if (project_ && engine_) ApplySceneSound(PlayPatternIndex());
    }
    // C4b: the samples of the SAMPLE fills, by file name (the files of samples/ that a fill rule names). A fixed table, set by AppState
    // on the UI thread whenever a fill rule or the project changes; the samples stay referenced by AppState's cache, the audio thread only
    // compares names and copies a pointer.
    static constexpr int kMaxFillSamples = 32;
    struct FillSampleEntry { char name[FillRule::kSampleMax] = {}; SamplePtr sample; double nameBpm = 0.0; };   // nameBpm: TempoFromName(name), read on the UI thread
    void SetFillSamples(const std::array<FillSampleEntry, kMaxFillSamples>& table) {
        SceneLock lock(patternMutex_, "Sequencer::SetFillSamples");
        fillSamples_ = table;
    }
    static bool SamePatch(const SynthPatch& a, const SynthPatch& b) { return std::memcmp(&a, &b, sizeof(SynthPatch)) == 0; }
    // Index of the pattern that is actually being PLAYED: the chain's
    // current pattern while song mode is driving, otherwise the one being
    // edited (project_->currentPattern).
    // The tempo that plays: the playing scene's bpm, or the tempo a KEEP launch carried over (live decks). Everything timed on the
    // audio thread (step length, delay, sampler loops, fills, risers) reads this.
    float PlayBpm() const {
        const float o = bpmOverride_.load();
        if (o > 0.0f) return o;
        return project_ ? project_->patterns[static_cast<size_t>(PlayPatternIndex())].bpm : 120.0f;
    }
    bool TempoKept() const { return bpmOverride_.load() > 0.0f; }
    void EndTempoKeep() { bpmOverride_.store(0.0f); }   // the playing scene's own bpm again (its BPM was changed by hand)
    int PlayPatternIndex() const {
        if (songModeActive_ && project_ && project_->songChainLength > 0)
            return std::clamp(songPlayPattern_, 0, kNumPatterns - 1);
        const int pin = pinnedPlay_.load();
        if (pin >= 0) return pin;   // v44.51: the jam keeps playing while another tab edits something else
        return project_ ? project_->currentPattern : 0;
    }
    // v44.51: LIVE -> TRACK while the jam plays: the editor moves to a brick's scene, the player stays on the scene it was playing. Cleared
    // by Stop, by song mode, and by PlayHere / the next launch from LIVE (ReleasePin: playback follows the edited scene again).
    void PinPlayToCurrent() {
        SceneLock lock(patternMutex_, "Sequencer::PinPlayToCurrent");
        if (playing_.load() && project_ && !(songModeActive_ && project_->songChainLength > 0)) pinnedPlay_.store(project_->currentPattern);
    }
    void ReleasePin() { pinnedPlay_.store(-1); }
    // v44.58: the raw pin (-1 = none), for the UI to look at another scene for a moment (the armed scene of a queued launch) without moving the player
    int PinRaw() const { return pinnedPlay_.load(); }
    void SetPinRaw(int p) { pinnedPlay_.store(p); }
    // v44.58: EDIT mode on LIVE: the editor goes to scene `p`, the player stays on the scene it plays (pin it first).
    void PinPlayToPlaying() {
        SceneLock lock(patternMutex_, "Sequencer::PinPlayToPlaying");
        if (playing_.load() && project_ && !(songModeActive_ && project_->songChainLength > 0) && pinnedPlay_.load() < 0) pinnedPlay_.store(project_->currentPattern);
    }
    bool IsPinned() const { return pinnedPlay_.load() >= 0; }
    // true (default): the chain also moves the EDITED pattern so the
    // screen follows playback. false (desktop LIVE): the chain only moves
    // playback; the editor stays on whatever scene the user selected.
    void SetSongFollowsEdit(bool follow) { songFollowsEdit_ = follow; }
    bool SongFollowsEdit() const { return songFollowsEdit_; }
    // ---- Quantized scene launch ---------------------------------------------
    // Outside song mode the edited scene IS the played scene. LaunchScene()
    // switches to `p` immediately when stopped / quantize = NOW / song mode
    // is driving; otherwise it is queued and applied on the next beat, the next
    // bar line (4 beats) or the end of the playing scene's loop, Ableton-style.
    // A launch on a bar line or a loop end starts the new scene from its step 1
    // (RebaseTicks); NOW and BEAT keep the place in the bar, as before.
    // Thread-safe (takes the pattern lock). 0 = NOW, 1 = BEAT, 2 = BAR, 3 = LOOP.
    enum : int { kLaunchNow = 0, kLaunchBeat = 1, kLaunchBar = 2, kLaunchLoop = 3, kNumLaunchQuant = 4 };
    void SetLaunchQuantize(int q) { launchQuant_.store(std::clamp(q, 0, kNumLaunchQuant - 1)); }
    int LaunchQuantize() const { return launchQuant_.load(); }
    // Scene waiting for its boundary, or -1.
    int PendingScene() const { return pendingScene_.load(); }
    void ClearPendingScene() { pendingScene_.store(-1); }
    void LaunchScene(int p) {
        SceneLock lock(patternMutex_, "Sequencer::LaunchScene");
        if (!project_) return;
        p = std::clamp(p, 0, kNumPatterns - 1);
        if (!playing_.load() || launchQuant_.load() == 0 || songModeActive_) {
            pendingScene_.store(-1);
            ApplyScene(p);
            sceneBaseTick_ = playing_.load() ? globalTick_ + 1 : 0;   // step conditions: the next tick is the scene's first
        } else if (p == PlayPatternIndex()) {
            pendingScene_.store(-1);        // already there: cancels a queued launch
        } else {
            pendingScene_.store(p);
        }
    }
    // v44.54: a bar hook. While armed, FireTick calls it once on the next bar line (tick % StepsPerBar() == 0), under the pattern lock, on the
    // audio thread, and disarms it. The app uses it to apply the LIVE switches queued with NEXT BAR (mute / solo / groups).
    // SetBarHook and ArmBarHook take the pattern lock; the hook itself must not block or allocate.
    void SetBarHook(std::function<void()> fn) { SceneLock lock(patternMutex_, "Sequencer::SetBarHook"); barHook_ = std::move(fn); }
    void ArmBarHook(bool on) { barHookArmed_.store(on); }
    bool BarHookArmed() const { return barHookArmed_.load(); }
    // Ticks until the next bar line (0 when exactly on it); for the UI countdown.
    int TicksUntilBar() const { const int b = std::max(1, ClampGrid(project_ ? project_->patterns[PlayPatternIndex()].stepsPerBeat : 4) * 4); return (b - (globalTick_ % b)) % b; }
    // Ticks until the queued scene starts (0 if none queued); for UI countdown.
    int TicksUntilLaunch() const {
        if (pendingScene_.load() < 0 || !project_) return 0;
        const int q = LaunchQuantumTicks();
        return q - (globalTick_ % q);
    }

    // v44.40: the same countdown in beats, with the part of the current step already gone taken off (0 if nothing is queued).
    double BeatsUntilLaunch() const;
    double LaunchQuantumBeats() const;   // length of the launch grid in beats (1 for BEAT, 4 for BAR, the scene's loop for LOOP)
    // Length of the launch grid in ticks of the playing scene (1 for NOW).
    int LaunchQuantumTicks() const {
        if (!project_) return 1;
        const Pattern& p = project_->patterns[static_cast<size_t>(PlayPatternIndex())];
        const int spb = ClampGrid(p.stepsPerBeat);
        switch (launchQuant_.load()) {
            case kLaunchBeat: return std::max(1, spb);
            case kLaunchBar:  return std::max(1, 4 * spb);
            case kLaunchLoop: return std::max(1, p.masterLength);
            default:          return 1;
        }
    }

    // ---- Chord bank (see ChordScene in Types.h) ------------------------------
    // With Project::chordBankOn the chord track plays the steps of chord scene
    // `ChordSceneCur()`, independent of the pattern scene. LaunchChordScene uses the
    // same launch quantize as LaunchScene (NOW / BEAT / BAR / LOOP); the old chord is
    // released exactly on the boundary (or tied into the new one when both steps are
    // legato / full-length), so launching never cuts into the sound early.
    // CHORD 2: every chord call takes the chord lane (0 = CHORD, 1 = CHORD 2); each lane has its own bank, scene and launch.
    void LaunchChordScene(int c, int lane = 0) {
        SceneLock lock(patternMutex_, "Sequencer::LaunchChordScene");
        if (!project_) return;
        ChordLane& L = Lane(lane);
        c = std::clamp(c, 0, kNumChordScenes - 1);
        if (!playing_.load() || launchQuant_.load() == 0) {
            L.pendingScene.store(-1);
            ApplyChordScene(c, false, lane);
        } else if (c == L.sceneCur) {
            L.pendingScene.store(-1);   // already there: cancels a queued launch
        } else {
            L.pendingScene.store(c);
        }
    }
    // Jump straight to a chord scene (bank switched on, project loaded, ...).
    void SetChordSceneNow(int c, int lane = 0) {
        SceneLock lock(patternMutex_, "Sequencer::SetChordSceneNow");
        Lane(lane).pendingScene.store(-1);
        ApplyChordScene(std::clamp(c, 0, kNumChordScenes - 1), false, lane);
    }
    int ChordSceneCur(int lane = 0) const { return Lane(lane).sceneCur; }
    int PendingChordScene(int lane = 0) const { return Lane(lane).pendingScene.load(); }
    void ClearPendingChordScene(int lane = -1) { for (int l = 0; l < kNumChordTracks; ++l) if (lane < 0 || lane == l) cl_[static_cast<size_t>(l)].pendingScene.store(-1); }
    int TicksUntilChordLaunch(int lane = 0) const {
        if (Lane(lane).pendingScene.load() < 0 || !project_) return 0;
        const int q = LaunchQuantumTicks();
        return q - (globalTick_ % q);
    }
    // The track whose STEPS play for track `i` of pattern `p`: the chord scene's
    // track for a chord track while its bank is on, the pattern's own otherwise.
    const Track& StepTrack(const Pattern& p, int i) const {
        const int lane = ChordLaneOfTrack(i);
        if (lane >= 0 && project_ && project_->ChordBankOn(lane))
            return project_->ChordScenes(lane)[static_cast<size_t>(std::clamp(Lane(lane).sceneCur, 0, kNumChordScenes - 1))].track;
        return p.tracks[i];
    }

    // ---- Live chord override ---------------------------------------------
    // While a slot is selected, every ACTIVE chord-track step plays that
    // chord instead of the notes stored in the step -- so the chord can be
    // switched freely (1 of 4) while the rhythm programmed on the chord
    // track keeps running. slot < 0 = off. Caller holds PatternMutex().
    void SetChordLive(int slot, const int8_t* notes, int count, int lane = 0) {
        ChordLane& L = Lane(lane);
        L.liveCount = static_cast<uint8_t>(std::clamp(count, 0, 6));
        for (int i = 0; i < 6; ++i) L.liveNotes[static_cast<size_t>(i)] = i < count ? notes[i] : 60;
        L.liveSlot = L.liveCount > 0 ? slot : -1;
    }
    void ClearChordLive(int lane = -1) { for (int l = 0; l < kNumChordTracks; ++l) if (lane < 0 || lane == l) { cl_[static_cast<size_t>(l)].liveSlot = -1; cl_[static_cast<size_t>(l)].liveCount = 0; } }
    // C2: a chord played live from CHORD LAB while the loop plays: it starts on the next beat (LAUNCH NOW: the next step) through the
    // scene's PLAY layer and lasts until the next chord of the loop. Call under the scene lock. LiveChordSerial counts the chords that
    // started; LiveChordStart / Len say where in the chord loop the last one went (REC WHAT I PLAY writes it there).
    void QueueLiveChord(const int8_t* notes, int count, float velocity, int lane = 0) {
        CheckSceneLock("QueueLiveChord");
        ChordLane& L = Lane(lane);
        L.liveQCount = std::clamp(count, 0, 6);
        for (int i = 0; i < 6; ++i) L.liveQNotes[static_cast<size_t>(i)] = i < L.liveQCount ? notes[i] : 60;
        L.liveQVel = velocity;
        L.liveQ.store(L.liveQCount > 0);
    }
    // FREE PLAY: a chord from the keys while the transport is STOPPED, performed through the edited scene's PLAY layer (ARP, STRUM,
    // RHYTHM, STACK with a short GATE) on a clock of its own at the scene's tempo, starting at the key press and lasting while the key
    // is held. Call under the scene lock. FreeChordOn: false = nothing started (playing, or the scene's PLAY is a plain held stack:
    // the caller auditions the chord instead). FreeChordOff lets go of the lane's free chord (nothing when there is none). Play()
    // ends every free chord.
    bool FreeChordOn(const int8_t* notes, int count, float velocity, int lane = 0);
    void FreeChordOff(int lane = 0);
    bool FreeChordActive(int lane = 0) const { return Lane(lane).perfFree; }   // under the scene lock (tests); not for the screen without it
    bool LiveChordQueued(int lane = 0) const { return Lane(lane).liveQ.load(); }
    uint32_t LiveChordSerial(int lane = 0) const { return Lane(lane).liveSerial.load(); }
    // STEPS (format 25): which hit of the performed chord was scheduled last (the step of the STEPS row that sounds), -1 = none
    int PerfHitNow(int lane = 0) const { return Lane(lane).perfHit.load(std::memory_order_relaxed); }
    int LiveChordStart(int lane = 0) const { return Lane(lane).liveStart.load(); }
    int LiveChordLen(int lane = 0) const { return Lane(lane).liveLen.load(); }      // how long it sounds (it may hold over the loop restart)
    int LiveChordRecLen(int lane = 0) const { return Lane(lane).liveRecLen.load(); }   // what REC writes: up to the loop end, never past it
    int ChordLiveSlot(int lane = 0) const { return Lane(lane).liveSlot; }
    bool IsSongModeActive() const { return songModeActive_; }
    int SongChainPos() const { return songChainPos_; }
    int SongChainRepeatsLeft() const { return songChainRepeatsLeft_; }

    // ---- Arrangement overlays of the playing chain step (v44.5) -------------------------------------------------------
    // The chain step that drives playback, nullptr when song mode is off / the chain is empty.
    const ChainStep* PlayingChainStep() const {
        if (!songModeActive_ || !project_ || project_->songChainLength <= 0) return nullptr;
        return &project_->songChain[static_cast<size_t>(std::max(0, songChainPos_) % project_->songChainLength)];
    }
    // Progress 0..1 through the playing chain step (all its repeats), -1 when no chain step plays.
    double ChainStepProgress() const;
    // Steps in one pass of what plays now: the scene, or the shorter trim of the chain step.
    int LoopSteps() const;
    // v44.39: how far through the scene's loop we are (0..1) while a scene plays on LIVE; -1 when stopped or in song mode.
    double SceneProgress() const;
    // The fill that applies at `tick` (the scene's own, the chain step's override), and where in its window we are.
    FillState FillAt(int tick, FillRule* ruleOut = nullptr) const;
    bool FillActiveNow() const { return fillActiveUi_.load(); }
    bool StepFillNow() const { return stepFillUi_.load(); }   // any fill sounds (the scene's / brick's or the LIVE sample fill): what FILL / NOT FILL steps follow
    FillKind FillKindNow() const { return static_cast<FillKind>(fillKindCur_.load()); }
    // After the chain step's overlays were edited while it plays: take the new mute mask at once.
    void RefreshArrangement() { SceneLock lock(patternMutex_, "Sequencer::RefreshArrangement"); ApplyStepOverlay(); }

    // For UI playhead display: which step index each track is currently on.
    int GlobalTick() const { return globalTick_; }
    int ChordLoopPos(int len, int lane = 0) const { return ChordStepIndex(globalTick_, std::max(1, len), lane); }   // v44.43: where the chord loop is, for the CHORD LAB playhead
    int StepForTrack(int trackIndex) const;
    // REC MIDI (app/NoteRec.h). Call under the scene lock (between two audio blocks): where the next block starts, in ticks of the
    // playing scene, with the part of the tick already rendered. A sound started now is heard from exactly there.
    double TickPosNow() const;
    // The same place in the steps of track `trackIndex` (its own grid and length): step k of its loop starts at k (taken modulo
    // *lenOut, the loop in its steps); *ratioOut = its steps per scene tick (to turn a held time into a note length).
    double TrackStepPos(int trackIndex, double tickPos, int* lenOut, double* ratioOut) const;
    // Step conditions: which pass of its loop the track is on now (0 = the first pass after PLAY / the scene's launch; in song mode the
    // brick's repeats count). Read by the UI like StepForTrack.
    int PassForTrack(int trackIndex) const;

    // Live step/mixer editing from the UI thread must hold this lock --
    // it's the same lock RenderAndAdvance holds for the whole duration of
    // an audio callback, so any field the audio thread touches (pattern
    // bpm/swing/steps, mixer volume/pan/mute/solo) is race-free as long as
    // every UI-side mutation is also taken under it. Recursive because
    // RenderAndAdvance holds it around the whole callback while FireTick
    // (called from inside that callback) takes it again internally.
    SceneMutex& PatternMutex() { return patternMutex_; }
    // Called by scene-changing operations; true when the calling thread holds the lock. A miss is counted in SceneLockViolations().
    bool CheckSceneLock(const char* who) {
        if (patternMutex_.HeldByThisThread()) return true;
        if (sceneLockViolations_.fetch_add(1) == 0) std::fprintf(stderr, "[scene lock] %s called without the scene lock\n", who);
        return false;
    }
    int SceneLockViolations() const { return sceneLockViolations_.load(); }
    void ResetSceneLockViolations() { sceneLockViolations_.store(0); }
    // The EDITED pattern (what the UI shows). Playback uses PlayPattern().
    Pattern& CurrentPattern() { return project_->patterns[project_->currentPattern]; }
    Pattern& PlayPattern() { return project_->patterns[PlayPatternIndex()]; }

private:
    AudioEngine* engine_ = nullptr;
    Project* project_ = nullptr;

    std::atomic<bool> playing_{false};
    std::atomic<bool> liveBreakActive_{false};
    std::atomic<int> liveBreakIndex_{0};
    // Set true by SetLiveBreak, cleared by FireTick once it promotes the
    // break to active at the next bar boundary (tick % 16 == 0) -- this is
    // the launch-quantization queue: "wants to start, waiting for the top
    // of the next bar" vs. liveBreakActive_ meaning "currently playing".
    std::atomic<bool> liveBreakPending_{false};
    int liveBreakStartTick_ = 0; // audio-thread-only
    // Live SAMPLE fill -- see SetLiveSampleFill above.
    std::atomic<bool> liveSmpPending_{false}, liveSmpActive_{false};
    FillRule liveSmpRule_;          // under the scene lock
    int liveSmpLen_ = 3;            // under the scene lock
    int liveSmpPos_ = 0, liveSmpSteps_ = 0;   // audio-thread-only: steps played since it started, its length
    bool fillLiveWas_ = false;      // audio-thread-only: the window of the previous tick was the live one
    double riserTempoRate_ = 1.0;   // audio-thread-only: the tempo fit of the riser being armed (set when it is armed)

    // Riser bar-sync queue -- see SetPendingRiser above.
    std::atomic<bool> pendingRiserArmed_{false};
    std::atomic<int> pendingRiserIndex_{0};
    std::atomic<int> pendingRiserBars_{1};
    std::atomic<float> pendingRiserGain_{1.0f};
    std::atomic<int> riserTicksLeft_{-1};
    int globalTick_ = 0;
    int sceneBaseTick_ = 0;   // tick at which the playing scene was launched: step conditions count the passes from here
    double samplesIntoStep_ = 0.0; // how far we are into the current step's duration
    double freeSamples_ = 0.0;     // FREE PLAY (stopped): how far the free clock is into its current step

    // Step-probability roll (see Step::probability in Types.h). Owned here
    // rather than reusing AppState's UI-thread RngEngine() since FireTick
    // runs on the audio thread via RenderAndAdvance -- a fresh mt19937
    // seeded from random_device, same idiom AppState already uses for its
    // own randomization, just a separate instance for thread-safety.
    std::mt19937 rng_{std::random_device{}()};

    std::array<int, kNumSynthTracks> synthNoteOffTick_{};
    std::array<bool, kNumSynthTracks> synthNoteOffScheduled_{};

    // Phase 6: same scheduled-note-off bookkeeping as the 3 synths above, for a chord track. CHORD 2: everything a chord track needs
    // on the audio thread lives in one ChordLane, one per chord track (lane 0 = CHORD, track 9; lane 1 = CHORD 2, track 11).
    struct ChordLane {
        int noteOffTick = 0;
        bool noteOffScheduled = false;
        int heldCount = 0;   // voices currently gated by the chord track (for tie detection)
        // C2 (the PLAY layer): the chord the performer is playing while the scene's ChordPlay is not the default. Its events are asked
        // for one tick at a time (see FireTick / PerfEmit), so nothing is queued ahead and a stop or a new chord simply drops the rest.
        bool perfOn = false;
        ChordPerf perf;
        int perfTick = 0;            // ticks since the tick the chord started in
        double perfStart = 0.0;      // where in that tick it started (steps)
        std::array<int8_t, kMaxChordVoices> perfPrev{};   // the chord before, as voiced (SMOOTH VOICES)
        int perfPrevCount = 0;
        uint32_t perfStrikes = 0;
        // format 25 (STEPS): the hit of the performed chord in the tick just scheduled, for the STEPS row of CHORD LAB; -1 = none.
        // Written on the audio thread once per tick in PerfEmit (so it runs up to one tick plus the output latency ahead of what is
        // heard), and set to -1 by PerfStop / ResetNotes and once the chord's last release is out. Display only, never read back.
        std::atomic<int> perfHit{-1};
        bool perfFree = false;       // the perf is a FREE PLAY chord (keys, transport stopped), timed by freeSamples_, not by the ticks
        // C2: a chord queued from CHORD LAB (QueueLiveChord), and where the last one started
        std::atomic<bool> liveQ{false};
        std::array<int8_t, 6> liveQNotes{};
        int liveQCount = 0;
        float liveQVel = 0.85f;
        std::atomic<uint32_t> liveSerial{0};
        std::atomic<int> liveStart{0}, liveLen{0}, liveRecLen{0};
        // the live chord override (SetChordLive)
        int liveSlot = -1;
        uint8_t liveCount = 0;
        std::array<int8_t, 6> liveNotes{{60, 60, 60, 60, 60, 60}};
        // Chord bank playback state (audio thread / under the pattern lock).
        int sceneCur = 0;
        int baseTick = 0;                  // tick at which the playing chord scene started (its step 0)
        std::atomic<int> pendingScene{-1};
        void ResetNotes() { noteOffScheduled = false; heldCount = 0; perfOn = false; perfFree = false; perfHit.store(-1, std::memory_order_relaxed); }
    };
    std::array<ChordLane, kNumChordTracks> cl_;
    ChordLane& Lane(int lane) { return cl_[lane == 1 ? 1u : 0u]; }
    const ChordLane& Lane(int lane) const { return cl_[lane == 1 ? 1u : 0u]; }
    void StartChord(const Pattern& p, int lane, std::array<int8_t, 6> notes, int count, int lenSteps, float velocity, double off, int ratchet, bool slideFirst);
    void PerfEmit(int lane);               // schedules the events of the lane's perf that fall in its tick perfTick, then moves on one tick
    void PerfStop(int lane, double at);    // ends the chord being performed: every voice lets go at `at` (steps into this tick)
    // Sets up the lane's perf for a chord (SMOOTH VOICES against the chord before, OCTAVES) and plays its first tick (start = steps into it).
    void PerfBegin(int lane, const ChordPlay& cpl, int stepsPerBeat, const int8_t* notes, int count, double span, float velocity, double start);
    void DropPendingChordVoices(int lane);   // forgets the lane's scheduled chord-voice events (a free chord let go mid-tick)
    void RenderFree(float* out, int numFrames, int sampleRate);   // stopped with a FREE PLAY chord: the free clock drives its perf

    // A ratcheted step (Step::ratchet > 1) needs extra retriggers fired
    // partway through its own duration, not just at the step boundary.
    // FireTick schedules them here (as a fraction 0..1 of the CURRENT
    // step's length) with everything needed to fire the hit captured up
    // front, so RenderAndAdvance can stop sub-chunks at each one and fire
    // it sample-accurately, the same way it already does for step
    // boundaries. Captured by value rather than re-reading Track/Step
    // later so a pattern-bank switch mid-step can't change what fires.
    struct RatchetEvent {
        float fraction = 0.0f; // 0..1 within the step, when this fires
        bool isDrum = true;
        DrumSlot drumSlot = DrumSlot::Kick;
        uint8_t drumVariant = 0;
        DrumVoiceParams drumParams;
        int synthIndex = 0;
        int8_t synthNote = 60;
        float velocity = 0.8f;
        double gateFrames = -1.0;   // sampler ENV: how long the step holds this hit, in output frames (< 0 = no gate)
        // Phase 6: a ratcheted Chord-track step re-strikes the SAME set of
        // notes each retrigger (captured up front, same "don't re-read
        // Track/Step later" reasoning as everything else here) -- isChord
        // is a 3rd category alongside isDrum's true/false, not a 3rd bool
        // flag combined with isDrum, so FireRatchetEvent's dispatch stays
        // an unambiguous 3-way branch.
        bool isChord = false;
        bool isSampler = false;   // v44.50: the SAMPLER track
        std::array<int8_t, 6> chordNotes{};
        int chordCount = 0;
        bool slide = false;    // v39: a delayed main hit carries its legato / tie flag
        int8_t pumpIndex = -1;       // sidechain: a steady-beat pump fired on a swung off-beat (see FireTick)
        bool isChordVoice = false;   // C2: one tone of the PLAY layer: voice >= 0 starts / releases it, voice -1 releases the whole pool
        int8_t chordVoice = -1;
        bool chordOn = false;
        int8_t chordLane = 0;        // CHORD 2: which chord track a chord / chord tone event belongs to
    };
    std::vector<RatchetEvent> pendingRatchets_;
    static constexpr size_t kMaxPendingRatchets = 512;   // N1: reserved in Init (11 tracks x 4 ratchets per tick is far below)

    // v39 microtiming. Every tick has the same length (swing and nudge are offsets of the HITS, not of the grid, so a
    // bar never changes its length). A hit that is due before its own tick (negative nudge, drum tracks only) is
    // scheduled by the lookahead at the end of the previous FireTick; this remembers which (track, tick, pattern) was
    // already handled and whether its probability roll came up, so the next FireTick does not fire it a second time.
    struct Prefire { int tick = -1; int pattern = -1; bool play = false; };
    std::array<Prefire, kNumTracks> prefire_{};
    double HitOffset(const Track& t, const Pattern& p, int tick, const Step& s) const;   // fraction of a step, see Sequencer.cpp
    void ScheduleHit(double x, const RatchetEvent& ev);
    void LookaheadEarlyHits(int tick);

    SceneMutex patternMutex_;
    float lastSamplerBpm_ = 0.0f;   // v44.52: the tempo the sampler voice was last told
    std::atomic<int> sceneLockViolations_{0};

    // Song/chain mode playback state -- see SetSongModeActive above.
    bool songModeActive_ = false;
    std::atomic<int> songLoopLo_{-1}, songLoopHi_{-1};   // v44.28: repeat a range of steps (lo < 0 = off)
    std::atomic<bool> songLoopStep_{false};   // v44.10: repeat the playing step
    std::atomic<bool> songRunOnce_{false};    // v44.10: stop after the last step instead of wrapping
    bool songEnded_ = false;                  // set by AdvanceSongChain when the track has just ended (audio thread)
    int songChainPos_ = 0;         // index into project_->songChain currently playing
    bool songFollowsEdit_ = true;
    int songPlayPattern_ = 0;      // pattern the chain is currently playing (song mode only)
    std::atomic<int> launchQuant_{kLaunchBar};   // see LaunchScene (default: next bar)
    // Live decks: a scene launched on a bar line / loop end starts from its own step 1. The tick counter starts again at 0 and every
    // stored absolute tick moves with it (note-offs are counted as ticks left, so they need nothing). Audio thread, under the pattern lock.
    // RAMP (live decks): while a launch of a RAMP scene waits, FireTick glides bpmOverride_ from rampFrom_ to the scene's bpm over the
    // rampTotal_ ticks that were left when the glide began. Cancelled: back to rampRestore_ (the override before the glide). Audio thread.
    bool rampActive_ = false;
    int rampTarget_ = -1, rampTotal_ = 1;
    int rampQuant_ = 0, rampLeft_ = 0;   // the launch grid and the ticks left on the last tick (a change restarts the glide from where it is)
    float rampFrom_ = 120.0f, rampRestore_ = 0.0f;
    void UpdateTempoRamp(int tick);
    float RampBpmAt(int left) const;
    double FramesAhead(int tick, int ticks, int sampleRate) const;
    std::atomic<float> bpmOverride_{0.0f};   // > 0: a KEEP launch plays the scene at this tempo (see PlayBpm); cleared by Stop / Play / song mode
    bool loopRestarted_ = false;   // ApplySceneSound has just restarted the sampler LOOP (a launch boundary then does not restart it again)
    void RebaseTicks() {
        const int d = globalTick_;
        if (d == 0) return;
        globalTick_ = 0;
        for (ChordLane& L : cl_) L.baseTick -= d;
        sceneBaseTick_ -= d;
        liveBreakStartTick_ -= d;
    }
    std::atomic<int> pendingScene_{-1};
    std::function<void()> barHook_;               // v44.54: see SetBarHook (under the pattern lock)
    std::atomic<bool> barHookArmed_{false};
    void ApplyChordScene(int c, bool onBoundary, int lane);
    int ChordStepIndex(int tick, int len, int lane) const {
        if (!project_ || !project_->ChordBankOn(lane)) return tick % len;
        int d = (tick - Lane(lane).baseTick) % len;
        return d < 0 ? d + len : d;
    }
    void ApplyRepeaterRequest(bool immediate, int tick = 0);   // stutter on / off / density on the grid, see Sequencer.cpp
    std::atomic<int> pinnedPlay_{-1};
    // v44.58: scenes in the same LINK group share mute and solo: arriving from one to another, the new one takes the flags of the old one
    // (a flag changed while they were apart cannot be heard as a jump). Under the pattern lock.
    void CarryLinkedFlags(int from, int to) {
        if (!project_ || from == to || from < 0 || to < 0 || from >= kNumLiveScenes || to >= kNumLiveScenes) return;
        const uint8_t g = project_->sceneLink[static_cast<size_t>(from)];
        if (g == 0 || g != project_->sceneLink[static_cast<size_t>(to)]) return;
        for (int t = 0; t < kNumTracks; ++t) {
            project_->patterns[static_cast<size_t>(to)].tracks[static_cast<size_t>(t)].mute = project_->patterns[static_cast<size_t>(from)].tracks[static_cast<size_t>(t)].mute;
            project_->patterns[static_cast<size_t>(to)].tracks[static_cast<size_t>(t)].solo = project_->patterns[static_cast<size_t>(from)].tracks[static_cast<size_t>(t)].solo;
        }
    }
    void ApplyScene(int p) {
        // live decks: a scene set to KEEP plays on at the tempo that is playing; any other launch (or a stopped player) takes its own tempo
        // (launching the scene that already plays, LAUNCH = NOW, leaves the tempo as it is)
        // a RAMP ends on its landing: the scene takes its own tempo (not KEEP, so 0 below). Any other launch while it glides (the
        // playing scene again with LAUNCH = NOW) first puts back the tempo from before the glide, so it never stays mid-glide.
        if (rampActive_) bpmOverride_.store(rampRestore_);
        rampActive_ = false; rampTarget_ = -1;
        if (p != PlayPatternIndex() || !playing_.load() || songModeActive_) {
            const bool keep = playing_.load() && !songModeActive_ && p != PlayPatternIndex() && project_->patterns[static_cast<size_t>(std::clamp(p, 0, kNumPatterns - 1))].launchTempo == Pattern::kLaunchTempoKeep;
            bpmOverride_.store(keep ? PlayBpm() : 0.0f);
        }
        lastSamplerBpm_ = 0.0f;   // RenderAndAdvance tells the sampler the tempo again
        CarryLinkedFlags(PlayPatternIndex(), p);
        if (pinnedPlay_.load() >= 0 && !(songModeActive_ && project_->songChainLength > 0)) {   // a launch that was queued on LIVE lands while TRACK is open: the editor stays where it is
            pinnedPlay_.store(p == project_->currentPattern ? -1 : p);   // v44.58: launching the scene that is being edited ends the pin
            project_->liveScene = p;
            engine_->GetMixer().SyncFromPattern(project_->patterns[p]);
            ApplySceneSound(p);
            return;
        }
        project_->currentPattern = p;
        if (!(songModeActive_ && project_->songChainLength > 0)) {
            engine_->GetMixer().SyncFromPattern(project_->patterns[p]);
            ApplySceneSound(p);
        }
    }
    std::array<SamplePtr, kNumPatterns> sceneSamples_{};
    std::array<std::array<SamplePtr, kNumSampleEngines>, kNumPatterns> sceneSynthSamples_{};   // v44.53
    bool samplesManaged_ = false;
    std::array<DrumKit::BankPtr, kNumPatterns> sceneBanks_{};
    DrumKit::BankPtr defaultBank_;
    bool kitsManaged_ = false;
    int songBrickPass_ = 0;        // step conditions: passes of the playing brick since it started (its repeats, and LOOP of it)
    int songChainRepeatsLeft_ = 0; // full pattern loops remaining at songChainPos_ before advancing

    double SamplesPerStep(int sampleRate) const;
    double SamplesPerSixteenth(int sampleRate) const;
    int StepsPerBeat() const;      // 4 on the classic 1/16 grid, see Pattern::stepsPerBeat
    int StepsPerBar() const;
    void FireTick(int tick);
    int StepPass(const Track& t, int tick, int len) const;   // the pass of `t` at `tick` (see PassForTrack)
    // Own grid of a track (format 23): a track whose steps are counted in another grid than its scene's is placed in time. At every
    // tick (a step of the SCENE grid) FireOwnGrid fires the hits of the track's steps that fall inside this tick, each at its exact
    // place (the same sub-step scheduling as swing and nudge). The probability / condition of a step is decided once, when its first
    // hit is due, and remembered for the ratchets that land in later ticks (ownRoll_).
    struct OwnFrame {
        int spbS = 4, spbT = 4;   // steps per beat of the scene and of the track
        int lenT = 16;            // the track's loop, in its own steps
        int lenS = 16;            // the scene's length in scene steps (a SCENE-length track restarts with it)
        bool sceneLen = true;     // the track follows the scene's length
        int lt = 0, base = 0;     // tick inside the frame, and the tick the frame starts on
    };
    OwnFrame OwnGridFrame(const Track& t, const Pattern& p, int tick) const;
    int OwnGridPass(const Track& t, const OwnFrame& f, int k) const;   // the pass of own-grid step k (frame position) for step conditions
    bool OwnGridDecide(int ti, const Track& t, const OwnFrame& f, int k, const Step& st, int tick, bool fillActive);
    bool OwnGridTies(const Track& t, const Pattern& p, int tick) const;   // the first step starting in this tick ties to the note before (synths)
    bool OwnEarlyCertain(int tick) const;   // the next tick surely plays on in this scene (pulled-ahead hits may sound now)
    void FireOwnGrid(int ti, const Track& t, const Pattern& p, int tick, bool fillActive, bool tied);
    struct OwnRoll { int pattern = -1; int base = 0; int k = -1; int tick = -1; bool play = false; bool earlyFired = false; };   // earlyFired: its pulled-ahead hits sounded in an earlier tick
    std::array<std::array<OwnRoll, 4>, kNumTracks> ownRoll_{};
    void FireRatchetEvent(const RatchetEvent& ev);
    // Called from RenderAndAdvance right after the tick that just wrapped
    // past the pattern's own length -- moves to the next chain step (or
    // just decrements the repeat counter if the current step isn't done
    // looping yet). Wraps back to chain step 0 after the last one, so a
    // programmed chain loops indefinitely, matching how a live performer
    // would expect "song mode" to behave (no separate stop-at-the-end
    // concept -- turn it off manually, or switch patterns, to break out).
    void AdvanceSongChain();
    // v44.5: the mute mask of the playing chain step goes to the mixer (0 when stopped / song mode off).
    void ApplyStepOverlay();
    // v44.6: level / filter sweeps of the playing chain step, evaluated at the current position (progress over all its repeats).
    void UpdateAutomation(int sampleRate);
    void ApplyDrumMods(DrumVoiceParams& p, int slot) const;   // v44.38
    std::atomic<int> fillKindCur_{0};      // the kind chosen for the fill that plays now (Random is resolved at the start of a window)
    int fillBreakCur_ = 0;                 // the library break chosen for a Break fill
    bool fillWas_ = false;
    int fillPosPrev_ = -1;                 // the window position of the previous tick (-1 = outside a window)
    bool fillDrumsMute_ = true;            // C4b: the SAMPLE fill that plays now silences the drums
    std::array<FillSampleEntry, kMaxFillSamples> fillSamples_{};
    void StartFillSample(const FillRule& rule, const FillState& fs, float gain);
    std::atomic<bool> fillActiveUi_{false};
    std::atomic<bool> stepFillUi_{false};
    int riserArmedFor_ = -1;               // chain position whose next-step transition was already armed
};

} // namespace t8
