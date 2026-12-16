#include <chrono>
#include "Sequencer.h"
#include "TempoName.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace t8 {

int TrackSampleVariant(const Track& t) {
    int count[256] = {0};
    int active = 0;
    for (const Step& st : t.steps) if (st.active) { ++count[StepVariant(t, st)]; ++active; }
    if (!active) return t.defaultVariant;   // nothing written yet: the track's default sample
    int best = 0;
    for (int v = 1; v < 256; ++v) if (count[v] > count[best]) best = v;
    return best;
}


void Sequencer::Init(AudioEngine* engine, Project* project) {
    engine_ = engine;
    project_ = project;
    pendingRatchets_.reserve(kMaxPendingRatchets);   // N1 (LIVE-9): filled on the audio thread, so the room is made here
    globalTick_ = 0;
    sceneBaseTick_ = 0;
    samplesIntoStep_ = 0.0;
    synthNoteOffScheduled_.fill(false);
    for (ChordLane& L : cl_) { L.baseTick = 0; L.ResetNotes(); L.perfPrevCount = 0; }
    pendingRatchets_.clear();
    prefire_.fill(Prefire{});
}

void Sequencer::Play() {
    SceneLock lock(patternMutex_, "Sequencer::Play");
    for (int l = 0; l < kNumChordTracks; ++l)   // FREE PLAY chords end: the loop takes over the chord tracks
        if (Lane(l).perfFree) { engine_->ChordNoteOff(l); Lane(l).ResetNotes(); }
    playing_ = true;
    globalTick_ = 0;
    for (ChordLane& L : cl_) L.baseTick = 0;
    sceneBaseTick_ = 0;
    samplesIntoStep_ = 0.0;
    pendingRatchets_.clear();
    prefire_.fill(Prefire{});
    fillWas_ = false; fillPosPrev_ = -1; fillLiveWas_ = false; fillActiveUi_.store(false); stepFillUi_.store(false); riserArmedFor_ = -1; songBrickPass_ = 0;
    liveSmpActive_.store(false);   // a pending live fill stays: tick 0 is a bar line, it starts at once
    bpmOverride_.store(0.0f);      // a scene starts at its own tempo
    rampActive_ = false; rampTarget_ = -1;
    ApplyStepOverlay();
    engine_->SamplerSetTempo(PlayBpm());
    engine_->SamplerLoopRestart();   // v44.52: a sampler LOOP starts with the first step
    FireTick(0); // sound step 1 immediately instead of waiting a full step
}

void Sequencer::Stop() {
    SceneLock lock(patternMutex_, "Sequencer::Stop");
    playing_ = false;
    pinnedPlay_.store(-1);
    pendingScene_.store(-1);
    bpmOverride_.store(0.0f);
    rampActive_ = false; rampTarget_ = -1;
    for (ChordLane& L : cl_) L.pendingScene.store(-1);
    pendingRiserArmed_.store(false);
    riserTicksLeft_.store(-1);
    globalTick_ = 0;
    for (ChordLane& L : cl_) L.baseTick = 0;
    sceneBaseTick_ = 0;
    samplesIntoStep_ = 0.0;
    pendingRatchets_.clear();
    prefire_.fill(Prefire{});
    for (int s = 0; s < kNumSynthTracks; ++s) {
        engine_->SynthNoteOff(s);
        synthNoteOffScheduled_[s] = false;
    }
    for (int l = 0; l < kNumChordTracks; ++l) engine_->ChordNoteOff(l);
    engine_->ChordAuditionOff();
    engine_->SamplerFadeOut();
    for (ChordLane& L : cl_) { L.ResetNotes(); L.perfPrevCount = 0; L.liveQ.store(false); }
    fillWas_ = false; fillPosPrev_ = -1; fillLiveWas_ = false; fillActiveUi_.store(false); stepFillUi_.store(false);
    liveSmpPending_.store(false); liveSmpActive_.store(false);
    engine_->FillSampleStop();
    ApplyStepOverlay();   // not playing: the arrangement mutes let go
}

void Sequencer::Panic() {
    SceneLock lock(patternMutex_, "Sequencer::Panic");
    pendingRatchets_.clear();
    for (int s = 0; s < kNumSynthTracks; ++s) {
        engine_->SynthNoteOff(s);
        synthNoteOffScheduled_[s] = false;
    }
    for (int l = 0; l < kNumChordTracks; ++l) engine_->ChordNoteOff(l);
    engine_->SamplerFadeOut();
    for (ChordLane& L : cl_) L.ResetNotes();
}

void Sequencer::PlayChainFrom(int pos, bool loopBrick) {
    SceneLock lock(patternMutex_, "Sequencer::PlayChainFrom");
    if (!project_ || project_->songChainLength <= 0) { if (!playing_) Play(); return; }
    if (playing_) Stop();   // a clean restart: held notes are released, the clock goes back to the first step
    songLoopStep_.store(loopBrick);
    SetSongModeActive(true, pos);
    Play();
}

void Sequencer::TogglePlay() {
    if (playing_) Stop(); else Play();
}

double Sequencer::SamplesPerStep(int sampleRate) const {
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    float bpm = std::max(20.0f, PlayBpm());
    // one step = a beat / stepsPerBeat (1/16 notes by default, 1/32 or triplets on the other grids)
    double secondsPerStep = 60.0 / bpm / ClampGrid(p.stepsPerBeat);
    return secondsPerStep * sampleRate;
}

// The length of a 16th note, whatever the grid: the stutter / beat repeat is counted in these.
double Sequencer::SamplesPerSixteenth(int sampleRate) const {
    return 60.0 / std::max(20.0f, PlayBpm()) / 4.0 * sampleRate;
}

double Sequencer::BeatsUntilLaunch() const {
    if (!project_ || pendingScene_.load() < 0) return 0.0;
    const double stepLen = std::max(1.0, SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate));
    const double frac = std::clamp(samplesIntoStep_ / stepLen, 0.0, 1.0);
    return std::max(0.0, (static_cast<double>(TicksUntilLaunch()) - frac) / static_cast<double>(std::max(1, StepsPerBeat())));
}
double Sequencer::LaunchQuantumBeats() const {
    if (!project_) return 1.0;
    const int spb = std::max(1, StepsPerBeat());
    return static_cast<double>(LaunchQuantumTicks()) / static_cast<double>(spb);
}
int Sequencer::StepsPerBeat() const { return ClampGrid(project_->patterns[PlayPatternIndex()].stepsPerBeat); }
int Sequencer::StepsPerBar() const { return 4 * StepsPerBeat(); }

// Where inside its own tick a hit of this step sounds, as a fraction of a step (v39).
//  * swing: on every odd tick the hit is delayed by swing/2 of a step (the track's own swing if it has one, else the
//    pattern's). Every tick keeps the same length, so a bar lasts exactly as long as it should whatever the swing.
//  * nudge: the step's own microtiming, +-50 % of a step.
// Negative results (a nudge to the front) are only honoured for drum tracks -- the lookahead in FireTick schedules those
// hits inside the previous tick. Synth and chord tracks are clamped to 0 (their note-offs and legato logic are tick based).
double Sequencer::HitOffset(const Track& t, const Pattern& p, int tick, const Step& s) const {
    return StepHitOffset(t, p, tick, s);
}

// x = when the hit sounds inside the current tick (fraction of a step). x <= 0 -> right now.
void Sequencer::ScheduleHit(double x, const RatchetEvent& ev) {
    if (x <= 0.0) { FireRatchetEvent(ev); return; }
    RatchetEvent e = ev;
    e.fraction = static_cast<float>(std::min(x, 0.999));
    if (pendingRatchets_.size() < pendingRatchets_.capacity()) pendingRatchets_.push_back(e);   // full: the hit is dropped (never grows on the audio thread)
}

namespace {
inline int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
}

int Sequencer::StepPass(const Track& t, int tick, int len) const {
    len = std::max(1, len);
    if (const ChainStep* cs = PlayingChainStep()) {
        // song mode: the tick starts again at every pass of the brick, so its passes are what counts (its repeats and a LOOP of it; a
        // track shorter than the brick also counts its own passes inside each one)
        const Pattern& p = project_->patterns[PlayPatternIndex()];
        const int loopLen = std::max(1, ChainStepLoopSteps(p, *cs));
        // (rounded up, so a track whose length does not divide the brick never gets the same number twice)
        return songBrickPass_ * ((loopLen + len - 1) / len) + std::max(0, tick) / len;
    }
    if (t.type == TrackType::Chord && project_ && project_->ChordBankOn(t.slotIndex)) return std::max(0, FloorDiv(tick - Lane(t.slotIndex).baseTick, len));   // the chord loop counts from its own launch
    return std::max(0, FloorDiv(tick, len) - FloorDiv(sceneBaseTick_, len));
}

int Sequencer::PassForTrack(int trackIndex) const {
    if (!project_) return 0;
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    const Track& t = StepTrack(p, trackIndex);
    if (TrackOnOwnGrid(t, p)) {
        const OwnFrame f = OwnGridFrame(t, p, globalTick_);
        return OwnGridPass(t, f, FloorDiv(f.lt * f.spbT, f.spbS));
    }
    return StepPass(t, globalTick_, t.useOwnLength ? t.length : p.masterLength);
}

int Sequencer::StepForTrack(int trackIndex) const {
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    const Track& t = StepTrack(p, trackIndex);
    if (TrackOnOwnGrid(t, p)) {   // format 23: the step of its own grid that is sounding now (counted at the scene's tick)
        const OwnFrame f = OwnGridFrame(t, p, globalTick_);
        return FloorDiv(f.lt * f.spbT, f.spbS) % std::max(1, f.lenT);
    }
    int len = t.useOwnLength ? t.length : p.masterLength;
    len = std::max(1, len);
    if (t.type == TrackType::Chord) return ChordStepIndex(globalTick_, len, t.slotIndex);   // chord bank: counts from its own launch
    return globalTick_ % len;
}

double Sequencer::TickPosNow() const {
    const double stepLen = std::max(1.0, SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate));
    return static_cast<double>(std::max(0, globalTick_)) + std::clamp(samplesIntoStep_ / stepLen, 0.0, 0.999999);
}

double Sequencer::TrackStepPos(int trackIndex, double tickPos, int* lenOut, double* ratioOut) const {
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    const Track& t = StepTrack(p, std::clamp(trackIndex, 0, kNumTracks - 1));
    tickPos = std::max(0.0, tickPos);
    const int tick = static_cast<int>(std::floor(tickPos));
    const double frac = tickPos - tick;
    if (TrackOnOwnGrid(t, p)) {   // counted like StepForTrack: the scene's tick in the loop, turned into the track's own steps
        const OwnFrame f = OwnGridFrame(t, p, tick);
        const double r = static_cast<double>(f.spbT) / static_cast<double>(std::max(1, f.spbS));
        *lenOut = std::max(1, f.lenT); *ratioOut = r;
        return (f.lt + frac) * r;
    }
    *lenOut = std::max(1, t.useOwnLength ? t.length : p.masterLength);
    *ratioOut = 1.0;
    if (t.type == TrackType::Chord && project_->ChordBankOn(t.slotIndex)) return tickPos - Lane(t.slotIndex).baseTick;   // the chord loop counts from its own launch
    return tickPos;
}

// Stutter / beat-repeat requests: a press waits for the next step boundary (the
// next beat for windows of 4+ steps), so the captured window - and with it the
// loop - lies on the grid. `immediate` = sequencer stopped, nothing to align to.
void Sequencer::ApplyRepeaterRequest(bool immediate, int tick) {
    Mixer& mx = engine_->GetMixer();
    if (mx.repeaterOn == mx.repeaterWantOn && mx.repeaterDensityIndex == mx.repeaterWantDensity) return;
    if (!immediate) {
        int idx = std::clamp(mx.repeaterWantDensity, 0, kNumRepeaterDensities - 1);
        int gran = std::clamp(static_cast<int>(std::lround(kRepeaterDensities[idx].stepFraction)), 1, 4);
        gran = std::max(1, static_cast<int>(std::lround(gran * StepsPerBeat() / 4.0)));   // counted in 16ths, ticks differ on other grids
        if (tick % gran != 0) return;
    }
    mx.repeaterDensityIndex = mx.repeaterWantDensity;
    mx.repeaterOn = mx.repeaterWantOn;
}

// Switches the playing chord scene. On a tick boundary the old chord is simply due for
// its release right now (FireTick's note-off logic below decides between releasing and
// tying it into the new scene's first step); outside a tick it is released at once.
void Sequencer::ApplyChordScene(int c, bool onBoundary, int lane) {
    ChordLane& L = Lane(lane);
    L.sceneCur = c;
    if (onBoundary) {
        L.baseTick = globalTick_;
        if (L.noteOffScheduled) L.noteOffTick = 0;
        if (L.perfOn) PerfStop(lane, 0.0);
    } else {
        L.baseTick = playing_.load() ? globalTick_ + 1 : 0;
        if (L.noteOffScheduled || L.heldCount > 0 || L.perfOn) {
            engine_->ChordNoteOff(lane);
            L.ResetNotes();
        }
    }
}

void Sequencer::PerfStop(int lane, double at) {
    RatchetEvent ev;
    ev.isDrum = false; ev.isChordVoice = true; ev.chordVoice = -1; ev.chordOn = false; ev.chordLane = static_cast<int8_t>(lane);
    ScheduleHit(at, ev);
    Lane(lane).perfOn = false;
    Lane(lane).perfHit.store(-1, std::memory_order_relaxed);
}

void Sequencer::PerfEmit(int lane) {
    ChordLane& L = Lane(lane);
    if (!L.perfOn) return;
    // the chord started perfStart steps into its first tick: tick j covers the chord's times [j - perfStart, j + 1 - perfStart)
    const double lo = static_cast<double>(L.perfTick) - L.perfStart, hi = lo + 1.0;
    ChordPerfEvents(L.perf, lo, hi, [&](const ChordPerfEvent& e) {
        RatchetEvent ev;
        ev.isDrum = false; ev.isChordVoice = true; ev.chordLane = static_cast<int8_t>(lane);
        ev.chordVoice = e.voice; ev.chordOn = e.on; ev.synthNote = e.note; ev.velocity = L.perf.velocity;
        ScheduleHit(e.at - lo, ev);
    });
    ++L.perfTick;
    const double rate = std::max(0.25, L.perf.rate);
    L.perfHit.store(lo < L.perf.span ? static_cast<int>(std::max(0.0, lo + 0.999) / rate) : -1, std::memory_order_relaxed);   // the hit sounding at this tick's end
    if (lo > L.perf.span + 1.0) { L.perfOn = false; L.perfHit.store(-1, std::memory_order_relaxed); }   // every release is out
}

void Sequencer::PerfBegin(int lane, const ChordPlay& cpl, int stepsPerBeat, const int8_t* notes, int count, double span, float velocity, double start) {
    ChordLane& L = Lane(lane);
    L.noteOffScheduled = false;
    L.heldCount = 0;
    ChordPerf& c = L.perf;
    c.play = cpl;
    ChordPlay one = cpl; one.octaves = 1;   // the chord as voiced (SMOOTH VOICES), without the OCTAVES copies: the chord "before" next time
    int8_t base[kMaxChordVoices];
    const int baseN = ChordPerfVoice(notes, count, one, L.perfPrev.data(), L.perfPrevCount, base);
    ChordPlay dbl = cpl; dbl.smooth = false;
    c.count = ChordPerfVoice(base, baseN, dbl, nullptr, 0, c.notes.data());
    L.perfPrevCount = baseN;
    for (int k = 0; k < baseN; ++k) L.perfPrev[static_cast<size_t>(k)] = base[k];
    c.span = span;
    c.rate = ChordPerfRateSteps(cpl, stepsPerBeat);
    c.velocity = velocity;
    c.strike = L.perfStrikes++;
    L.perfOn = true;
    L.perfTick = 0;
    L.perfStart = std::clamp(start, 0.0, 0.999);
    PerfEmit(lane);
}

void Sequencer::DropPendingChordVoices(int lane) {
    for (size_t i = 0; i < pendingRatchets_.size(); ) {   // erase never allocates
        const RatchetEvent& e = pendingRatchets_[i];
        if (e.isChordVoice && e.chordLane == lane) pendingRatchets_.erase(pendingRatchets_.begin() + static_cast<long>(i));
        else ++i;
    }
}

// FREE PLAY (sem 2026-12-15): with the transport stopped, a chord key plays the edited scene's PLAY layer at once, on its own clock.
// The chord lasts while the key is held (its span is "endless": ~1e6 steps, about a day at 120 BPM), so ARP / RHYTHM run on and STRUM /
// STACK hold until the key goes up; then everything lets go at once (FreeChordOff).
bool Sequencer::FreeChordOn(const int8_t* notes, int count, float velocity, int lane) {
    CheckSceneLock("FreeChordOn");
    if (playing_.load() || !project_ || !engine_ || count <= 0) return false;
    const Pattern& p = project_->patterns[static_cast<size_t>(PlayPatternIndex())];
    const ChordPlay& cpl = ChordPlayOf(p, lane);
    if (cpl.IsDefault() || ChordPlayIsHeldStack(cpl)) return false;
    ChordLane& L = Lane(lane);
    if (L.perfFree) { DropPendingChordVoices(lane); PerfStop(lane, 0.0); }   // a new key while one is held: the new chord takes over now
    if (!Lane(1 - (lane == 1 ? 1 : 0)).perfFree) freeSamples_ = 0.0;   // the clock starts at the key press (unless the other chord track runs on it)
    const double stepLen = std::max(1.0, SamplesPerStep(engine_->SampleRate()));
    const double start = std::clamp(freeSamples_ / stepLen, 0.0, 0.999);
    L.perfFree = true;
    PerfBegin(lane, cpl, p.stepsPerBeat, notes, count, 1.0e6, velocity, start);
    return true;
}

void Sequencer::FreeChordOff(int lane) {
    CheckSceneLock("FreeChordOff");
    ChordLane& L = Lane(lane);
    if (!L.perfFree) return;
    DropPendingChordVoices(lane);
    PerfStop(lane, 0.0);   // fires at once: every voice of the lane lets go
    L.perfFree = false;
}

void Sequencer::RenderFree(float* out, int numFrames, int sampleRate) {
    auto fireDue = [&](double stepLen) {
        for (size_t i = 0; i < pendingRatchets_.size(); ) {
            const RatchetEvent ev = pendingRatchets_[i];
            if (static_cast<double>(ev.fraction) * stepLen <= freeSamples_ + 0.5) {
                pendingRatchets_.erase(pendingRatchets_.begin() + static_cast<long>(i));
                if (!(ev.isChordVoice && ev.chordOn && !Lane(ev.chordLane).perfFree)) FireRatchetEvent(ev);   // never a start after a let-go
            } else {
                ++i;
            }
        }
    };
    int done = 0;
    while (done < numFrames) {
        const double stepLen = std::max(1.0, SamplesPerStep(sampleRate));
        fireDue(stepLen);   // a key pressed between two callbacks: its first hit sounds at the start of this one
        double next = stepLen;
        for (const auto& ev : pendingRatchets_) {
            const double t = static_cast<double>(ev.fraction) * stepLen;
            if (t > freeSamples_ && t < next) next = t;
        }
        const int chunk = std::min(numFrames - done, std::max(1, static_cast<int>(std::ceil(next - freeSamples_))));
        UpdateAutomation(sampleRate);
        engine_->Render(out + static_cast<size_t>(done) * 2, chunk, SamplesPerSixteenth(sampleRate));
        done += chunk;
        freeSamples_ += chunk;
        fireDue(stepLen);
        if (freeSamples_ >= stepLen - 0.5) {
            freeSamples_ = std::max(0.0, freeSamples_ - stepLen);
            for (int l = 0; l < kNumChordTracks; ++l) {
                ChordLane& L = Lane(l);
                if (!L.perfFree) continue;
                PerfEmit(l);
                if (!L.perfOn) L.perfFree = false;
            }
        }
    }
}

// One chord starts: the plain way (one stack, held for lenSteps, ratchets, ties), or performed through the scene's PLAY layer.
void Sequencer::StartChord(const Pattern& p, int lane, std::array<int8_t, 6> cNotes, int cCount, int lenSteps, float velocity, double off, int ratchet, bool slideFirst) {
    ChordLane& L = Lane(lane);
    ratchet = std::clamp(ratchet, 1, 4);
    auto hitPos = [&](int k) { return off + static_cast<double>(k) * (1.0 - off) / static_cast<double>(ratchet); };
    const ChordPlay& cpl = ChordPlayOf(p, lane);
    if (!cpl.IsDefault() && ChordPlayIsHeldStack(cpl)) {
        // C2 (review of PR 46): STACK at gate 100 % with OCTAVES / SMOOTH VOICES is still one held chord: it goes the plain way with
        // the voiced notes, so a pad that spans the loop or a SLIDE chord ties instead of re-attacking, and ratchets still work
        ChordPlay one = cpl; one.octaves = 1;
        int8_t base[kMaxChordVoices], voiced[kMaxChordVoices];
        const int baseN = ChordPerfVoice(cNotes.data(), cCount, one, L.perfPrev.data(), L.perfPrevCount, base);
        ChordPlay dbl = cpl; dbl.smooth = false;
        const int vn = ChordPerfVoice(base, baseN, dbl, nullptr, 0, voiced);
        L.perfPrevCount = baseN;
        for (int k = 0; k < baseN; ++k) L.perfPrev[static_cast<size_t>(k)] = base[k];
        for (int k = 0; k < kMaxChordVoices; ++k) cNotes[static_cast<size_t>(k)] = k < vn ? voiced[k] : 60;
        cCount = vn;
    } else if (!cpl.IsDefault()) {
        // C2: the PLAY layer performs the chord over its length (ratchets are not used: RHYTHM is the way to re-strike)
        if (L.noteOffScheduled || L.heldCount > 0 || L.perfOn) PerfStop(lane, off);
        PerfBegin(lane, cpl, p.stepsPerBeat, cNotes.data(), cCount, std::max(1, lenSteps), velocity, off);
        return;
    }
    if (L.perfOn) PerfStop(lane, off);   // back to the plain chord: the performed one lets go first
    L.heldCount = cCount;
    L.noteOffTick = std::max(1, lenSteps);   // steps left until the release
    L.noteOffScheduled = true;
    RatchetEvent ev;
    ev.isDrum = false;
    ev.isChord = true;
    ev.chordLane = static_cast<int8_t>(lane);
    ev.chordNotes = cNotes;
    ev.chordCount = cCount;
    ev.velocity = velocity;
    for (int r = 0; r < ratchet; ++r) {
        // A tied step goes in as slide=true so the engines keep the running envelopes (no re-attack / filter restart).
        ev.slide = r == 0 && slideFirst;
        ScheduleHit(hitPos(r), ev);
    }
}

// RAMP (live decks): the tempo glides to the waiting scene's own over the ticks left until its launch boundary, one step at a time.
void Sequencer::UpdateTempoRamp(int tick) {
    if (!project_) return;
    const int ps = pendingScene_.load();
    const bool want = ps >= 0 && ps < kNumPatterns && playing_.load() && !songModeActive_ && ps != PlayPatternIndex() &&
                      project_->patterns[static_cast<size_t>(ps)].launchTempo == Pattern::kLaunchTempoRamp;
    if (!want) {
        if (rampActive_) { bpmOverride_.store(rampRestore_); rampActive_ = false; rampTarget_ = -1; }   // cancelled (or another scene waits)
        return;
    }
    const int q = LaunchQuantumTicks();
    const int left = (q - tick % q) % q;   // ticks before the boundary (0 = it lands on this tick)
    // A new glide, or the wait changed under it (LAUNCH grid switched, A's loop length changed): glide on from the tempo that plays
    // over the ticks that are left now, so the tempo never jumps.
    if (rampTarget_ != ps || q != rampQuant_ || left > rampLeft_) {
        if (!rampActive_) rampRestore_ = bpmOverride_.load();
        rampActive_ = true; rampTarget_ = ps;
        rampFrom_ = PlayBpm();
        rampTotal_ = std::max(1, left);
    }
    rampQuant_ = q; rampLeft_ = left;
    if (left <= 0) return;   // the launch lands on this tick: ApplyScene gives the scene its own tempo
    bpmOverride_.store(RampBpmAt(left));
}

// The glide's tempo on the tick that is `left` ticks before the boundary (0 or less = the scene has landed: its own tempo).
float Sequencer::RampBpmAt(int left) const {
    const float to = project_->patterns[static_cast<size_t>(std::clamp(rampTarget_, 0, kNumPatterns - 1))].bpm;
    if (left <= 0) return std::max(20.0f, to);
    const double frac = std::clamp(1.0 - static_cast<double>(left) / static_cast<double>(rampTotal_), 0.0, 1.0);
    return std::max(20.0f, static_cast<float>(rampFrom_ + (to - rampFrom_) * frac));
}

// Frames from the start of this tick to `ticks` ticks later. Steady tempo: ticks * the step length; while a RAMP glides, each tick
// at the tempo it will have (the steps get longer or shorter), and after the boundary at the landing scene's own tempo and grid.
// Audio thread, under the pattern lock; no allocation.
double Sequencer::FramesAhead(int tick, int ticks, int sampleRate) const {
    if (!rampActive_ || ticks <= 0) return std::max(0, ticks) * SamplesPerStep(sampleRate);
    const int q = std::max(1, rampQuant_);
    const int left0 = (q - tick % q) % q;
    const int gridNow = ClampGrid(project_->patterns[PlayPatternIndex()].stepsPerBeat);
    const int gridNext = ClampGrid(project_->patterns[static_cast<size_t>(std::clamp(rampTarget_, 0, kNumPatterns - 1))].stepsPerBeat);
    double frames = 0.0;
    for (int k = 0; k < ticks; ++k) {
        const int l = left0 - k;
        frames += 60.0 / RampBpmAt(l) / (l > 0 ? gridNow : gridNext) * sampleRate;
    }
    return frames;
}

void Sequencer::FireTick(int tick) {
    SceneLock lock(patternMutex_, "Sequencer::FireTick");
    ApplyRepeaterRequest(false, tick);
    // Queued chord-scene launch (see LaunchChordScene), per chord lane
    for (int l = 0; l < kNumChordTracks; ++l) {
        const int pc = cl_[static_cast<size_t>(l)].pendingScene.load();
        if (pc >= 0) {
            const int q = LaunchQuantumTicks();
            if (tick % q == 0) {
                cl_[static_cast<size_t>(l)].pendingScene.store(-1);
                ApplyChordScene(pc, true, l);
            }
        }
    }
    UpdateTempoRamp(tick);
    // Queued scene launch (see LaunchScene): applied exactly on the boundary.
    {
        int ps = pendingScene_.load();
        if (ps >= 0) {
            const int q = LaunchQuantumTicks();
            if (tick % q == 0) {
                pendingScene_.store(-1);
                // bar line / loop end: the new scene starts from its step 1 (a 4-bar scene after a 1-bar one plays its bar 1, not bar 2-4)
                const bool rebase = launchQuant_.load() >= kLaunchBar && ps != PlayPatternIndex();
                if (rebase) { RebaseTicks(); tick = 0; }
                loopRestarted_ = false;
                ApplyScene(ps);
                sceneBaseTick_ = tick;   // step conditions count this scene's passes from here
                // the new scene's sampler LOOP starts with its step 1 too (as on Play), unless its new sound has just started it
                if (rebase && !loopRestarted_ && engine_->SamplerCurrentPatch().mode == 2) engine_->SamplerLoopRestart();
            }
        }
    }
    // v44.54: the NEXT BAR queue of the LIVE switches: applied exactly on the bar line, after a scene launch that lands on the same line
    // (the app drops switches that were meant for another scene).
    if (barHookArmed_.load() && (tick % std::max(1, StepsPerBar())) == 0) {
        barHookArmed_.store(false);
        if (barHook_) barHook_();
    }
    Pattern& p = PlayPattern();

    // Any ratchet retriggers left over from the previous step should
    // already have all fired (RenderAndAdvance fires them strictly before
    // advancing the tick) -- clear defensively and rebuild fresh for the
    // step that's starting now.
    pendingRatchets_.clear();
    {   // (after the clear above) sidechain pumps whose source is a steady beat (Every 1/4, 1/8, 1/16): the off-beats follow the scene's swing, like the hats
        const int spb = StepsPerBeat();
        const unsigned mask = engine_->PumpBeatMask(tick, spb);
        if (mask) {
            const float sw = std::clamp(PlayPattern().swing, 0.0f, 0.75f);
            const double off = spb == 4 ? ((tick & 1) ? sw * 0.5 : 0.0) : (spb == 8 ? (((tick >> 1) & 1) ? static_cast<double>(sw) : 0.0) : 0.0);
            for (int p = 0; p < kNumPumps; ++p) {
                if (!(mask & (1u << p))) continue;
                if (off <= 0.0) { engine_->PumpFire(p); continue; }
                RatchetEvent ev; ev.isDrum = false; ev.pumpIndex = static_cast<int8_t>(p);
                ScheduleHit(off, ev);
            }
        }
    }
    bool perfDue[kNumChordTracks];   // C2: the chord being performed goes on in this tick unless a new chord starts (see the chord branch)
    for (int l = 0; l < kNumChordTracks; ++l) perfDue[l] = cl_[static_cast<size_t>(l)].perfOn;

    // TIE detection: a step that (a) has SLIDE set, or (b) is as long as its
    // whole track loop (the "endless pad" case: one chord/note spanning the
    // loop) and lands exactly when the previous note is due to be released
    // must NOT release+retrigger -- that is what made loop restarts audible
    // (release stage + new attack + filter-envelope restart). For such a
    // step the pending note-off is skipped and the note-on goes in as a
    // legato "slide" (engines keep their envelopes running when the gate is
    // still open, see SubtractiveSynth::NoteOn).
    bool synthTie[kNumSynthTracks] = {};
    bool chordTie[kNumChordTracks] = {};
    for (int i = kNumDrumTracks; i < kNumTracks; ++i) {
        const Track& tt = StepTrack(p, i);
        if (tt.type == TrackType::Sampler) continue;   // v44.50: a one-shot has no gate to tie
        if (TrackOnOwnGrid(tt, p)) {   // format 23: the step of its own grid that starts in this tick
            if (tt.type == TrackType::Synth && tt.slotIndex >= 0 && tt.slotIndex < kNumSynthTracks && OwnGridTies(tt, p, tick)) synthTie[tt.slotIndex] = true;
            continue;
        }
        int tlen = std::max(1, tt.useOwnLength ? tt.length : p.masterLength);
        const Step& st = tt.steps[tt.type == TrackType::Chord ? ChordStepIndex(tick, tlen, tt.slotIndex) : tick % tlen];
        if (!st.active || st.probability < 100) continue;
        if (StepHasCond(st) && (StepCondUsesFill(st) || !StepCondPasses(st, StepPass(tt, tick, tlen), false))) continue;   // a step that sits this pass out ties nothing
        bool full = static_cast<int>(st.lengthSteps) >= tlen;
        if (!(st.slide || full)) continue;
        if (tt.type == TrackType::Chord) {
            const int lane = tt.slotIndex == 1 ? 1 : 0;
            const ChordLane& L = cl_[static_cast<size_t>(lane)];
            const ChordPlay& cpl = ChordPlayOf(p, lane);
            int cc = st.chordSize;
            if (L.liveSlot >= 0 && L.liveCount > 0) cc = L.liveCount;
            if (!cpl.IsDefault()) cc = ChordPlayIsHeldStack(cpl) ? std::min(kMaxChordVoices, cc * std::clamp<int>(cpl.octaves, 1, 3)) : 0;   // C2: performed chords never tie
            if (cc > 0 && cc == L.heldCount && st.ratchet <= 1) chordTie[lane] = true;
        } else if (tt.type != TrackType::Drum && st.ratchet <= 1) {
            if (tt.slotIndex >= 0 && tt.slotIndex < kNumSynthTracks) synthTie[tt.slotIndex] = true;
        }
    }

    // Note-offs count down in steps (not compared against the absolute tick), so a
    // tick reset - chain step, scene change, restart - can never leave a note
    // whose off time "was in the past" hanging forever.
    for (int s = 0; s < kNumSynthTracks; ++s)
        if (synthNoteOffScheduled_[s] && synthNoteOffTick_[s] > 0) --synthNoteOffTick_[s];
    for (ChordLane& L : cl_) if (L.noteOffScheduled && L.noteOffTick > 0) --L.noteOffTick;

    // Fire any scheduled synth note-offs first so a note-on landing on the
    // same tick (from a new step) takes over cleanly.
    for (int s = 0; s < kNumSynthTracks; ++s) {
        if (synthNoteOffScheduled_[s] && synthNoteOffTick_[s] <= 0) {
            if (synthTie[s]) continue;     // tied: keep gate open, step below re-schedules the off
            engine_->SynthNoteOff(s);
            synthNoteOffScheduled_[s] = false;
        }
    }
    for (int l = 0; l < kNumChordTracks; ++l) {
        ChordLane& L = cl_[static_cast<size_t>(l)];
        if (L.noteOffScheduled && L.noteOffTick <= 0 && !chordTie[l]) {
            engine_->ChordNoteOff(l);
            L.noteOffScheduled = false;
            L.heldCount = 0;
        }
    }

    // v44.5 transitions of the chain: the NEXT chain step may carry a riser / impact / downlifter that lands on its first beat.
    // It is armed once, when no more than `riserBars` bars of the playing step are left, through the same back-timed riser as the live RISER pad.
    if (songModeActive_ && project_ && project_->songChainLength > 0 && !pendingRiserArmed_.load()) {
        const int n = project_->songChainLength;
        const int pos = std::max(0, songChainPos_) % n;
        const ChainStep& nx = project_->songChain[static_cast<size_t>((pos + 1) % n)];
        if (nx.riser >= 0 && riserArmedFor_ != pos) {
            const int loopLen = std::max(1, LoopSteps());
            const int ticksLeft = (std::max(1, songChainRepeatsLeft_) - 1) * loopLen + (loopLen - tick % loopLen);
            const int bar = std::max(1, StepsPerBar());
            if (ticksLeft <= std::max(1, static_cast<int>(nx.riserBars)) * bar) {
                const int ahead = std::clamp((ticksLeft + bar - 1) / bar, 1, std::max(1, static_cast<int>(nx.riserBars)));
                SetPendingRiser(nx.riser, ahead, LevelDbToGain(nx.levels.transitionDb));
                riserArmedFor_ = pos;
            }
        }
    }

    // Riser bar-sync -- see Sequencer.h's SetPendingRiser. Simple one-shot
    // promotion: fire straight into RiserPlayer the moment we land on a bar
    // boundary, no ongoing "active" window to track here the way the live
    // break below needs (RiserPlayer itself owns however long the one-shot
    // plays for, release tail included).
    if (pendingRiserArmed_.load()) {
        const int idx = pendingRiserIndex_.load();
        const float tgain = pendingRiserGain_.load();
        const int sr = engine_->SampleRate();
        const double spt = SamplesPerStep(sr);
        RiserPlayer& rp = engine_->Risers();
        // An own transition (a file of the project) with a tempo in its name plays in the project tempo (file tempo -> project tempo,
        // folded into half an octave); without one, and the built-in sounds, at native speed. Worked out once per arming (no allocation).
        int left = riserTicksLeft_.load();
        if (left < 0) {
            riserTempoRate_ = 1.0;
            if (idx >= RiserPlayer::kFirstUser && rp.HitFrame(idx) > 0.0) {
                const double beatSec = spt * std::max(1, StepsPerBar()) / 4.0 / std::max(1, sr);
                riserTempoRate_ = TempoFitRate(rp.HitFrame(idx) / std::max(1, sr), beatSec, rp.NameBpm(idx), {1, 2, 4, 8, 16, 32}, 0.0);
            }
        }
        const double tempoRate = riserTempoRate_;
        const double hit = rp.HitFrame(idx) / tempoRate;   // frames of output until the peak
        if (left < 0) {
            const int bar = StepsPerBar();
            left = bar - (tick % bar);                                // ticks to the next bar line (1..bar)
            const double minLead = 0.5 * sr;
            while (left * spt < minLead) left += bar;                  // never a drop that is already on top of us
            left += bar * (std::max(1, pendingRiserBars_.load()) - 1);
        }
        const double timeLeft = FramesAhead(tick, left, sr);           // frames from this tick to the drop (follows a RAMP glide)
        const double delay = timeLeft - hit;
        if (hit <= 0.0 || delay < spt) {
            pendingRiserArmed_.store(false);
            riserTicksLeft_.store(-1);
            if (delay >= 0.0) {
                rp.TriggerAligned(idx, delay, 0.0, tempoRate, tgain);       // wait, then play (native speed, or in tempo for an own one)
            } else if (tempoRate != 1.0) {
                rp.TriggerAligned(idx, 0.0, (hit - timeLeft) * tempoRate, tempoRate, tgain);   // in tempo: enter part-way through, never off tempo
            } else {
                const double ratio = hit / std::max(1.0, timeLeft);
                if (ratio <= 1.2) rp.TriggerAligned(idx, 0.0, 0.0, ratio, tgain);      // slightly faster
                else rp.TriggerAligned(idx, 0.0, hit - timeLeft, 1.0, tgain);         // enter part-way through
            }
        } else {
            riserTicksLeft_.store(left - 1);                          // value for the next tick
        }
    }

    // Live break: launch-quantized (Ableton Session View style), one-shot.
    // See Sequencer.h. SetLiveBreak() only ARMS it (liveBreakPending_) --
    // it does NOT cut into whatever bar is currently playing. Here, a
    // pending break is promoted to active only once we land exactly on a
    // bar boundary (tick % 16 == 0), which becomes the start of a fixed
    // one-bar (16-tick) window; every DRUM track's trigger for ticks
    // inside that window comes from the break template instead of its
    // real pattern steps. Once 16 ticks have elapsed, the break clears
    // itself automatically and every subsequent tick falls straight
    // through to the real pattern again, with no further action needed
    // from whatever triggered it. Synth tracks always fall through to the
    // normal path below, so bass/leads keep playing uninterrupted under a
    // drum fill, exactly like a "FILL" button on a real groovebox.
    if (liveBreakPending_.load() && !liveBreakActive_.load() && (tick % StepsPerBar()) == 0) {
        liveBreakPending_.store(false);
        liveBreakActive_.store(true);
        liveBreakStartTick_ = tick;
    }
    bool useBreak = false;
    int breakPos = 0; // 0..15, the break's OWN step index, always bar-
                       // aligned since it only ever starts on tick % 16
                       // == 0 -- a break always plays its full authored
                       // arrangement from its own first step.
    const DrumBreak* brk = nullptr;
    float breakLevel = 1.0f;
    if (liveBreakActive_.load()) {
        int p16 = tick - liveBreakStartTick_;
        if (p16 >= 0 && p16 < StepsPerBar()) {
            useBreak = true;
            breakPos = p16;
            const auto& allBreaks = AllDrumBreaks();
            int bi = std::clamp(liveBreakIndex_.load(), 0, static_cast<int>(allBreaks.size()) - 1);
            brk = &allBreaks[bi];
            breakLevel = BreakTrimLinear(bi);
        } else {
            liveBreakActive_.store(false); // one bar played -- auto-revert
        }
    }

    // v44.5 fill: a window over the last beats of a pass (rule of the scene / the chain step). It never touches the steps of the scene.
    // A live break wins over it. A Break fill plays the end of a library break through the same path as the live break.
    // Live SAMPLE fill: promoted on a bar line like the live break; while it lasts it IS the fill window (it wins over the scene's).
    if (liveSmpPending_.load() && (tick % StepsPerBar()) == 0) {
        liveSmpPending_.store(false);
        liveSmpActive_.store(true);
        liveSmpPos_ = 0;
        liveSmpSteps_ = LiveFillSteps(liveSmpLen_, StepsPerBar());
    }
    bool liveFill = false;
    FillState liveFs;
    if (!useBreak && liveSmpActive_.load()) {
        const int p16 = liveSmpPos_++;   // steps played, not tick - start: the tick restarts at a brick boundary in song mode (review of #68)
        if (p16 >= 0 && p16 < liveSmpSteps_) { liveFill = true; liveFs.active = true; liveFs.pos = p16; liveFs.total = liveSmpSteps_; }
        else liveSmpActive_.store(false);   // played to its end
    } else if (useBreak) liveSmpActive_.store(false);
    FillState fs;
    if (!useBreak) {
        FillRule rule;
        if (liveFill) { fs = liveFs; rule = liveSmpRule_; }
        else fs = FillAt(tick, &rule);
        // a new window starts: settle the kind and the break once. A window that follows the previous one without a gap (a fill as
        // long as the pass, or the next brick's fill right after this one) is new too: its position starts again (review of C4b).
        // So is a switch between the live fill and the scene's (one may begin on the very tick the other ends).
        if (fs.active && (!fillWas_ || fs.pos <= fillPosPrev_ || liveFill != fillLiveWas_)) {
            FillKind k = rule.kind;
            if (k == FillKind::Random) k = static_cast<FillKind>(std::uniform_int_distribution<int>(0, 3)(rng_));
            fillKindCur_.store(static_cast<int>(k));
            const int nb = static_cast<int>(AllDrumBreaks().size());
            fillBreakCur_ = rule.breakIndex > 0 ? std::clamp(static_cast<int>(rule.breakIndex) - 1, 0, std::max(0, nb - 1)) : std::uniform_int_distribution<int>(0, std::max(0, nb - 1))(rng_);
            if (k == FillKind::Sample) {
                float g = 1.0f;
                if (const ChainStep* fcs = PlayingChainStep()) g = LevelDbToGain(fcs->levels.fillDb);
                StartFillSample(rule, fs, g);
            }
        } else if (!fs.active && fillWas_ && static_cast<FillKind>(fillKindCur_.load()) == FillKind::Sample) {
            engine_->FillSampleStop();                    // the window was left early (another scene / step): no tail into the next part
        }
        fillWas_ = fs.active;
        fillPosPrev_ = fs.active ? fs.pos : -1;
        fillLiveWas_ = fs.active && liveFill;
    } else {
        if (fillWas_ && static_cast<FillKind>(fillKindCur_.load()) == FillKind::Sample) engine_->FillSampleStop();   // a live break wins over the fill
        fillWas_ = false; fillPosPrev_ = -1; fillLiveWas_ = false;
    }
    fillActiveUi_.store(fs.active && !liveFill);   // the fill lane of the scene / brick lights only for its own fill
    stepFillUi_.store(fs.active);   // the grid dims FILL / NOT FILL steps by exactly what FireTick checks below
    const FillKind fillKind = static_cast<FillKind>(fillKindCur_.load());
    float fillGain = 1.0f;   // v44.13: the level of the drum hits of the chain step's fill
    if (fs.active) if (const ChainStep* fcs = PlayingChainStep()) fillGain = LevelDbToGain(fcs->levels.fillDb);
    if (fs.active && fillKind == FillKind::Break) {
        const auto& allBreaks = AllDrumBreaks();
        if (!allBreaks.empty()) {
            const int bi = std::clamp(fillBreakCur_, 0, static_cast<int>(allBreaks.size()) - 1);
            const int bs = std::max(1, StepsPerBar());
            useBreak = true; brk = &allBreaks[bi]; breakLevel = BreakTrimLinear(bi) * fillGain;
            breakPos = fs.total <= bs ? bs - fs.total + fs.pos : fs.pos % bs;   // the LAST beats of the break bar
        }
    }

    // C2: a chord clicked in CHORD LAB while the loop plays starts on the next beat (LAUNCH NOW: the next step) through the same performer,
    // and holds until the next chord of the loop: it stands in for the rest of the block it lands in.
    bool liveNow[kNumChordTracks] = {};
    for (int l = 0; l < kNumChordTracks; ++l) {
        ChordLane& L = cl_[static_cast<size_t>(l)];
        if (!L.liveQ.load()) continue;
        const int q = launchQuant_.load() == 0 ? 1 : std::max(1, StepsPerBeat());
        if (tick % q == 0) {
            L.liveQ.store(false);
            liveNow[l] = true;
            const Track& ct = StepTrack(p, ChordTrackOfLane(l));
            const int len = std::max(1, ct.useOwnLength ? ct.length : p.masterLength);
            const int idx = ChordStepIndex(tick, len, l);
            int span = len;
            for (int d = 1; d < len; ++d) {
                const Step& st = ct.steps[static_cast<size_t>((idx + d) % len)];
                if (st.active && st.chordSize > 0) { span = d; break; }
            }
            perfDue[l] = false;
            StartChord(p, l, L.liveQNotes, L.liveQCount, span, L.liveQVel, 0.0, 1, false);
            L.liveStart.store(idx); L.liveLen.store(span); L.liveRecLen.store(std::max(1, std::min(span, len - idx)));   // REC never writes past the loop end
            L.liveSerial.fetch_add(1);
        }
    }

    for (int i = 0; i < kNumTracks; ++i) {
        Track& t = const_cast<Track&>(StepTrack(p, i));

        if (fs.active && !useBreak && i < kNumDrumTracks) {
            if (fillKind == FillKind::DropOut) continue;                       // the drums fall silent for the window
            if (fillKind == FillKind::Sample && fillDrumsMute_) continue;      // C4b: the sample plays alone (DRUMS MUTE)
            const bool hatRoll = fillKind == FillKind::HatRoll && t.slotIndex == static_cast<int>(DrumSlot::ClosedHat);
            const bool snareRoll = fillKind == FillKind::SnareBuild && t.slotIndex == static_cast<int>(DrumSlot::Snare);
            if (hatRoll || snareRoll) {
                // a roll that speeds up: 1, 2, 3, 4 hits per step towards the end, getting louder
                const float f = (static_cast<float>(fs.pos) + 0.5f) / static_cast<float>(std::max(1, fs.total));
                const int ratchet = std::clamp(1 + static_cast<int>(f * 3.99f), 1, 4);
                DrumVoiceParams params;
                params.tune = t.drumTune; params.edit = t.edit; params.decay = t.drumDecay; ApplyDrumMods(params, t.slotIndex); params.level = 1.0f;
                params.keyRoot = project_ ? project_->randomizerKeyRoot : -1;
                RatchetEvent ev;
                ev.isDrum = true;
                ev.drumSlot = static_cast<DrumSlot>(t.slotIndex);
                ev.drumVariant = static_cast<uint8_t>(TrackSampleVariant(t));
                ev.drumParams = params;
                ev.velocity = ((snareRoll ? 0.40f : 0.45f) + (snareRoll ? 0.60f : 0.50f) * f) * fillGain;
                for (int r = 0; r < ratchet; ++r) ScheduleHit(static_cast<double>(r) / ratchet, ev);
                continue;
            }
        }

        if (useBreak && i < kNumDrumTracks) {
            int pos = breakPos;
            bool hit = false, accent = false;
            // the break is written in 16ths; on another grid its steps land on the nearest step of that grid
            const int barSteps = StepsPerBar();
            auto tickOf = [&](int s) { return (s * barSteps + 8) / 16; };
            for (int s : brk->hitSteps[i]) if (tickOf(s) == pos) { hit = true; break; }
            if (hit) for (int s : brk->accentSteps[i]) if (tickOf(s) == pos) { accent = true; break; }
            if (!hit) continue;
            DrumVoiceParams params;
            params.tune = t.drumTune; params.edit = t.edit;
            params.decay = t.drumDecay; ApplyDrumMods(params, t.slotIndex);
            params.level = breakLevel;
            params.keyRoot = project_ ? project_->randomizerKeyRoot : -1;
            engine_->TriggerDrum(static_cast<DrumSlot>(t.slotIndex), accent ? 1.0f : 0.8f, TrackSampleVariant(t), params);   // the track's own sample, not always the first
            continue; // break hits don't carry per-step ratchet data
        }

        if (TrackOnOwnGrid(t, p)) {   // format 23: its steps are placed in time on its own grid
            const bool tied = t.type == TrackType::Synth && t.slotIndex >= 0 && t.slotIndex < kNumSynthTracks && synthTie[t.slotIndex];
            FireOwnGrid(i, t, p, tick, fs.active, tied);
            continue;
        }

        int len = t.useOwnLength ? t.length : p.masterLength;
        len = std::max(1, len);
        int idx = t.type == TrackType::Chord ? ChordStepIndex(tick, len, t.slotIndex) : tick % len;
        Step& step = t.steps[idx];

        // A drum hit that sits ahead of its own tick (negative nudge) was already handled by the lookahead at the end
        // of the previous FireTick: its probability roll is stored, the early hits have sounded.
        Prefire& pf = prefire_[i];
        const bool pre = t.type == TrackType::Drum && pf.tick == tick && pf.pattern == PlayPatternIndex();
        const bool preRolled = pre && pf.play;
        if (pre) pf = Prefire{};
        if (pre && !preRolled) continue;
        if (!pre) {
            if (!step.active) continue;
            if (StepHasCond(step) && !StepCondPasses(step, StepPass(t, tick, len), fs.active)) continue;   // the step's condition: not on this pass
            if (step.probability < 100) {
                std::uniform_int_distribution<int> roll(1, 100);
                if (roll(rng_) > static_cast<int>(step.probability)) continue; // silently skipped this pass
            }
        }

        // ghost = quiet in-between hit; accent wins if both are somehow set
        float velocity = StepPlayVelocity(t, p, tick, step);
        int ratchet = std::clamp(static_cast<int>(step.ratchet), 1, 4);
        const double off = HitOffset(t, p, tick, step);   // where inside this tick the main hit sounds (steps)
        // hit k of a ratchet (k = 0 is the main hit) sounds at off + k*(1-off)/ratchet: the roll still ends on the next step
        auto hitPos = [&](int k) { return off + static_cast<double>(k) * (1.0 - off) / static_cast<double>(ratchet); };

        if (t.type == TrackType::Drum) {
            DrumVoiceParams params;
            params.tune = t.drumTune; params.edit = t.edit;
            params.decay = t.drumDecay; ApplyDrumMods(params, t.slotIndex);
            params.level = 1.0f; // track-level volume is applied later by the mixer
            params.keyRoot = project_ ? project_->randomizerKeyRoot : -1;
            RatchetEvent ev;
            ev.isDrum = true;
            ev.drumSlot = static_cast<DrumSlot>(t.slotIndex);
            ev.drumVariant = static_cast<uint8_t>(StepVariant(t, step));
            ev.drumParams = params;
            ev.velocity = velocity;
            for (int r = 0; r < ratchet; ++r) {
                const double x = hitPos(r);
                if (pre && x < 0.0) continue;   // the lookahead sounded this one already
                ScheduleHit(x, ev);
            }
        } else if (t.type == TrackType::Chord) {
            // chordSize==0 means "nothing to play" even though `active` is
            // true (see Step::chordSize's comment in Types.h) -- an empty
            // chord step stays silent rather than firing a phantom NoteOn.
            const int lane = t.slotIndex == 1 ? 1 : 0;
            const ChordLane& L = cl_[static_cast<size_t>(lane)];
            std::array<int8_t, 6> cNotes = step.chordNotes;
            int cCount = step.chordSize;
            if (L.liveSlot >= 0 && L.liveCount > 0) { cNotes = L.liveNotes; cCount = L.liveCount; }
            if (cCount == 0 || liveNow[lane]) continue;   // C2: a chord played live from CHORD LAB took this tick
            perfDue[lane] = false;   // a new chord: the one being performed stops here
            StartChord(p, lane, cNotes, cCount, std::max(1, static_cast<int>(step.lengthSteps)), velocity, off, ratchet, step.slide || chordTie[lane]);
        } else if (t.type == TrackType::Sampler) {
            // v44.50: ONE-SHOT: the note picks the pitch; a ratchet re-strikes it. Format 16: the step's length is the gate of the sampler's
            // ENV (SUSTAIN while it lasts, then RELEASE), counted from each hit to the end of the step's length; RELEASE END ignores it.
            RatchetEvent ev;
            ev.isDrum = false;
            ev.isSampler = true;
            ev.synthNote = step.note;
            ev.velocity = velocity;
            const double sps = SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate);
            const double lenSteps = std::max(1, static_cast<int>(step.lengthSteps));
            for (int r = 0; r < ratchet; ++r) { ev.gateFrames = std::max(1.0, (lenSteps - hitPos(r)) * sps); ScheduleHit(hitPos(r), ev); }
        } else {
            int synthIdx = t.slotIndex;
            const bool tied = step.slide || (synthIdx >= 0 && synthIdx < kNumSynthTracks && synthTie[synthIdx]);
            int lenSteps = std::max(1, static_cast<int>(step.lengthSteps));
            synthNoteOffTick_[synthIdx] = lenSteps;   // steps left until the release
            synthNoteOffScheduled_[synthIdx] = true;
            RatchetEvent ev;
            ev.isDrum = false;
            ev.synthIndex = synthIdx;
            ev.synthNote = step.note;
            ev.velocity = velocity;
            for (int r = 0; r < ratchet; ++r) {
                ev.slide = r == 0 && tied;
                ScheduleHit(hitPos(r), ev);
            }
        }
    }

    for (int l = 0; l < kNumChordTracks; ++l) if (perfDue[l]) PerfEmit(l);
    LookaheadEarlyHits(tick);
}

// ---- Own grid of a track (format 23) ----------------------------------------------------------------------------------------
// Step k of the track (counted from the start of the frame) begins at k * spbS / spbT scene steps; a hit at a fraction h of that step
// sounds at (k + h) * spbS / spbT. A SCENE-length track counts its frame from the start of every pass of the scene (it restarts with
// the scene even when the scene is not a whole number of its steps); a track with its own length counts from the scene's start, like
// a polymeter track on the scene grid.
Sequencer::OwnFrame Sequencer::OwnGridFrame(const Track& t, const Pattern& p, int tick) const {
    OwnFrame f;
    f.spbS = ClampGrid(p.stepsPerBeat);
    f.spbT = TrackGrid(t, p);
    f.lenT = TrackLoopSteps(t, p);
    f.lenS = std::max(1, p.masterLength);
    f.sceneLen = !t.useOwnLength;
    tick = std::max(0, tick);
    if (f.sceneLen) { f.lt = tick % f.lenS; f.base = tick - f.lt; }
    else { f.lt = tick; f.base = 0; }
    return f;
}

int Sequencer::OwnGridPass(const Track& t, const OwnFrame& f, int k) const {
    if (f.sceneLen) return StepPass(t, f.base + std::min(f.lt, f.lenS - 1), f.lenS);   // the pass of the scene loop
    const int len = std::max(1, f.lenT);
    k = std::max(0, k);
    if (const ChainStep* cs = PlayingChainStep()) {
        const Pattern& p = project_->patterns[PlayPatternIndex()];
        const int loopT = GridStepsIn(std::max(1, ChainStepLoopSteps(p, *cs)), f.spbS, f.spbT);
        return songBrickPass_ * ((loopT + len - 1) / len) + k / len;
    }
    const int kBase = (std::max(0, sceneBaseTick_) * f.spbT + f.spbS - 1) / f.spbS;
    return std::max(0, k / len - kBase / len);
}

// Probability and condition of own-grid step k, decided once (at its first hit that is due) and remembered for 4 ticks.
bool Sequencer::OwnGridDecide(int ti, const Track& t, const OwnFrame& f, int k, const Step& st, int tick, bool fillActive) {
    OwnRoll& r = ownRoll_[static_cast<size_t>(ti)][static_cast<size_t>(k & 3)];
    const int pat = PlayPatternIndex();
    if (r.pattern == pat && r.base == f.base && r.k == k && tick >= r.tick && tick - r.tick <= 4) return r.play;
    bool play = true;
    if (StepHasCond(st) && !StepCondPasses(st, OwnGridPass(t, f, k), fillActive)) play = false;
    if (play && st.probability < 100) {
        std::uniform_int_distribution<int> roll(1, 100);
        play = roll(rng_) <= static_cast<int>(st.probability);
    }
    r = OwnRoll{pat, f.base, k, tick, play};
    return play;
}

bool Sequencer::OwnGridTies(const Track& t, const Pattern& p, int tick) const {
    const OwnFrame f = OwnGridFrame(t, p, tick);
    // only the FIRST step that starts in this tick meets the pending note-off (review of #95: a tie must not make its neighbours glide)
    const int k = (f.lt * f.spbT + f.spbS - 1) / f.spbS;
    if (k * f.spbS >= (f.lt + 1) * f.spbT) return false;   // no step starts in this tick
    if (f.sceneLen && (k * f.spbS >= f.lenS * f.spbT || k >= f.lenT)) return false;
    const Step& st = t.steps[static_cast<size_t>(k % std::max(1, f.lenT))];
    if (!st.active || st.probability < 100 || st.ratchet > 1) return false;
    if (StepHasCond(st) && (StepCondUsesFill(st) || !StepCondPasses(st, OwnGridPass(t, f, k), false))) return false;
    return st.slide || static_cast<int>(st.lengthSteps) >= f.lenT;
}

bool Sequencer::OwnEarlyCertain(int tick) const {
    if (!project_) return false;
    if (pendingScene_.load() >= 0 || liveBreakPending_.load() || liveBreakActive_.load() || liveSmpPending_.load() || liveSmpActive_.load()) return false;
    const int nt = tick + 1;
    if (songModeActive_ && project_->songChainLength > 0 && (nt % std::max(1, LoopSteps())) == 0) return false;
    if (FillAt(nt).active || FillAt(tick).active) return false;
    return true;
}

void Sequencer::FireOwnGrid(int ti, const Track& t, const Pattern& p, int tick, bool fillActive, bool tied) {
    const OwnFrame f = OwnGridFrame(t, p, tick);
    const double toScene = static_cast<double>(f.spbS) / f.spbT;   // one track step in scene steps
    const int kLo = std::max(0, FloorDiv(f.lt * f.spbT, f.spbS) - 2);   // a hit sounds at most one step after its start (and half a step before)
    const int kHi = FloorDiv((f.lt + 1) * f.spbT, f.spbS) + 1;
    const double sps = SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate);
    const int kTie = (f.lt * f.spbT + f.spbS - 1) / f.spbS;            // the first step that starts in this tick (OwnGridTies)
    bool earlyChecked = false, earlyOk = false;
    for (int k = kLo; k <= kHi; ++k) {
        if (f.sceneLen && k * f.spbS >= f.lenS * f.spbT) break;   // past the end of the scene: it restarts first
        if (f.sceneLen && k >= f.lenT) break;                      // a scene longer than the track can hold: it rests (never replays its start)
        const int idx = k % std::max(1, f.lenT);
        const Step& step = t.steps[static_cast<size_t>(idx)];
        if (!step.active) continue;
        const int ratchet = std::clamp(static_cast<int>(step.ratchet), 1, 4);
        const double off = StepHitOffsetOn(t, p, f.spbT, k, step);   // in track steps
        bool decided = false, play = false;
        const double start = static_cast<double>(k) * toScene;         // where the step begins (scene steps from the frame start)
        const bool startsHere = start >= static_cast<double>(f.lt) && start < static_cast<double>(f.lt + 1);
        for (int j = 0; j < ratchet; ++j) {
            const double h = off + static_cast<double>(j) * (1.0 - off) / static_cast<double>(ratchet);
            double at = (static_cast<double>(k) + h) * toScene;        // scene steps from the frame start
            if (at < 0.0) at = 0.0;                                    // a pulled-ahead first step of the frame sounds on the line
            const bool early = at < start;                             // a pulled-ahead hit (negative nudge, drums only)
            if (early && start >= static_cast<double>(f.lt + 1)) {
                // it falls before the tick its step begins in: only when the next tick surely plays on here (as LookaheadEarlyHits)
                if (at < static_cast<double>(f.lt) || at >= static_cast<double>(f.lt + 1)) continue;
                if (!earlyChecked) { earlyOk = OwnEarlyCertain(tick); earlyChecked = true; }
                if (!earlyOk) continue;                                // it sounds on the line instead (below, in its own tick)
            } else if (early && startsHere && at < static_cast<double>(f.lt)) {
                // its early place was in an earlier tick: sounded there, or (not certain then) it sounds on the line now
                if (!decided) { play = OwnGridDecide(ti, t, f, k, step, tick, fillActive); decided = true; }
                const OwnRoll& r = ownRoll_[static_cast<size_t>(ti)][static_cast<size_t>(k & 3)];
                if (r.earlyFired) continue;
                at = start;
            } else if (at < static_cast<double>(f.lt) || at >= static_cast<double>(f.lt + 1)) {
                continue;
            }
            if (f.sceneLen && at >= static_cast<double>(f.lenS)) continue;
            if (!decided) { play = OwnGridDecide(ti, t, f, k, step, tick, fillActive); decided = true; }
            if (!play) break;
            if (early && start >= static_cast<double>(f.lt + 1)) ownRoll_[static_cast<size_t>(ti)][static_cast<size_t>(k & 3)].earlyFired = true;
            const double x = at - static_cast<double>(f.lt);           // inside this tick
            const float velocity = StepPlayVelocityOn(t, p, f.spbT, k, step);
            RatchetEvent ev;
            ev.velocity = velocity;
            if (t.type == TrackType::Drum) {
                DrumVoiceParams params;
                params.tune = t.drumTune; params.edit = t.edit;
                params.decay = t.drumDecay; ApplyDrumMods(params, t.slotIndex);
                params.level = 1.0f;
                params.keyRoot = project_ ? project_->randomizerKeyRoot : -1;
                ev.isDrum = true;
                ev.drumSlot = static_cast<DrumSlot>(t.slotIndex);
                ev.drumVariant = static_cast<uint8_t>(StepVariant(t, step));
                ev.drumParams = params;
            } else if (t.type == TrackType::Sampler) {
                ev.isDrum = false;
                ev.isSampler = true;
                ev.synthNote = step.note;
                const double lenSteps = std::max(1, static_cast<int>(step.lengthSteps));
                ev.gateFrames = std::max(1.0, (lenSteps - h) * toScene * sps);
            } else if (t.type == TrackType::Synth) {
                const int s = t.slotIndex;
                if (s < 0 || s >= kNumSynthTracks) break;
                ev.isDrum = false;
                ev.synthIndex = s;
                ev.synthNote = step.note;
                if (j == 0) {
                    // the release, counted in scene ticks from this one (rounded to the nearest tick; never before the hit)
                    const double end = (static_cast<double>(k) + std::max(1, static_cast<int>(step.lengthSteps))) * toScene - static_cast<double>(f.lt);
                    synthNoteOffTick_[s] = std::max(1, static_cast<int>(std::lround(end)));
                    synthNoteOffScheduled_[s] = true;
                    ev.slide = step.slide || (tied && k == kTie);   // the tie belongs to the first step of the tick only
                }
            } else {
                break;   // the chord track never has an own grid (TrackGrid)
            }
            ScheduleHit(x, ev);
        }
    }
}

// Drum hits with a negative nudge sound BEFORE their tick. At the end of FireTick(T) the steps of tick T+1 are examined and
// every such hit (the main hit and the ratchets that fall before the grid line) is scheduled inside the tick that is
// running now; FireTick(T+1) finds the Prefire mark and skips them. Where the next tick is not certain to be the
// next step of this pattern (song chain wrap, queued scene, live break) nothing is scheduled ahead, and the hit simply
// sounds on the grid line instead of being lost.
void Sequencer::LookaheadEarlyHits(int tick) {
    if (!project_) return;
    if (pendingScene_.load() >= 0 || liveBreakPending_.load() || liveBreakActive_.load()) return;
    Pattern& p = PlayPattern();
    const int nt = tick + 1;
    if (songModeActive_ && project_->songChainLength > 0 && (nt % std::max(1, LoopSteps())) == 0) return;
    if (FillAt(nt).active || FillAt(tick).active) return;   // v44.5: a fill window plays its own drum events
    const int pidx = PlayPatternIndex();
    for (int i = 0; i < kNumDrumTracks; ++i) {
        Track& t = const_cast<Track&>(StepTrack(p, i));
        if (TrackOnOwnGrid(t, p)) continue;   // format 23: FireOwnGrid places its early hits itself
        const int len = std::max(1, t.useOwnLength ? t.length : p.masterLength);
        const Step& step = t.steps[nt % len];
        if (!step.active) continue;
        if (StepCondUsesFill(step)) continue;   // FILL / NOT FILL: whether a fill sounds on the next tick is not certain yet, so it sounds on the grid line
        const double off = HitOffset(t, p, nt, step);
        if (off >= 0.0) continue;
        bool play = true;
        if (StepHasCond(step) && !StepCondPasses(step, StepPass(t, nt, len), false)) play = false;
        if (play && step.probability < 100) {
            std::uniform_int_distribution<int> roll(1, 100);
            play = roll(rng_) <= static_cast<int>(step.probability);
        }
        prefire_[i] = Prefire{nt, pidx, play};
        if (!play) continue;
        DrumVoiceParams params;
        params.tune = t.drumTune; params.edit = t.edit;
        params.decay = t.drumDecay; ApplyDrumMods(params, t.slotIndex);
        params.level = 1.0f;
        params.keyRoot = project_->randomizerKeyRoot;
        RatchetEvent ev;
        ev.isDrum = true;
        ev.drumSlot = static_cast<DrumSlot>(t.slotIndex);
        ev.drumVariant = static_cast<uint8_t>(StepVariant(t, step));
        ev.drumParams = params;
        ev.velocity = StepPlayVelocity(t, p, nt, step);
        const int ratchet = std::clamp(static_cast<int>(step.ratchet), 1, 4);
        for (int r = 0; r < ratchet; ++r) {
            const double x = off + static_cast<double>(r) * (1.0 - off) / ratchet;   // in steps from the start of tick nt
            if (x >= 0.0) break;
            ev.fraction = static_cast<float>(1.0 + x);                                // in the running tick
            if (pendingRatchets_.size() < pendingRatchets_.capacity()) pendingRatchets_.push_back(ev);
        }
    }
}

int Sequencer::LoopSteps() const {
    if (!project_) return 1;
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    const ChainStep* cs = PlayingChainStep();
    return cs ? ChainStepLoopSteps(p, *cs) : std::max(1, p.masterLength);
}

// C4b: start the SAMPLE fill voice for the window that begins now (`fs.pos` > 0 when it was entered late). STRETCH fits the whole
// sample to the window (and starts proportionally further in); AS IS plays it at its own speed from where the window would be.
// The length is fixed at the start: a tempo change inside the window (BPM edit, MIDI clock) moves its end off the next beat 1.
void Sequencer::StartFillSample(const FillRule& rule, const FillState& fs, float gain) {
    fillDrumsMute_ = rule.drumsMute;
    if (!engine_ || !rule.sample[0] || fs.total <= 0) { if (engine_) engine_->FillSampleStop(); return; }
    SamplePtr sp;
    double nameBpm = 0.0;
    for (const FillSampleEntry& e : fillSamples_)
        if (e.sample && std::strncmp(e.name, rule.sample, FillRule::kSampleMax) == 0) { sp = e.sample; nameBpm = e.nameBpm; break; }
    if (!sp || sp->frames() < 2) { engine_->FillSampleStop(); return; }
    const int sr = engine_->SampleRate();
    const double sps = SamplesPerStep(sr);
    const double windowFrames = fs.total * sps;
    const double frames = sp->frames();
    const int pos = std::clamp(fs.pos, 0, fs.total - 1);
    const int length = static_cast<int>(std::lround((fs.total - pos) * sps));
    double rate, start;
    if (rule.sampleFit == 0) { rate = frames / std::max(1.0, windowFrames); start = frames * pos / fs.total; }
    else {
        rate = static_cast<double>(sp->sampleRate) / std::max(1, sr);
        if (rule.sampleFit == 2) {   // TEMPO (the LIVE sample fill): the sample is sped up / slowed down to sit in the project tempo
            const double beatSec = sps * std::max(1, StepsPerBar()) / 4.0 / std::max(1, sr);
            rate *= TempoFitRate(frames / std::max(1, sp->sampleRate), beatSec, nameBpm, {0.5, 1, 2, 4, 8, 16}, 2.0);   // a guess re-pitches 2 semitones at most
        }
        start = pos * sps * rate;
    }
    engine_->FillSampleStart(sp, start, rate, gain * 0.8f, length);
}

FillState Sequencer::FillAt(int tick, FillRule* ruleOut) const {
    if (!project_) return FillState{};
    const Pattern& p = project_->patterns[PlayPatternIndex()];
    const ChainStep* cs = PlayingChainStep();
    FillRule rule = p.fill;
    int loopLen = std::max(1, p.masterLength), loopsTotal = 0, loopIndex = 0;
    if (cs) {
        loopLen = ChainStepLoopSteps(p, *cs);
        if (cs->fillMode == FillMode::Off) rule = FillRule{};
        else if (cs->fillMode == FillMode::Own) rule = cs->fill;
        loopsTotal = std::max(1, cs->repeats);
        loopIndex = std::clamp(loopsTotal - std::max(1, songChainRepeatsLeft_), 0, loopsTotal - 1);
    }
    if (ruleOut) *ruleOut = rule;
    return EvalFill(rule, StepsPerBeat(), ((tick % loopLen) + loopLen) % loopLen, loopLen, loopIndex, loopsTotal, tick);
}

void Sequencer::ApplyStepOverlay() {
    unsigned m = 0;
    if (playing_.load()) if (const ChainStep* cs = PlayingChainStep()) m = cs->muteMask & kMuteAllTracks;
    engine_->GetMixer().arrMuteMask.store(m);
}

double Sequencer::ChainStepProgress() const {
    if (!playing_.load()) return -1.0;
    const ChainStep* cs = PlayingChainStep();
    if (!cs) return -1.0;
    const int loopLen = std::max(1, LoopSteps());
    const int reps = std::max(1, cs->repeats);
    const int pass = std::clamp(reps - std::max(1, songChainRepeatsLeft_), 0, reps - 1);
    const double stepLen = std::max(1.0, SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate));
    const double inPass = static_cast<double>(((globalTick_ % loopLen) + loopLen) % loopLen) + std::clamp(samplesIntoStep_ / stepLen, 0.0, 1.0);
    return std::clamp((static_cast<double>(pass) * loopLen + inPass) / (static_cast<double>(reps) * loopLen), 0.0, 1.0);
}

void Sequencer::UpdateAutomation(int sampleRate) {
    (void)sampleRate;
    AutoValues v;
    const double prog = ChainStepProgress();
    if (prog >= 0.0) if (const ChainStep* cs = PlayingChainStep()) v = StepAutoAt(cs->automation, prog);
    Mixer& mx = engine_->GetMixer();
    mx.arrGain.store(v.gain, std::memory_order_relaxed);
    mx.arrHpf.store(v.hpf, std::memory_order_relaxed);
    mx.arrLpf.store(v.lpf, std::memory_order_relaxed);
    const ChainStep* pcs = prog >= 0.0 ? PlayingChainStep() : nullptr;   // v44.13: the level of every instrument
    for (int t = 0; t < kNumTracks; ++t) mx.arrTrackGain[t].v.store(pcs ? TrackLevelAt(pcs->levels, t, prog) : 1.0f, std::memory_order_relaxed);
    // v44.38: parameter rows (an offset per instrument and parameter, -1..1; 0 for everything the brick does not move)
    float off[kNumTracks][kNumAutoParams] = {};
    const StepParams* rows = pcs ? &pcs->params : nullptr;
    double rowProg = prog;
    if (!rows && project_ && playing_.load() && !songModeActive_) {   // v44.39: on LIVE the rows of the scene go round with the scene
        rows = &project_->patterns[static_cast<size_t>(PlayPatternIndex())].params;
        rowProg = std::max(0.0, SceneProgress());
    }
    if (rows) for (int i = 0; i < rows->n; ++i) {
        const ParamRow& r = rows->row[i];
        if (AutoParamValid(r.track, r.param)) off[r.track][r.param] = std::clamp(r.lane.At(rowProg) / 100.0f, -1.0f, 1.0f);
    }
    for (int t = 0; t < kNumTracks; ++t) for (int k = 0; k < kNumAutoParams; ++k) mx.arrParam[t].v[k].store(off[t][k], std::memory_order_relaxed);
}

double Sequencer::SceneProgress() const {
    if (!project_ || !playing_.load() || songModeActive_) return -1.0;
    const int loopLen = std::max(1, LoopSteps());
    const double stepLen = std::max(1.0, SamplesPerStep(engine_ ? engine_->SampleRate() : kSampleRate));
    return std::clamp((static_cast<double>(((globalTick_ % loopLen) + loopLen) % loopLen) + std::clamp(samplesIntoStep_ / stepLen, 0.0, 1.0)) / static_cast<double>(loopLen), 0.0, 1.0);
}

// v44.38: tune and decay of a drum hit follow the parameter rows of the playing brick (0 offset = the track's own values, exactly).
void Sequencer::ApplyDrumMods(DrumVoiceParams& p, int slot) const {
    if (!engine_ || slot < 0 || slot >= kNumTracks) return;
    const Mixer& mx = engine_->GetMixer();
    const float tu = mx.ParamOff(slot, AutoParam::Tune), de = mx.ParamOff(slot, AutoParam::Decay);
    if (tu != 0.0f) p.tune = std::clamp(p.tune + tu * AutoParamScale(3), -24.0f, 24.0f);
    if (de != 0.0f) p.decay = std::clamp(p.decay * std::exp2(de * AutoParamScale(4)), 0.25f, 2.0f);
}

void Sequencer::AdvanceSongChain() {
    // Caller (RenderAndAdvance) holds patternMutex_.
    if (!project_ || project_->songChainLength <= 0) return;
    songChainRepeatsLeft_--;
    if (songChainRepeatsLeft_ > 0) { ++songBrickPass_; return; } // this chain step still has loops left -- stay put
    if (songLoopStep_.load()) {   // v44.10: loop this one brick
        ++songBrickPass_;
        songChainPos_ = std::clamp(songChainPos_, 0, project_->songChainLength - 1);
        songChainRepeatsLeft_ = std::max(1, project_->songChain[static_cast<size_t>(songChainPos_)].repeats);
        riserArmedFor_ = -1;
        return;
    }
    int nextPos = (songChainPos_ + 1) % project_->songChainLength;
    const int loopLo = songLoopLo_.load();
    if (loopLo >= 0) {   // v44.28: LOOP over a range of bricks: after the last one of the range back to the first
        const int n = project_->songChainLength;
        const int lo = std::clamp(loopLo, 0, n - 1), hi = std::clamp(songLoopHi_.load(), lo, n - 1);
        nextPos = (songChainPos_ >= lo && songChainPos_ < hi) ? songChainPos_ + 1 : lo;
    } else if (songRunOnce_.load() && songChainPos_ + 1 >= project_->songChainLength) { songEnded_ = true; return; }   // v44.10: the track is over
    songBrickPass_ = nextPos == songChainPos_ ? songBrickPass_ + 1 : 0;   // a LOOP range of one brick goes on counting
    songChainPos_ = nextPos;
    const ChainStep& step = project_->songChain[songChainPos_];
    songChainRepeatsLeft_ = std::max(1, step.repeats);
    riserArmedFor_ = -1;
    ApplyStepOverlay();
    songPlayPattern_ = std::clamp(step.patternIndex, 0, kNumPatterns - 1);
    if (songFollowsEdit_) project_->currentPattern = songPlayPattern_;
    engine_->GetMixer().SyncFromPattern(project_->patterns[songPlayPattern_]);
    ApplySceneSound(songPlayPattern_);
    // The chain slot can carry a chord scene: the chords move with the arrangement.
    for (int l = 0; l < kNumChordTracks; ++l) {   // CHORD 2: each chord lane follows its own field of the chain slot
        const int cs = l == 1 ? step.chordScene2 : step.chordScene;
        if (project_->ChordBankOn(l) && cs >= 0 && cs < kNumChordScenes && cs != cl_[static_cast<size_t>(l)].sceneCur) {
            cl_[static_cast<size_t>(l)].pendingScene.store(-1);
            ApplyChordScene(cs, true, l);
        }
    }
}

void Sequencer::FireRatchetEvent(const RatchetEvent& ev) {
    SceneLock lock(patternMutex_, "Sequencer::FireRatchetEvent");
    if (ev.pumpIndex >= 0) {
        engine_->PumpFire(ev.pumpIndex);
    } else if (ev.isDrum) {
        engine_->TriggerDrum(ev.drumSlot, ev.velocity, ev.drumVariant, ev.drumParams);
    } else if (ev.isSampler) {
        engine_->SamplerNoteOn(ev.synthNote, ev.velocity, ev.gateFrames);
    } else if (ev.isChordVoice) {
        if (ev.chordVoice < 0) engine_->ChordNoteOff(ev.chordLane);
        else if (ev.chordOn) engine_->ChordVoiceOn(ev.chordVoice, ev.synthNote, ev.velocity, false, ev.chordLane);
        else engine_->ChordVoiceOff(ev.chordVoice, ev.chordLane);
    } else if (ev.isChord) {
        // Re-strike the same chord tones -- retriggers all voices' envelopes
        // together, same "audibly distinct hits, not one sustained note"
        // reasoning as the synth branch below.
        engine_->ChordNoteOn(ev.chordNotes.data(), ev.chordCount, ev.velocity, ev.slide, ev.chordLane);
    } else {
        // Re-strike the same note -- retriggers the voice's envelope, which
        // is what makes consecutive hits from the same mono synth voice
        // audibly distinct rather than one sustained note.
        engine_->SynthNoteOn(ev.synthIndex, ev.synthNote, ev.velocity, ev.slide);
    }
}

bool Sequencer::LockForAudio(unsigned maxWaitUs, unsigned& waitedUs) {
    patternMutex_.MarkAudioThread();
    waitedUs = 0;
    if (patternMutex_.try_lock()) return true;
    const auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        std::this_thread::yield();
        const bool got = patternMutex_.try_lock();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        waitedUs = static_cast<unsigned>(std::max<long long>(0, us));
        if (got) return true;
        if (waitedUs >= maxWaitUs) return false;
    }
}

void Sequencer::RenderAndAdvance(float* out, int numFrames, int sampleRate) {
    // Held for the whole callback: this is what makes it safe for the UI
    // thread to edit pattern/mixer state concurrently (see PatternMutex()).
    // N1: when the lock is busy, measure how long the audio thread waits for it (shown in the header's XRUN hint).
    patternMutex_.MarkAudioThread();
    if (!patternMutex_.try_lock()) {
        const auto t0 = std::chrono::steady_clock::now();
        patternMutex_.lock();
        const auto waited = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        engine_->GetMixer().audioLockWaitUs.fetch_add(static_cast<unsigned>(std::max<long long>(0, waited)), std::memory_order_relaxed);
    }
    std::lock_guard<SceneMutex> lock(patternMutex_, std::adopt_lock);

    // Tempo-synced delay (see Types.h's DelayDivisionSeconds/
    // FxSettings::delayDivisionIndex): recompute the actual delay time
    // from the CURRENT pattern's bpm every callback, playing or not, so
    // it's always in sync -- a bpm tweak or pattern switch takes effect
    // immediately rather than needing some other trigger to notice. Same
    // two-copies convention as every other FX setting: Project::fx is the
    // copy that gets saved, Mixer::fx is the live copy AudioEngine::Render
    // actually reads (see FxView.cpp for where user edits update the
    // Project copy first).
    {
        float bpm = PlayBpm();
        float seconds = DelayDivisionSeconds(project_->fx.delayDivisionIndex, bpm);
        project_->fx.delayTimeSec = seconds;
        engine_->GetMixer().fx.delayTimeSec = seconds;
        if (bpm != lastSamplerBpm_) { lastSamplerBpm_ = bpm; engine_->SamplerSetTempo(bpm); }   // v44.52: loops / slices follow the tempo
    }

    if (!playing_) {
        ApplyRepeaterRequest(true);
        bool freeOn = !pendingRatchets_.empty();
        for (const ChordLane& L : cl_) freeOn = freeOn || L.perfFree;
        if (freeOn) { RenderFree(out, numFrames, sampleRate); return; }
        UpdateAutomation(sampleRate);
        engine_->Render(out, numFrames, SamplesPerSixteenth(sampleRate));
        return;
    }

    int framesRendered = 0;
    while (framesRendered < numFrames) {
        // every tick is exactly one step long: swing and nudge move the hits inside it (see HitOffset)
        const double stepLen = SamplesPerStep(sampleRate);

        // Stop the chunk at whichever comes first: the next pending
        // ratchet retrigger within this step, or the step boundary itself.
        // With no ratchets active (the common case) this is exactly the
        // old behaviour -- nextEventSamples just equals stepLen.
        double nextEventSamples = stepLen;
        for (const auto& ev : pendingRatchets_) {
            double t = static_cast<double>(ev.fraction) * stepLen;
            if (t > samplesIntoStep_ && t < nextEventSamples) nextEventSamples = t;
        }

        double samplesLeftToEvent = nextEventSamples - samplesIntoStep_;
        int framesToNextBoundary = static_cast<int>(std::ceil(samplesLeftToEvent));
        int chunk = std::min(numFrames - framesRendered, std::max(1, framesToNextBoundary));

        UpdateAutomation(sampleRate);
        engine_->Render(out + static_cast<size_t>(framesRendered) * 2, chunk, SamplesPerSixteenth(sampleRate));   // the step length sizes the stutter window
        framesRendered += chunk;
        samplesIntoStep_ += chunk;

        // Fire every pending ratchet whose target time has now been
        // reached -- a loop rather than a single check, since more than
        // one track can ratchet at the same fraction within a step.
        for (size_t i = 0; i < pendingRatchets_.size(); ) {
            double t = static_cast<double>(pendingRatchets_[i].fraction) * stepLen;
            if (t <= samplesIntoStep_ + 0.5) {
                FireRatchetEvent(pendingRatchets_[i]);
                pendingRatchets_.erase(pendingRatchets_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }

        if (samplesIntoStep_ >= stepLen - 0.5) {
            samplesIntoStep_ -= stepLen;
            if (samplesIntoStep_ < 0) samplesIntoStep_ = 0;
            // Capture the pattern that's about to finish its loop BEFORE
            // advancing the tick/chain -- AdvanceSongChain may switch
            // project_->currentPattern to a different pattern with a
            // different masterLength, so this must be resolved from the
            // OLD pattern, not whatever's current after the switch.
            int finishedPatternLen = std::max(1, LoopSteps());   // v44.5: a trimmed chain step loops sooner
            globalTick_++;
            // Only touch anything here if there's an actual chain
            // programmed -- songModeActive_ with an empty chain must be a
            // total no-op (in particular, must NOT reset globalTick_ on
            // every master-length boundary "just in case": that would
            // silently break polymeter tracks, whose whole point is
            // drifting out of lockstep with the master length rather than
            // resetting alongside it).
            if (songModeActive_ && project_ && project_->songChainLength > 0 &&
                (globalTick_ % finishedPatternLen) == 0) {
                AdvanceSongChain();
                if (songEnded_) {   // v44.10: the last brick has finished and the track plays once
                    songEnded_ = false;
                    Stop();
                    songChainPos_ = 0;
                    songBrickPass_ = 0;
                    if (project_->songChainLength > 0) songChainRepeatsLeft_ = std::max(1, project_->songChain[0].repeats);
                    if (framesRendered < numFrames) engine_->Render(out + static_cast<size_t>(framesRendered) * 2, numFrames - framesRendered, SamplesPerSixteenth(sampleRate));
                    return;
                }
                // Realign to the new pattern's own step 0 -- the whole
                // point of a chain-step boundary is a clean cut, unlike a
                // manual mid-bar scene switch which deliberately keeps
                // playing from wherever the tick counter already was.
                globalTick_ = 0;
                for (ChordLane& L : cl_) L.baseTick = 0;
                sceneBaseTick_ = 0;
            }
            FireTick(globalTick_);
        }
    }
}

} // namespace t8
