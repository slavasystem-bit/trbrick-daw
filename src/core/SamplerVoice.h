#pragma once
// v44.50: the voice of the SAMPLER track (the 11th instrument). A sample is held as an immutable SampleData shared between the
// project's cache (UI thread) and the voice (audio thread); the voice plays it ONE-SHOT: at the pitch of the step's note
// (patch.root plays it unchanged), from patch.start, for patch.decay of the rest, with a short attack and a click-free end.
// A new hit cuts the previous one (mono) unless patch.poly, which allows 4 hits at once. Cubic interpolation.
#include "Envelope.h"
#include "SynthFilter.h"
#include "TempoName.h"
#include "Types.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace t8 {

struct SampleData {
    std::vector<float> data;   // interleaved when channels == 2
    int channels = 1;
    int sampleRate = kSampleRate;
    std::string name;
    int frames() const { return channels > 0 ? static_cast<int>(data.size()) / channels : 0; }
};
using SamplePtr = std::shared_ptr<const SampleData>;
// Sample KEY: the copy of a sample shifted by KEY keeps its name, its length and its format, so it can take the place of the one that
// plays at the same position (SamplerVoice::SwapSource) instead of starting the sound over.
inline bool SameSampleSource(const SamplePtr& a, const SamplePtr& b) {
    return a && b && a->channels == b->channels && a->sampleRate == b->sampleRate && a->frames() == b->frames() && a->name == b->name;
}

class SamplerVoice {
public:
    static constexpr int kVoices = 4;
    static constexpr double kLoopFadeSec = 0.002;   // v44.52.1: the crossfade at the seam of a LOOP
    static constexpr float kSwapFadeSec = 0.010f;    // Sample KEY: the crossfade from one version of the sample to the next

    void SetSample(const SamplePtr& s) { sample_ = s; Stop(); }
    const SamplePtr& Sample() const { return sample_; }
    // Sample KEY: another version of the same sample (SameSampleSource) replaces the playing one in place: every hit and the loop go on
    // where they are and cross over to the new version in kSwapFadeSec. The caller keeps both versions referenced (no free here).
    void SwapSource(const SamplePtr& s) {
        if (!SameSampleSource(s, sample_)) { SetSample(s); return; }
        for (Voice& v : voices_) {
            if (!v.active) { v.sample.reset(); v.fadeFrom.reset(); continue; }   // an idle voice holds no old version
            if (v.sample && v.sample != s) { v.fadeFrom = v.sample; v.sample = s; v.swapT = 0.0f; }
        }
        sample_ = s;
    }
    void SetPatch(const SamplerPatch& p) {
        if (patch_.mode == 2 && p.mode != 2) for (Voice& v : voices_) if (v.active && v.loop) v.killStep = 0.01f;   // leaving LOOP: the loop fades out
        patch_ = p;
    }
    // v44.52: the project tempo (bpm), for SLICES / LOOP that fit whole bars.
    void SetTempo(double bpm) { bpm_ = bpm; }
    const SamplerPatch& Patch() const { return patch_; }
    // v44.53 (the SAMPLE engine of a synth): a note in LOOP mode starts the loop from its beginning (key-synced) instead of doing nothing;
    // the pitch of the sound can be modulated live (glide, LFO: a factor on the playing speed) and detuned (unison copies, in cents).
    void SetKeyedLoop(bool on) { keyed_ = on; }
    void SetPitchMod(double mul) { pitchMul_ = mul; }
    void SetDetune(double cents) { detuneCents_ = cents; }
    // Sampler FILTER: the parameter rows of the playing scene / brick move CUTOFF (in octaves) and RESONANCE, like on a synth.
    void SetMod(float cutoffOct, float resAdd) { modCutoffOct_ = cutoffOct; modRes_ = resAdd; }

    // A stopped voice lets go of its sample too (the caches still hold every sample, so nothing is freed here): a KEY copy retired later
    // is then never held by a voice that sits idle (AppState frees a retired copy once the engine's current sample is another one).
    void Stop() { for (Voice& v : voices_) { v.active = false; v.sample.reset(); v.fadeFrom.reset(); } }
    // Fades every hit out in a few ms (transport stop, panic): a long sample must not keep playing after STOP.
    void FadeOutAll(int engineRate) { for (Voice& v : voices_) if (v.active) v.killStep = 1.0f / std::max(8.0f, 0.004f * static_cast<float>(engineRate)); }
    bool IsActive() const { for (const Voice& v : voices_) if (v.active) return true; return false; }

    // The part of the sample that plays (START and LENGTH), in source frames.
    void Region(double& a, double& b) const {
        const int n = sample_ ? sample_->frames() : 0;
        a = std::clamp(static_cast<double>(patch_.start), 0.0, 0.95) * n;
        const double len = std::max(2.0, (n - a) * std::clamp(static_cast<double>(patch_.decay), 0.02, 1.0));
        b = std::min(static_cast<double>(n), a + len);
    }
    static double NameBpm(const std::string& name) { return TempoFromName(name); }   // see TempoName.h
    // How much faster (> 1) or slower the played part [a, b] runs so that it lasts a whole number of bars at the project tempo; 1 = native speed.
    // AUTO: with a tempo in the file name the speed is exactly project / file tempo (and the bars are counted from it); without one the
    // whole number of bars (1, 2, 4, 8, 16) that needs the smallest change of speed (a guess: 170 BPM at 120 BPM sits right between two).
    // `barsOut` / `fileBpmOut` (optional) report what AUTO decided, for the screen.
    static double FitRate(const SampleData& smp, const SamplerPatch& p, double bpm, double a, double b, int* barsOut = nullptr, double* fileBpmOut = nullptr) {
        if (barsOut) *barsOut = 0;
        if (fileBpmOut) *fileBpmOut = 0.0;
        if (p.mode == 0 || p.fitBars < 0 || bpm <= 0.0 || smp.sampleRate <= 0) return 1.0;
        const double sec = (b - a) / smp.sampleRate, barSec = 240.0 / bpm;
        if (sec <= 0.0) return 1.0;
        int bars = p.fitBars;
        if (bars == 0) {
            const double fb = NameBpm(smp.name);
            if (fb > 0.0) {
                if (fileBpmOut) *fileBpmOut = fb;
                if (barsOut) *barsOut = std::max(1, static_cast<int>(std::lround(sec / (240.0 / fb))));
                return bpm / fb;
            }
            double best = 1e9; bars = 1;
            for (int c : {1, 2, 4, 8, 16}) { const double d = std::fabs(std::log(sec / (c * barSec))); if (d < best) { best = d; bars = c; } }
        }
        if (barsOut) *barsOut = bars;
        return sec / (bars * barSec);
    }
    double FitFactor(double a, double b) const { return sample_ ? FitRate(*sample_, patch_, bpm_, a, b) : 1.0; }
    // v44.52.1: where the slices of the played part [a, b] start: starts[0..n-1], starts[n] = b. Equal parts (4 / 8 / 16 / 32) or, for
    // HITS (slices == 0), the marks that lie inside the part. Returns n (0 = no slices).
    int SliceStarts(double* starts, double a, double b) const {
        if (!sample_ || sample_->frames() < 2) return 0;
        const double frames = sample_->frames();
        int n = 0;
        if (patch_.slices == 0) {
            for (int i = 0; i < patch_.markCount && n < 32; ++i) { const double m = patch_.marks[static_cast<size_t>(i)] / 65535.0 * frames; if (m >= a && m < b - 1.0) starts[n++] = m; }
            if (n == 0) starts[n++] = a;   // no marks yet: the whole part is one slice
        } else {
            n = patch_.slices == 4 || patch_.slices == 16 || patch_.slices == 32 ? patch_.slices : 8;
            for (int i = 0; i < n; ++i) starts[i] = a + (b - a) * i / n;
        }
        starts[n] = b;
        return n;
    }
    // `gateFrames`: how long the step holds the note (ENV: SUSTAIN until then, then RELEASE); < 0 = no gate (HEAR, a live hit).
    void NoteOn(int note, float velocity, int engineRate, double gateFrames = -1.0) {
        if (!sample_ || sample_->frames() < 2) return;
        double a0, b0; Region(a0, b0);
        if (patch_.mode == 2) {   // LOOP plays by itself (LoopRestart): a note does nothing, except for a synth (keyed): it starts the loop over, at the note's pitch
            if (!keyed_) return;
            for (Voice& v : voices_) if (v.active && v.loop) v.killStep = 1.0f / std::max(8.0f, 0.003f * static_cast<float>(engineRate));
            StartVoice(a0, b0, (note - patch_.root) / 12.0, velocity, engineRate, true, FitFactor(a0, b0), gateFrames);
            return;
        }
        double a = a0, b = b0;
        if (patch_.mode == 1) {   // SLICES: ROOT plays the first slice, ROOT + 1 the second ...
            double st[33]; const int n = SliceStarts(st, a0, b0);
            const int idx = note - patch_.root;
            if (idx < 0 || idx >= n) return;
            a = st[idx]; b = st[idx + 1];
        }
        StartVoice(a, b, patch_.mode == 1 ? 0.0 : (note - patch_.root) / 12.0, velocity, engineRate, false, FitFactor(a0, b0), gateFrames);
    }
    // LOOP: starts (or restarts) the loop at its beginning; called when the transport starts, when the scene's sample changes and when a
    // scene is launched on a bar line / loop end (it starts from its step 1). A loop that still sounds fades out in 3 ms (no click).
    void LoopRestart(int engineRate) {
        for (Voice& v : voices_) if (v.active && v.loop) v.killStep = 1.0f / std::max(8.0f, 0.003f * static_cast<float>(engineRate));
        if (!sample_ || sample_->frames() < 2 || patch_.mode != 2) return;
        double a, b; Region(a, b);
        StartVoice(a, b, 0.0, 0.9f, engineRate, true, FitFactor(a, b));
    }
    // HEAR on a LOOP sample: one pass at the project tempo.
    void LoopPreview(int engineRate) {
        if (!sample_ || sample_->frames() < 2) return;
        double a, b; Region(a, b);
        StartVoice(a, b, 0.0, 0.9f, engineRate, false, FitFactor(a, b));
    }
    bool LoopRunning() const { for (const Voice& v : voices_) if (v.active && v.loop) return true; return false; }

    // Adds `frames` of interleaved stereo to `out`.
    void Render(float* out, int frames, int engineRate) {
        const float fadeLen = std::max(16.0f, 0.004f * static_cast<float>(engineRate));
        const bool filterOut = FilterOut();   // the filter is wide open for every voice: the samples pass untouched, nothing to compute
        const bool lfoOn = patch_.lfoTarget != 0 && patch_.lfoDepth > 0.0f;
        const bool chunked = !filterOut || lfoOn;   // the slow things (filter, LFO) move once per chunk
        const float chunkDt = static_cast<float>(kFilterChunk) / static_cast<float>(std::max(1, engineRate));
        const float dtS = 1.0f / static_cast<float>(std::max(1, engineRate));
        const double lfoStep = static_cast<double>(patch_.lfoRate) / std::max(1, engineRate);   // LFO phase per output sample
        for (Voice& v : voices_) {
            if (!v.active) continue;
            const bool vChunked = chunked || v.filtering;   // a voice still filtering glides open first (UpdateFilter lets go at the top): no click
            if (!vChunked) { v.lfoPitch = 1.0; v.lfoVol = 1.0f; }
            const SampleData& s = *v.sample;
            const int n = s.frames(), ch = s.channels;
            const float swapStep = 1.0f / std::max(1.0f, kSwapFadeSec * static_cast<float>(engineRate));
            auto interp1 = [&](const SampleData& sd, double pos, float& l, float& r) {   // Catmull-Rom between i0 and i0+1
                auto at = [&](int i, int c) -> float {
                    i = std::clamp(i, 0, n - 1);
                    return sd.data[static_cast<size_t>(i) * ch + (ch == 2 ? c : 0)];
                };
                const int i0 = static_cast<int>(pos);
                const float f = static_cast<float>(pos - i0);
                const float c0 = at(i0 - 1, 0), c1 = at(i0, 0), c2 = at(i0 + 1, 0), c3 = at(i0 + 2, 0);
                l = c1 + 0.5f * f * (c2 - c0 + f * (2.0f * c0 - 5.0f * c1 + 4.0f * c2 - c3 + f * (3.0f * (c1 - c2) + c3 - c0)));
                if (ch == 2) {
                    const float d0 = at(i0 - 1, 1), d1 = at(i0, 1), d2 = at(i0 + 1, 1), d3 = at(i0 + 2, 1);
                    r = d1 + 0.5f * f * (d2 - d0 + f * (2.0f * d0 - 5.0f * d1 + 4.0f * d2 - d3 + f * (3.0f * (d1 - d2) + d3 - d0)));
                } else r = l;
            };
            auto interp = [&](double pos, float& l, float& r) {   // the sample, crossing over from the version it played before (KEY)
                interp1(s, pos, l, r);
                if (v.fadeFrom) {
                    float l0, r0; interp1(*v.fadeFrom, pos, l0, r0);
                    l = l0 + (l - l0) * v.swapT; r = r0 + (r - r0) * v.swapT;
                }
            };
            double xf = 0.0, period = 0.0;   // a LOOP crosses the end into the beginning over xf source frames (no click at the seam)
            if (v.loop) {   // a LOOP follows START / LENGTH / TUNE / the project tempo live (once per block)
                Region(v.a, v.b);
                const double len = v.b - v.a;
                xf = std::min(kLoopFadeSec * s.sampleRate, len * 0.25);
                period = std::max(1.0, len - xf);
                // the period (not the whole length) is what must last whole bars: the speed is corrected by the part that overlaps
                const double ratio = std::pow(2.0, v.semi + (patch_.tuneCents + detuneCents_) / 1200.0) * (static_cast<double>(s.sampleRate) / std::max(1, engineRate)) * FitRate(s, patch_, bpm_, v.a, v.b) * (period / std::max(1.0, len));
                v.inc = patch_.reverse ? -ratio : ratio;
                if (v.pos < v.a || v.pos >= v.b) v.pos = patch_.reverse ? v.b - 1.0 : v.a;
            }
            for (int i = 0; i < frames; ++i) {
                if (v.loop) {
                    if (v.pos >= v.b) { v.pos -= period; v.envT = 0.0f; }   // a new pass of the loop opens the filter again
                    else if (v.pos < v.a) { v.pos += period; v.envT = 0.0f; }
                    if (v.pos < v.a || v.pos >= v.b) v.pos = patch_.reverse ? v.b - 1.0 : v.a;   // after a jump of START / LENGTH
                } else
                if (v.pos < v.a || v.pos >= v.b) { v.active = false; break; }
                float l, r;
                interp(v.pos, l, r);
                if (v.loop && xf > 1.0) {   // blend the last xf frames (or, reversed, the first) with the same frames one period away
                    const double into = v.inc > 0 ? v.pos - (v.b - xf) : (v.a + xf) - v.pos;
                    if (into > 0.0) {
                        const float t = static_cast<float>(std::min(1.0, into / xf));
                        float l2, r2; interp(v.inc > 0 ? v.pos - period : v.pos + period, l2, r2);
                        l = l * (1.0f - t) + l2 * t; r = r * (1.0f - t) + r2 * t;
                    }
                }
                // ENV (attack in, decay to sustain, release when the step ends), end out (the last few ms of the played part), quick kill when a mono hit is cut
                if (v.loop) v.env = std::min(1.0f, v.env + v.attackStep);
                else if (!AdvanceEnv(v, dtS)) { v.active = false; break; }
                const double toEnd = v.inc > 0 ? (v.b - v.pos) : (v.pos - v.a);
                const float endFade = v.loop ? 1.0f : static_cast<float>(std::min(1.0, toEnd / std::max(1e-6, std::fabs(v.inc) * fadeLen)));
                if (v.killStep > 0.0f) { v.kill -= v.killStep; if (v.kill <= 0.0f) { v.active = false; break; } }
                if (vChunked) {
                    if (v.chunkLeft <= 0) {
                        float cutMul = 1.0f;
                        v.lfoPitch = 1.0; v.lfoVol = 1.0f;
                        if (lfoOn) {
                            const float lv = LfoValue(lfoPhase_ + lfoStep * i) * patch_.lfoDepth;
                            if (patch_.lfoTarget == 1) cutMul = std::exp2(lv * 3.0f);              // CUTOFF: +-3 octaves at full depth (as the synths)
                            else if (patch_.lfoTarget == 2 && !v.loop) v.lfoPitch = std::exp2(static_cast<double>(lv));   // PITCH: +-1 octave (not a LOOP: the mean of exp2 is above 1, it would drift off the beat)
                            else if (patch_.lfoTarget == 3) v.lfoVol = std::max(0.0f, 1.0f + lv);      // VOLUME
                        }
                        if (!filterOut || v.filtering) UpdateFilter(v, chunkDt, engineRate, cutMul);
                        v.chunkLeft = kFilterChunk;
                    }
                    --v.chunkLeft;
                    if (v.filtering) { l = v.flt[0].Process(l); r = v.flt[1].Process(r); }
                }
                const float g = v.gain * v.env * endFade * v.kill * v.lfoVol;
                out[static_cast<size_t>(i) * 2 + 0] += l * g;
                out[static_cast<size_t>(i) * 2 + 1] += r * g;
                v.pos += v.inc * pitchMul_ * v.lfoPitch;
                if (v.fadeFrom) { v.swapT += swapStep; if (v.swapT >= 1.0f) { v.swapT = 1.0f; v.fadeFrom.reset(); } }   // the caller still holds it: no free here
            }
            if (!v.active) { v.sample.reset(); v.fadeFrom.reset(); }
        }
        if (lfoOn) { lfoPhase_ += lfoStep * frames; lfoPhase_ -= std::floor(lfoPhase_); }
    }

private:
    void StartVoice(double a, double b, double semitones, float velocity, int engineRate, bool loop, double fit, double gateFrames = -1.0) {
        if (!patch_.poly && !loop) for (Voice& v : voices_) if (v.active && !v.loop) v.killStep = 1.0f / std::max(8.0f, 0.003f * static_cast<float>(engineRate));   // quick fade, not a click
        Voice* slot = nullptr;
        for (Voice& v : voices_) if (!v.active) { slot = &v; break; }
        if (!slot) {   // all busy: take the oldest that is not the loop
            for (Voice& v : voices_) if (!v.loop && (!slot || v.age > slot->age)) slot = &v;
            if (!slot) slot = &voices_[0];
        }
        for (Voice& v : voices_) if (v.active) ++v.age;
        const double ratio = std::pow(2.0, semitones + (patch_.tuneCents + detuneCents_) / 1200.0) * (static_cast<double>(sample_->sampleRate) / std::max(1, engineRate)) * fit;
        slot->semi = loop ? semitones : 0.0;
        slot->active = true; slot->age = 0; slot->killStep = 0.0f; slot->kill = 1.0f; slot->loop = loop;
        slot->a = a; slot->b = b;
        slot->inc = patch_.reverse ? -ratio : ratio;
        slot->pos = patch_.reverse ? b - 1.0 : a;
        slot->gain = std::clamp(velocity, 0.0f, 1.0f) * (patch_.gainDb == 0 ? 1.0f : std::pow(10.0f, static_cast<float>(patch_.gainDb) / 20.0f));
        slot->env = 0.0f;
        slot->attackStep = patch_.attackMs <= 0.05f ? 1.0f : 1.0f / std::max(1.0f, patch_.attackMs * 0.001f * static_cast<float>(engineRate));
        slot->fadeFrom.reset(); slot->swapT = 1.0f;
        slot->sample = sample_;     // the voice keeps its own reference: a swap of the sample never frees what it is playing
        slot->ktSemi = static_cast<float>(semitones * 12.0);   // `semitones` is in octaves here (see NoteOn)
        slot->envT = 0.0f; slot->chunkLeft = 0; slot->cutoffSmooth = -1.0f; slot->resSmooth = -1.0f; slot->filtering = false;
        slot->flt[0].Reset(); slot->flt[1].Reset();
        slot->stage = 0; slot->stageT = 0.0f; slot->relStart = 0.0f; slot->lfoPitch = 1.0; slot->lfoVol = 1.0f;
        slot->gateLeft = loop || patch_.ReleaseIsEnd() ? -1.0 : gateFrames;   // RELEASE END: the step's length is not used
    }
    struct Voice {
        bool loop = false;          // v44.52: a LOOP voice wraps at the end of the played part and follows START / LENGTH / the tempo live
        bool active = false;
        int age = 0;
        double pos = 0, inc = 1, a = 0, b = 0, semi = 0;   // semi: the pitch of a (keyed) LOOP voice in semitones, followed live with the tuning
        float gain = 1, env = 0, attackStep = 1, kill = 1, killStep = 0;
        SamplePtr sample;
        SamplePtr fadeFrom;         // Sample KEY: the version this hit is crossing over from (SwapSource), for kSwapFadeSec
        float swapT = 1.0f;
        // the FILTER of this hit: its own envelope time, the semitones above ROOT (KEYTRK), the smoothed cutoff, the two channels
        float envT = 0, ktSemi = 0, cutoffSmooth = -1, resSmooth = -1;
        int chunkLeft = 0;
        bool filtering = false;
        std::array<SynthFilter, 2> flt;
        // the ENV of this hit: 0 attack, 1 decay, 2 sustain, 3 release; frames until the step lets go (< 0 = never); the LFO now
        int stage = 0;
        float stageT = 0, relStart = 0, lfoVol = 1;
        double gateLeft = -1, lfoPitch = 1;
    };
    static constexpr int kFilterChunk = 32;   // the filter's envelope and coefficients move once per 32 samples (< 1 ms)
    static SynthFilter::Mode FilterMode(int type) {
        return type == 1 ? SynthFilter::Mode::Ladder : type == 2 ? SynthFilter::Mode::Acid : type == 3 ? SynthFilter::Mode::HighPass2 : SynthFilter::Mode::Pole2;
    }
    // True when no voice can be coloured by the filter: a low-pass wide open with no resonance, nothing that could pull it down.
    bool FilterOut() const {
        return !(patch_.lfoTarget == 1 && patch_.lfoDepth > 0.0f) && patch_.filterType != 3 && patch_.cutoffHz >= kSamplerFilterOpenHz && patch_.keytrack <= 0.0f && modCutoffOct_ >= 0.0f
            && patch_.resonance + std::max(0.0f, modRes_) <= 0.2f;
    }
    // The cutoff of one voice now: CUTOFF, opened by ENV AMT over F.DECAY since the hit, by KEYTRK above ROOT, moved by the parameter rows.
    // Same law as the synths (SampleSynth / SubtractiveSynth): ENV AMT 100 % opens it 5x at the hit.
    void UpdateFilter(Voice& v, float dt, int engineRate, float lfoCutMul = 1.0f) {
        v.envT += dt;
        const float sr = static_cast<float>(std::max(1, engineRate));
        float fc = patch_.cutoffHz;
        if (patch_.filterEnv > 0.0f) fc *= 1.0f + patch_.filterEnv * 4.0f * std::exp(-v.envT / std::max(0.005f, patch_.filterDecay));
        if (patch_.keytrack > 0.0f && v.ktSemi != 0.0f) fc *= std::exp2(patch_.keytrack * v.ktSemi / 12.0f);
        if (modCutoffOct_ != 0.0f) fc *= std::exp2(modCutoffOct_);
        fc *= lfoCutMul;
        fc = std::clamp(fc, 20.0f, sr * 0.45f);
        if (v.cutoffSmooth < 0.0f) v.cutoffSmooth = fc;
        else v.cutoffSmooth += (fc - v.cutoffSmooth) * (1.0f - std::exp(-dt / 0.004f));
        const float resTarget = std::clamp(patch_.resonance + modRes_, 0.0f, 0.99f);
        if (v.resSmooth < 0.0f) v.resSmooth = resTarget;   // RESO glides too: a knob step must not click
        else v.resSmooth += (resTarget - v.resSmooth) * (1.0f - std::exp(-dt / kResSmoothSec));
        const float res = v.resSmooth;
        const bool hp = patch_.filterType == 3;
        const bool open = res <= 0.2f && (hp ? v.cutoffSmooth <= 25.0f : v.cutoffSmooth >= 17500.0f);   // wide open: the sample passes untouched
        if (open) { if (v.filtering) { v.flt[0].Reset(); v.flt[1].Reset(); v.filtering = false; } return; }
        const SynthFilter::Mode m = FilterMode(patch_.filterType);
        v.flt[0].Coeffs(m, v.cutoffSmooth, res, sr); v.flt[1].Coeffs(m, v.cutoffSmooth, res, sr);
        v.filtering = true;
    }
    // One sample of the ENV of a (non-loop) voice. Returns false when the release has ended (the voice is over).
    // With SUSTAIN 100 % and RELEASE END this is exactly the old attack ramp (the level climbs to 1 and stays there).
    bool AdvanceEnv(Voice& v, float dt) {
        if (v.gateLeft >= 0.0 && v.stage < 3) {
            v.gateLeft -= 1.0;
            if (v.gateLeft <= 0.0) { v.stage = 3; v.stageT = 0.0f; v.relStart = v.env; }
        }
        switch (v.stage) {
            case 0:
                v.env = std::min(1.0f, v.env + v.attackStep);
                if (v.env >= 1.0f) { v.stage = patch_.sustain < 1.0f ? 1 : 2; v.stageT = 0.0f; }
                break;
            case 1: {
                const float span = std::max(0.005f, patch_.envDecay);
                v.stageT += dt;
                v.env = 1.0f + (patch_.sustain - 1.0f) * std::min(1.0f, v.stageT / span);
                if (v.stageT >= span) v.stage = 2;
                break;
            }
            case 2: v.env = patch_.sustain; break;
            default: {
                const float span = std::max(0.004f, patch_.release);
                v.stageT += dt;
                const float t = std::min(1.0f, v.stageT / span);
                v.env = v.relStart * (1.0f - EnvShape(t, span));
                if (t >= 1.0f) return false;
                break;
            }
        }
        return true;
    }
    float LfoValue(double phase) const {   // -1..1, the same shapes as the synths' LFO
        phase -= std::floor(phase);
        switch (patch_.lfoShape) {
            case 1: { const double t = phase < 0.5 ? phase * 2.0 : (1.0 - phase) * 2.0; return static_cast<float>(t * 2.0 - 1.0); }
            case 2: return static_cast<float>(2.0 * phase - 1.0);
            case 3: return phase < 0.5 ? 1.0f : -1.0f;
            default: return static_cast<float>(std::sin(6.283185307179586 * phase));
        }
    }
    SamplePtr sample_;
    SamplerPatch patch_;
    double lfoPhase_ = 0.0;
    double bpm_ = 120.0;
    bool keyed_ = false;
    double pitchMul_ = 1.0, detuneCents_ = 0.0;
    float modCutoffOct_ = 0.0f, modRes_ = 0.0f;
    std::array<Voice, kVoices> voices_;
};

} // namespace t8
