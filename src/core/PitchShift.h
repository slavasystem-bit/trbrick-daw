#pragma once
// Sample KEY: shifts the pitch of a whole sample by semitones while it keeps its length (and so its tempo). Offline: run once on a
// worker thread when KEY changes; the voice then plays the result like any other sample (no cost on the audio thread).
// Method: WSOLA time-stretch by f = 2^(semitones / 12) (frames of ~40 ms laid with 50 % Hann overlap, each placed within +-10 ms of
// its nominal spot where its waveform best continues the previous frame), then a band-limited resample by f back to the old length.
// Light and good on loops, vocals, pads and bass within a few semitones; large shifts smear drum hits a little (honest limit).
// Drum one-shots (the KEY of a drum track): the start of the sample counts as a hit, so the attack keeps its shape.
#include "Resample.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace t8 {

namespace pitchshift_detail {
// Normalised correlation of mono[a .. a + len) with mono[b .. b + len), reading every `step`-th sample.
inline float Similarity(const float* mono, int a, int b, int len, int step) {
    double xy = 0.0, yy = 1e-9;
    for (int j = 0; j < len; j += step) { const double x = mono[a + j], y = mono[b + j]; xy += x * y; yy += y * y; }
    return static_cast<float>(xy / std::sqrt(yy));
}
inline double Energy(const float* mono, int a, int len) { double e = 0.0; for (int j = 0; j < len; j += 2) e += static_cast<double>(mono[a + j]) * mono[a + j]; return e; }
} // namespace pitchshift_detail

// Interleaved `src` (`channels` 1 or 2) at `sampleRate`; returns the shifted buffer with exactly as many frames. `cancel` (optional) is
// polled once per frame: when it turns true the work stops and an empty vector comes back.
inline std::vector<float> PitchShiftKeepLength(const std::vector<float>& src, int channels, int sampleRate, double semitones,
                                               const std::atomic<bool>* cancel = nullptr) {
    using namespace pitchshift_detail;
    const int ch = std::clamp(channels, 1, 2);
    const int n = static_cast<int>(src.size()) / ch;
    const double f = std::pow(2.0, semitones / 12.0);
    if (n < 8 || sampleRate <= 0) return src;
    const int N = std::max(64, 2 * static_cast<int>(std::lround(sampleRate * 0.020)));   // frame (~40 ms, even)
    const int Hs = N / 2;                                                               // output hop: 50 % overlap
    const double Ha = Hs / f;                                                           // input hop
    const int delta = std::max(8, static_cast<int>(std::lround(sampleRate * 0.010)));   // search +-10 ms

    // the input with N frames of silence on both sides, so every frame and every search reads inside the buffer
    const int pad = 3 * N + delta + 4;   // the last nominal frame reaches n + Hs / f + N (f down to 1/2)
    const int padded = n + 2 * pad;
    std::vector<float> mono(static_cast<size_t>(padded), 0.0f), in(static_cast<size_t>(padded) * ch, 0.0f);
    for (int i = 0; i < n; ++i) {
        float m = 0.0f;
        for (int c = 0; c < ch; ++c) { const float v = src[static_cast<size_t>(i) * ch + c]; in[static_cast<size_t>(i + pad) * ch + c] = v; m += v; }
        mono[static_cast<size_t>(i + pad)] = m / ch;
    }
    std::vector<float> win(static_cast<size_t>(N));
    for (int j = 0; j < N; ++j) win[static_cast<size_t>(j)] = 0.5f - 0.5f * std::cos(6.283185307179586f * j / N);   // periodic Hann: sums to 1 at 50 %

    // Hits (the level jumps more than 8 dB over the two blocks of 256 frames before), to the sample: each one is laid exactly once, by
    // its own frame placed at its exact (stretched) time; the frames around it are cut where the hit begins. Without this a hit would
    // appear in every frame that overlaps it, smeared over up to 25 ms (early when the pitch goes up, late when it goes down).
    constexpr int kBlock = 256;
    const int blocks = (n + kBlock - 1) / kBlock;
    std::vector<int> hits;   // in the padded input
    {
        // two measures per block: the level, and the level of the change from sample to sample (the bright part: a hit on top of a
        // held bass or pad barely moves the level, but its click stands out there)
        std::vector<double> e(static_cast<size_t>(blocks)), d(static_cast<size_t>(blocks));
        for (int bl = 0; bl < blocks; ++bl) {
            e[static_cast<size_t>(bl)] = Energy(mono.data(), pad + bl * kBlock, kBlock);
            double dd = 0.0;
            for (int j = 0; j < kBlock; ++j) { const double v = mono[static_cast<size_t>(pad + bl * kBlock + j)] - mono[static_cast<size_t>(pad + bl * kBlock + j - 1)]; dd += v * v; }
            d[static_cast<size_t>(bl)] = dd;
        }
        auto jump = [&](const std::vector<double>& m, int bl) {
            const double before = 0.5 * (m[static_cast<size_t>(bl - 1)] + m[static_cast<size_t>(std::max(0, bl - 2))]);
            return m[static_cast<size_t>(bl)] > 6.3 * before + 1e-5 * kBlock;
        };
        // A sample that starts with sound (a drum hit, a loop cut on its first beat) starts with a hit: laid untouched by its own frame,
        // so its first ~20 ms keep their exact shape. Without this the attack of a one-shot came only from overlapping frames and lost
        // its first part (a clap pitched down lost its first burst and sounded ~35 ms late). A real hit found within Hs takes its place.
        if (Energy(mono.data(), pad, std::min(kBlock, n)) > 1e-5 * kBlock) hits.push_back(pad);
        for (int bl = 1; bl < blocks; ++bl) {
            if (!jump(e, bl) && !jump(d, bl)) continue;
            const int b0 = pad + bl * kBlock;
            // to the sample: where the change from sample to sample first reaches a fifth of its peak in this block
            auto dv = [&](int i) { return std::fabs(mono[static_cast<size_t>(i)] - mono[static_cast<size_t>(i - 1)]); };
            float peak = 0.0f;
            for (int j = 0; j < kBlock; ++j) peak = std::max(peak, dv(b0 + j));
            int o = b0;
            for (int j = -kBlock / 2; j < kBlock; ++j) if (dv(b0 + j) > 0.2f * peak) { o = b0 + j; break; }
            o = std::max(pad, o - 32);   // a hair before, so the very start of the attack is in the hit's frame
            if (hits.empty() || o - hits.back() >= Hs) hits.push_back(o);
            else if (hits.size() == 1 && hits[0] == pad && o > pad) hits[0] = o;   // a hit just after the start: that one is the attack
        }
    }
    const int stretched = static_cast<int>(std::ceil(n * f));
    const int outLen = stretched + 3 * N;
    // A hit's frame starts up to P before the hit (it fills what the cut frames before it leave open, up to Hs / 2 + the search), fades
    // in from a small floor, is flat for Hs from the hit, then fades out over Hs.
    const int P = Hs + delta;
    std::vector<float> out(static_cast<size_t>(outLen) * ch, 0.0f), norm(static_cast<size_t>(outLen), 0.0f);
    auto lay = [&](int src, int dst, int len, auto weight) {
        for (int j = 0; j < len; ++j) {
            const int o = dst + j;
            if (o < 0 || o >= outLen) continue;
            const float w = weight(j);
            if (w <= 0.0f) continue;
            for (int c = 0; c < ch; ++c) out[static_cast<size_t>(o) * ch + c] += w * in[static_cast<size_t>(src + j) * ch + c];
            norm[static_cast<size_t>(o)] += w;
        }
    };
    auto hitOut = [&](int h) { return static_cast<int>(std::lround((h - pad) * f)); };
    int prevSrc = pad, prevOut = 0;   // the last frame laid: where it was taken from and where it went (continuity of the next one)
    int floorSrc = 0;                 // no frame may start before the last hit laid (it would lay that hit again)
    size_t hi = 0;                    // the next hit to lay
    for (int k = 0;; ++k) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return {};
        const int outPos = k * Hs;
        if (outPos >= stretched + Hs) break;
        while (hi < hits.size() && hitOut(hits[hi]) <= outPos) {   // the hits whose time has come: each by its own frame
            const int h = hits[hi], src = std::max(floorSrc, h - P), dst = hitOut(h) - (h - src), pre = h - src;
            lay(src, dst, pre + N, [&](int j) {
                if (j < pre) return 0.02f + 0.98f * (0.5f - 0.5f * std::cos(3.14159265f * j / std::max(1, pre)));
                if (j < pre + Hs) return 1.0f;
                return 0.5f + 0.5f * std::cos(3.14159265f * (j - pre - Hs) / Hs);
            });
            prevSrc = src; prevOut = dst; floorSrc = h; ++hi;
        }
        const int nominal = pad + static_cast<int>(std::lround(k * Ha));
        int best = std::max(nominal, floorSrc);
        if (k > 0) {
            // the frame that best continues where the previous one would have gone on: coarse search, then fine
            const int target = std::clamp(prevSrc + (outPos - prevOut), 0, padded - N);
            const int lo = std::max({0, nominal - delta, floorSrc}), top = std::min(padded - N, std::max(lo, nominal + delta));
            float bestS = -1e30f;
            for (int c = lo; c <= top; c += 4) { const float v = Similarity(mono.data(), target, c, N, 4); if (v > bestS) { bestS = v; best = c; } }
            const int c0 = std::max(lo, best - 3), c1 = std::min(top, best + 3);
            bestS = -1e30f;
            for (int c = c0; c <= c1; ++c) { const float v = Similarity(mono.data(), target, c, N, 2); if (v > bestS) { bestS = v; best = c; } }
        }
        best = std::clamp(best, 0, padded - N);
        int cut = N;   // the next hit is laid by its own frame: this one stops where the hit begins (in the source and in the output)
        if (hi < hits.size()) cut = std::clamp(std::min(hits[hi] - best, hitOut(hits[hi]) - outPos), 0, N);
        lay(best, outPos, cut, [&](int j) { return win[static_cast<size_t>(j)]; });
        prevSrc = best; prevOut = outPos;
    }
    for (int i = 0; i < outLen; ++i) {
        const float g = 1.0f / std::max(1e-3f, norm[static_cast<size_t>(i)]);
        for (int c = 0; c < ch; ++c) out[static_cast<size_t>(i) * ch + c] *= norm[static_cast<size_t>(i)] > 1e-3f ? g : 0.0f;
    }
    // back to n frames: read the stretched audio f times faster (band-limited when that raises the pitch)
    const SincTable table(32, 256, std::min(1.0, 1.0 / f) * 0.97);
    std::vector<float> res(static_cast<size_t>(n) * ch);
    for (int i = 0; i < n; ++i) {
        const double pos = i * f;
        const int base = static_cast<int>(pos);
        for (int c = 0; c < ch; ++c) res[static_cast<size_t>(i) * ch + c] = table.At(out.data(), outLen, ch, c, base, pos - base);
    }
    return res;
}

} // namespace t8
