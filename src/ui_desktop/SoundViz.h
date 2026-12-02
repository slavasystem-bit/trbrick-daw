#pragma once
// Sound views: one small well per effect block, drawn the way the LFO preview is (Scope.h): the shape follows the knobs at
// once, and a light dot runs over it in time with the music to show what the sound is doing now. Most views are computed from
// the knob values and the tempo only; the compressor and OUTPUT views read the values the UI already reads elsewhere (the
// gain-reduction meters and the post-master ring), which the audio thread publishes lock-free. Nothing here allocates.
#include "Visual.h"
#include "imgui.h"
#include "core/AudioEngine.h"
#include "core/Effects.h"
#include "core/MasterChain.h"
#include <algorithm>
#include <cmath>

namespace t8::desktop::viz {

// Where the music is, in beats, while the transport runs (on = false when stopped: the dots rest, the shapes stay).
struct BeatClock {
    bool on = false;
    double beats = 0.0;
    float bpm = 120.0f;
    float BeatSec() const { return 60.0f / std::max(20.0f, bpm); }
};

namespace detail {
inline ImU32 Alpha(ImU32 c, int a) { return (c & 0x00FFFFFFu) | (static_cast<ImU32>(std::clamp(a, 0, 255)) << 24); }
// A well of the given size at the cursor (an invisible button, so hover hints work like on the LFO preview).
inline ImDrawList* Well(const char* id, ImVec2 size, ImVec2& a, ImVec2& b) {
    a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    b = ImVec2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    vis::DrawWell(dl, a, b);
    return dl;
}
inline void Dot(ImDrawList* dl, float x, float y, ImU32 col = vis::kAccentHi) { dl->AddCircleFilled(ImVec2(x, y), 3.0f, col); }
// |H(e^jw)| of a normalised biquad (b0 b1 b2 / 1 a1 a2)
inline float BiquadMag(float b0, float b1, float b2, float a1, float a2, float w) {
    const float c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0f * w), s2 = std::sin(2.0f * w);
    const float nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
    const float dr = 1.0f + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
    return std::sqrt((nr * nr + ni * ni) / std::max(1e-12f, dr * dr + di * di));
}
}

// ---- DELAY: the note (grey) and its repeats (amber), spaced by TIME, falling by FEEDBACK, as high as LEVEL; TONE darkens the
// later repeats; PING-PONG puts them left (top) and right (bottom) in turn. The dot sweeps once per bar and lights the repeat
// that sounds.
inline void DrawDelayView(ImVec2 size, float timeSec, float feedback, float tone, bool ping, float level, const BeatClock& clk) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##vizdelay", size, a, b);
    const float T = std::max(0.02f, timeSec);
    const float win = std::max(4.0f * clk.BeatSec(), 2.2f * T);   // one bar, or two repeats of a long TIME
    const float x0 = a.x + 6.0f, W = size.x - 12.0f, yb = b.y - 4.0f, H = size.y - 8.0f, mid = (a.y + b.y) * 0.5f;
    auto xOf = [&](float t) { return x0 + W * t / win; };
    if (ping) dl->AddLine(ImVec2(a.x + 3.0f, mid), ImVec2(b.x - 3.0f, mid), vis::kLine, 1.0f);
    const float tNow = clk.on ? static_cast<float>(std::fmod(clk.beats, static_cast<double>(win / clk.BeatSec()))) * clk.BeatSec() : -1.0f;
    const float fb = std::clamp(feedback, 0.0f, 0.95f), dark = 1.0f - std::clamp(tone, 0.0f, 1.0f);
    for (int k = 0; k < 64; ++k) {
        const float t = k * T;
        if (t > win) break;
        const float lvl = k == 0 ? 1.0f : (0.25f + 0.75f * std::clamp(level, 0.0f, 1.0f)) * std::pow(fb, static_cast<float>(k - 1));
        if (k > 0 && lvl < 0.02f) break;
        const bool lit = tNow >= t && tNow < t + 0.12f;
        ImU32 col = k == 0 ? vis::kLineHi : lit ? vis::kAccentHi : detail::Alpha(vis::kAccent, static_cast<int>(255.0f * (1.0f - std::min(0.75f, (k - 1) * dark * 0.34f))));
        const float x = xOf(t), bw = 2.0f;
        if (!ping || k == 0) {
            const float h = std::min(1.0f, lvl) * (ping ? H * 0.5f : H);
            if (ping) dl->AddRectFilled(ImVec2(x - bw, mid - h), ImVec2(x + bw, mid + h), col);
            else dl->AddRectFilled(ImVec2(x - bw, yb - h), ImVec2(x + bw, yb), col);
        } else {
            const float h = std::min(1.0f, lvl) * H * 0.5f;
            if (k % 2) dl->AddRectFilled(ImVec2(x - bw, mid - h), ImVec2(x + bw, mid), col);   // first repeat: left
            else dl->AddRectFilled(ImVec2(x - bw, mid), ImVec2(x + bw, mid + h), col);
        }
    }
    if (tNow >= 0.0f) detail::Dot(dl, xOf(tNow), ping ? mid : yb - 2.0f);
}

// ---- REVERB: the tail after a hit. PRE = the gap at the start, SIZE = how long it rings (the real RT60 curve), DAMP = how much
// sooner the bright top (the highs) dies, LEVEL = height. Time runs on a square-root axis so a short room and a 6 s hall both read.
inline void DrawReverbView(ImVec2 size, float roomSize, float damp, float preMs, float level, const BeatClock& clk) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##vizreverb", size, a, b);
    constexpr float kWin = 4.5f;
    const float x0 = a.x + 4.0f, W = size.x - 8.0f, yb = b.y - 4.0f, H = (size.y - 8.0f) * (0.35f + 0.65f * std::clamp(level, 0.0f, 1.0f));
    auto xOf = [&](float t) { return x0 + W * std::sqrt(std::clamp(t / kWin, 0.0f, 1.0f)); };
    const float rt = std::max(0.05f, ReverbEffect::Rt60ForSize(roomSize));
    const float rtHi = rt * std::pow(0.12f, std::clamp(damp, 0.0f, 1.0f));
    const float pre = std::clamp(preMs, 0.0f, 120.0f) / 1000.0f;
    dl->AddRectFilled(ImVec2(x0, a.y + 4.0f), ImVec2(x0 + 2.0f, yb), vis::kLineHi);   // the hit itself
    const float tNow = clk.on ? static_cast<float>(std::fmod(clk.beats, 4.0)) * clk.BeatSec() : -1.0f;
    const int cols = static_cast<int>(W) - 3;
    for (int i = 0; i < cols; ++i) {
        const float u = static_cast<float>(i + 3) / W, t = u * u * kWin;   // inverse of xOf
        if (t < pre) continue;
        const float body = 1.0f - (t - pre) / rt;                         // dB-linear: 60 dB down at RT60
        if (body <= 0.0f) break;
        const float grain = 0.6f + 0.4f * std::fabs(std::fmod(std::sin(static_cast<float>(i) * 12.9898f) * 43758.547f, 1.0f));
        const float h = body * grain * H, hi = std::max(0.0f, 1.0f - (t - pre) / rtHi);
        const bool past = tNow >= t;
        const float x = x0 + static_cast<float>(i + 3);
        dl->AddRectFilled(ImVec2(x, yb - h), ImVec2(x + 1.0f, yb), detail::Alpha(vis::kAccent, past ? 215 : 95));
        if (hi > 0.0f) dl->AddRectFilled(ImVec2(x, yb - h), ImVec2(x + 1.0f, yb - h + std::min(h, hi * h * 0.5f)), detail::Alpha(vis::kAccentHi, past ? 230 : 115));
    }
    if (tNow > pre) {
        const float body = 1.0f - (tNow - pre) / rt;
        if (body > 0.0f) detail::Dot(dl, xOf(tNow), yb - body * H);
    }
}

// ---- DISTORTION: one wave in (grey) and out (amber) of the master saturator (tanh, drive 1..5, its own wet share).
inline void DrawDriveView(ImVec2 size, float drive, const BeatClock& clk) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##vizdrive", size, a, b);
    drive = std::clamp(drive, 0.0f, 1.0f);
    const float g = 1.0f + drive * 4.0f, wet = drive > 0.004f ? std::min(1.0f, drive * 10.0f) : 0.0f;
    const float mid = (a.y + b.y) * 0.5f, amp = size.y * 0.5f - 5.0f, in = 0.8f;
    auto out = [&](float x) { return x + wet * (std::tanh(x * g) - x); };
    dl->AddLine(ImVec2(a.x + 3.0f, mid), ImVec2(b.x - 3.0f, mid), vis::kLine, 1.0f);
    constexpr int N = 48;
    ImVec2 pin[N + 1], pout[N + 1];
    for (int i = 0; i <= N; ++i) {
        const float ph = static_cast<float>(i) / N, s = in * std::sin(ph * 6.2831853f), x = a.x + 3.0f + (size.x - 6.0f) * ph;
        pin[i] = ImVec2(x, mid - s * amp);
        pout[i] = ImVec2(x, mid - std::clamp(out(s), -1.0f, 1.0f) * amp);
    }
    dl->AddPolyline(pin, N + 1, vis::kLineHi, 0, 1.2f);
    dl->AddPolyline(pout, N + 1, vis::kAccent, 0, 1.8f);
    if (clk.on) {
        const float ph = static_cast<float>(std::fmod(clk.beats, 1.0));
        detail::Dot(dl, a.x + 3.0f + (size.x - 6.0f) * ph, mid - std::clamp(out(in * std::sin(ph * 6.2831853f)), -1.0f, 1.0f) * amp);
    }
}

// ---- COMPRESSOR: level in (left = quiet, right = loud) against level out. The bend = THRESHOLD (6 dB soft knee), the slope after
// it = RATIO. The dot = the music now, placed from the gain-reduction meter (the input that gives this reduction on the curve);
// the red stroke = how much is taken off now. Off = the straight grey line.
inline void DrawCompView(ImVec2 size, bool on, float threshDb, float ratio, float grDb) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##vizcomp", size, a, b);
    constexpr float lo = -48.0f;
    auto X = [&](float d) { return a.x + 4.0f + (size.x - 8.0f) * (std::clamp(d, lo, 0.0f) - lo) / -lo; };
    auto Y = [&](float d) { return b.y - 4.0f - (size.y - 8.0f) * (std::clamp(d, lo, 0.0f) - lo) / -lo; };
    for (int i = 0; i < 12; ++i) {   // the 1:1 diagonal, dotted
        const float d0 = lo + -lo * i / 12.0f, d1 = d0 + -lo / 24.0f;
        dl->AddLine(ImVec2(X(d0), Y(d0)), ImVec2(X(d1), Y(d1)), vis::kLine, 1.0f);
    }
    dl->AddLine(ImVec2(X(threshDb), b.y - 6.0f), ImVec2(X(threshDb), b.y - 2.0f), vis::kLineHi, 1.0f);
    constexpr int N = 48;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
        const float d = lo + -lo * static_cast<float>(i) / N;
        pts[i] = ImVec2(X(d), Y(on ? MasterChain::GainComputerDb(d, threshDb, ratio) : d));
    }
    dl->AddPolyline(pts, N + 1, on ? vis::kAccent : vis::kLineHi, 0, 1.8f);
    if (!on || grDb < 0.1f) return;
    float l = threshDb - 3.0f, h = 12.0f;   // the input level whose reduction on the curve equals the meter (monotonic: bisection)
    for (int it = 0; it < 24; ++it) {
        const float m = 0.5f * (l + h);
        if (m - MasterChain::GainComputerDb(m, threshDb, ratio) < grDb) l = m; else h = m;
    }
    const float inDb = 0.5f * (l + h), outDb = MasterChain::GainComputerDb(inDb, threshDb, ratio);
    if (inDb > 0.0f) return;   // louder than the picture: the meter alone says it
    dl->AddLine(ImVec2(X(inDb), Y(inDb)), ImVec2(X(inDb), Y(outDb)), vis::kRed, 2.0f);
    detail::Dot(dl, X(inDb), Y(outDb));
}

// ---- TONE / POLISH: the response of the master chain's HI-PASS (12 dB), LOW shelf (120 Hz), MID bell (1.5 kHz) and HIGH shelf
// (9 kHz), the same filters as MasterChain::UpdateFilters, +-12 dB. Chain off = a flat grey line.
inline void DrawToneView(ImVec2 size, bool on, float hpfHz, float lowDb, float midDb, float highDb, float fs) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##viztone", size, a, b);
    const float mid = (a.y + b.y) * 0.5f, half = size.y * 0.5f - 4.0f, pi = 3.14159265f;
    fs = std::max(8000.0f, fs);
    dl->AddLine(ImVec2(a.x + 3.0f, mid), ImVec2(b.x - 3.0f, mid), vis::kLine, 1.0f);
    struct Q { float b0, b1, b2, a1, a2; };
    auto norm = [](float b0, float b1, float b2, float a0, float a1, float a2) { return Q{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0}; };
    auto shelf = [&](float f0, float g, bool high) {
        const float A = std::pow(10.0f, g / 40.0f), w = 2.0f * pi * std::min(f0, fs * 0.45f) / fs, cs = std::cos(w), sn = std::sin(w);
        const float sa = 2.0f * std::sqrt(A) * (sn / 2.0f * std::sqrt(2.0f));
        return high ? norm(A * ((A + 1) + (A - 1) * cs + sa), -2 * A * ((A - 1) + (A + 1) * cs), A * ((A + 1) + (A - 1) * cs - sa), (A + 1) - (A - 1) * cs + sa, 2 * ((A - 1) - (A + 1) * cs), (A + 1) - (A - 1) * cs - sa)
                    : norm(A * ((A + 1) - (A - 1) * cs + sa), 2 * A * ((A - 1) - (A + 1) * cs), A * ((A + 1) - (A - 1) * cs - sa), (A + 1) + (A - 1) * cs + sa, -2 * ((A - 1) + (A + 1) * cs), (A + 1) + (A - 1) * cs - sa);
    };
    Q f[4];
    int nf = 0;
    if (on) {
        if (hpfHz > 21.0f) {
            const float w = 2.0f * pi * std::clamp(hpfHz, 20.0f, 400.0f) / fs, cs = std::cos(w), al = std::sin(w) / (2.0f * 0.70710678f);
            f[nf++] = norm((1 + cs) * 0.5f, -(1 + cs), (1 + cs) * 0.5f, 1 + al, -2 * cs, 1 - al);
        }
        f[nf++] = shelf(120.0f, lowDb, false);
        {
            const float A = std::pow(10.0f, midDb / 40.0f), w = 2.0f * pi * std::min(1500.0f, fs * 0.45f) / fs, cs = std::cos(w), al = std::sin(w) / (2.0f * 0.8f);
            f[nf++] = norm(1 + al * A, -2 * cs, 1 - al * A, 1 + al / A, -2 * cs, 1 - al / A);
        }
        f[nf++] = shelf(9000.0f, highDb, true);
    }
    constexpr int N = 60;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
        const float hz = 20.0f * std::pow(1000.0f, static_cast<float>(i) / N), w = 2.0f * pi * std::min(hz, fs * 0.49f) / fs;
        float m = 1.0f;
        for (int k = 0; k < nf; ++k) m *= detail::BiquadMag(f[k].b0, f[k].b1, f[k].b2, f[k].a1, f[k].a2, w);
        const float db = std::clamp(20.0f * std::log10(std::max(1e-5f, m)), -12.0f, 12.0f);
        pts[i] = ImVec2(a.x + 3.0f + (size.x - 6.0f) * i / N, mid - db / 12.0f * half);
    }
    if (on) for (int i = 0; i < N; ++i) {   // soft fill between the curve and 0 dB
        ImVec2 q[4] = {pts[i], pts[i + 1], ImVec2(pts[i + 1].x, mid), ImVec2(pts[i].x, mid)};
        if ((pts[i].y < mid) != (pts[i + 1].y < mid)) continue;   // a crossing would make a non-convex quad
        dl->AddConvexPolyFilled(q, 4, detail::Alpha(vis::kAccent, 36));
    }
    dl->AddPolyline(pts, N + 1, on ? vis::kAccent : vis::kLineHi, 0, 1.8f);
}

// ---- OUTPUT: the last ~90 ms of the whole mix (post-master ring the spectrum reads), the CEILING as red dashes; where the wave
// presses on the ceiling while the limiter works, it is drawn red.
inline void DrawOutputView(const AudioEngine& engine, ImVec2 size, float ceilingDb, bool limiterOn, float limGrDb) {
    ImVec2 a, b;
    ImDrawList* dl = detail::Well("##vizout", size, a, b);
    constexpr int N = 4096;
    static float buf[N];
    engine.CopyRecent(buf, N);
    const float mid = (a.y + b.y) * 0.5f, amp = size.y * 0.5f - 4.0f, ceil = std::pow(10.0f, std::clamp(ceilingDb, -24.0f, 0.0f) / 20.0f);
    for (float x = a.x + 3.0f; x < b.x - 3.0f; x += 6.0f) {
        dl->AddLine(ImVec2(x, mid - ceil * amp), ImVec2(std::min(x + 3.0f, b.x - 3.0f), mid - ceil * amp), detail::Alpha(vis::kRed, 200), 1.0f);
        dl->AddLine(ImVec2(x, mid + ceil * amp), ImVec2(std::min(x + 3.0f, b.x - 3.0f), mid + ceil * amp), detail::Alpha(vis::kRed, 200), 1.0f);
    }
    const int cols = std::max(1, static_cast<int>(size.x - 6.0f)), per = N / cols;
    const bool limiting = limiterOn && limGrDb > 0.3f;
    for (int c = 0; c < cols; ++c) {
        float pk = 0.0f;
        for (int i = c * per, e = std::min(N, (c + 1) * per); i < e; ++i) pk = std::max(pk, std::fabs(buf[i]));
        const float v = std::min(pk, 1.0f), x = a.x + 3.0f + static_cast<float>(c);
        const bool hit = limiting && pk >= ceil * 0.94f;
        if (v * amp >= 0.5f) dl->AddRectFilled(ImVec2(x, mid - v * amp), ImVec2(x + 1.0f, mid + v * amp), hit ? vis::kRed : vis::kTeal);
    }
}

} // namespace t8::desktop::viz
