#pragma once
// Live pictures for the Launchkey knobs that only had a bar (mockup launchkey_live_pictures, 2026-12-07): each is drawn again from
// the knob's value every time it turns, like the filter curve. Area below the top line: rows kPicTop..kPicBottom. Sketches of what
// the sound does, not measurements. No AppState here (the values come in), so t8_selftest and the mockup tool can draw them.
#include "app/LaunchkeyBitmap.h"
#include "core/Euclid.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace t8::lk {

namespace pic_detail {
constexpr float kPi = 3.14159265f;
inline int Mid() { return (kPicTop + kPicBottom) / 2; }
// A wave y(x) drawn as a joined line; `dotted` = every other pixel only.
template <class F> inline void Wave(Bitmap& bm, int x0, int x1, F y, bool dotted = false) {
    int px = -1, py = 0;
    for (int x = x0; x <= x1; ++x) {
        const int yy = static_cast<int>(std::lround(y(x)));
        if (dotted) { if (x % 3 == 0) bm.Set(x, yy); }
        else if (px >= 0) bm.Line(px, py, x, yy);
        else bm.Set(x, yy);
        px = x; py = yy;
    }
}
inline void DottedH(Bitmap& bm, int y, int step = 4) { for (int x = 0; x < kScreenW; x += step) bm.Set(x, y); }
inline void Circle(Bitmap& bm, int cx, int cy, int r, bool fill) {
    for (int y = -r; y <= r; ++y)
        for (int x = -r; x <= r; ++x) {
            const int d = x * x + y * y;
            if (fill ? d <= r * r : (d <= r * r && d >= (r - 1) * (r - 1))) bm.Set(cx + x, cy + y);
        }
}
// A fixed made-up sample (a hit that dies away), the same every time: for START / LENGTH / ATTACK.
inline float SampleAmp(int x) {
    const float t = static_cast<float>(x) / (kScreenW - 1);
    const float n = std::sin(static_cast<float>(x) * 2.3f) * 0.6f + std::sin(static_cast<float>(x) * 0.77f) * 0.4f;
    return std::fabs(n) * std::exp(-3.0f * t) * 0.9f + 0.05f;
}
} // namespace pic_detail

// LEVEL: a wave as loud as the knob; full scale dotted.
inline void DrawLevelPic(Bitmap& bm, float level) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2;
    DottedH(bm, mid - h); DottedH(bm, mid + h); DottedH(bm, mid, 8);
    const float a = std::clamp(level, 0.0f, 1.0f) * h;
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - a * std::sin(static_cast<float>(x) / (kScreenW - 1) * 4.0f * kPi); });
}

// PAN: seen from above. Two speakers, the listener at the bottom, the sound (a filled dot) between L and R.
inline void DrawPanPic(Bitmap& bm, float pan) {
    using namespace pic_detail;
    const int cx = kScreenW / 2, hy = kPicBottom - 3;
    bm.Rect(4, kPicTop + 2, 13, kPicTop + 13); bm.Rect(kScreenW - 14, kPicTop + 2, kScreenW - 5, kPicTop + 13);   // speakers
    DrawText(bm, 6, kPicTop + 4, "L"); DrawText(bm, kScreenW - 12, kPicTop + 4, "R");
    Circle(bm, cx, hy, 4, false);   // the listener
    const float p = std::clamp(pan, -1.0f, 1.0f);
    for (int x = 18; x < kScreenW - 18; x += 3) bm.Set(x, kPicTop + 8);   // where the sound can be
    const int sx = static_cast<int>(std::lround(cx + p * (cx - 22)));
    Circle(bm, sx, kPicTop + 8, 4, true);
    bm.Line(cx, hy - 5, sx, kPicTop + 13);   // from the listener to the sound
}

// REVERB: the hit, then the room's tail; the tail as loud as the send.
inline void DrawReverbPic(Bitmap& bm, float send) {
    using namespace pic_detail;
    const int floorY = kPicBottom - 1, h = kPicBottom - kPicTop - 4;
    bm.HLine(0, kScreenW - 1, floorY + 1);
    bm.Fill(4, floorY - h, 6, floorY);   // the dry hit
    const float s = std::clamp(send, 0.0f, 1.0f);
    for (int x = 10; x < kScreenW; x += 2) {
        const float t = static_cast<float>(x - 10) / (kScreenW - 10);
        const float jitter = 0.6f + 0.4f * std::fabs(std::sin(static_cast<float>(x) * 1.7f));
        const int hh = static_cast<int>(std::lround(h * 0.8f * s * std::exp(-3.5f * t) * jitter));
        if (hh > 0) bm.VLine(x, floorY - hh, floorY);
    }
}

// DELAY: the hit, then its echoes, each quieter; the echoes as loud as the send.
inline void DrawDelayPic(Bitmap& bm, float send) {
    const int floorY = kPicBottom - 1, h = kPicBottom - kPicTop - 4;
    bm.HLine(0, kScreenW - 1, floorY + 1);
    bm.Fill(4, floorY - h, 7, floorY);
    const float s = std::clamp(send, 0.0f, 1.0f);
    float a = s * 0.85f;
    for (int x = 24; x < kScreenW - 3; x += 20, a *= 0.62f) {
        const int hh = static_cast<int>(std::lround(h * a));
        if (hh > 0) bm.Fill(x, floorY - hh, x + 3, floorY);
        else bm.Set(x + 1, floorY);
    }
}

// WIDTH: the listener at the bottom, the stereo picture as a fan: one line = mono, 100 % = a normal fan, 200 % = very wide.
inline void DrawWidthPic(Bitmap& bm, float width) {
    using namespace pic_detail;
    const int cx = kScreenW / 2, hy = kPicBottom - 2, len = kPicBottom - kPicTop - 4;
    Circle(bm, cx, hy, 3, false);
    const float ang = std::clamp(width, 0.0f, 2.0f) * 0.5f * 1.3f;   // half the fan, radians: 200 % = about 75 degrees each side
    auto end = [&](float t) { return std::pair<int, int>(static_cast<int>(std::lround(cx + std::sin(t) * 58.0f)), static_cast<int>(std::lround(hy - 4 - std::cos(t) * len))); };
    for (float t = -ang; t <= ang + 1e-4f; t += std::max(ang / 8.0f, 0.02f)) { const auto [x, y] = end(t); bm.Set(x, y); }   // the fan's edge, dotted
    for (float t : {-ang, ang}) { const auto [x, y] = end(t); bm.Line(cx, hy - 4, x, y); }
    if (ang < 0.03f) bm.Line(cx, hy - 4, cx, hy - 4 - len);
}

// SPREAD: the voices of the sound, side by side: together in the middle at 0, spread out at 100 %.
inline void DrawSpreadPic(Bitmap& bm, float spread) {
    const int cx = kScreenW / 2, floorY = kPicBottom - 1;
    bm.HLine(0, kScreenW - 1, floorY + 1);
    bm.VLine(cx, kPicTop, floorY, 2);
    const float s = std::clamp(spread, 0.0f, 1.0f);
    static const float kOff[6] = {-1.0f, -0.6f, -0.2f, 0.2f, 0.6f, 1.0f};
    static const int kH[6] = {30, 38, 46, 44, 36, 28};
    for (int i = 0; i < 6; ++i) {
        const int x = static_cast<int>(std::lround(cx + kOff[i] * s * 58.0f + kOff[i] * 3.0f));
        bm.Fill(x - 1, floorY - kH[i] * (kPicBottom - kPicTop) / 52, x, floorY);
    }
}

// DRIVE: one wave, clean (dotted) and driven (solid): more drive = flatter tops, like a clipped signal.
inline void DrawDrivePic(Bitmap& bm, float drive) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2;
    DottedH(bm, mid, 8);
    const float dr = std::clamp(drive, 0.0f, 1.0f), g = 1.0f + dr * dr * 12.0f;   // gentle at first, square at the top
    auto clean = [&](int x) { return std::sin(static_cast<float>(x) / (kScreenW - 1) * 2.0f * kPi); };
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * 0.8f * clean(x); }, true);
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * std::tanh(g * clean(x)) / std::tanh(g); });
}

// CHORUS: the wave and two copies of it, a little earlier and later: more chorus = the copies drift further apart.
inline void DrawChorusPic(Bitmap& bm, float amount) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    const float d = std::clamp(amount, 0.0f, 1.0f) * 0.9f;
    auto w = [&](int x, float ph) { return mid - h * std::sin(static_cast<float>(x) / (kScreenW - 1) * 3.0f * kPi + ph); };
    Wave(bm, 0, kScreenW - 1, [&](int x) { return w(x, 0.0f); });
    if (d > 0.01f) {
        Wave(bm, 0, kScreenW - 1, [&](int x) { return w(x, d); }, true);
        Wave(bm, 0, kScreenW - 1, [&](int x) { return w(x, -d); }, true);
    }
}

// AUTOPAN (PAN RATE / PAN DEPTH): where the sound is over two seconds, L at the top, R at the bottom; as many swings as RATE gives,
// as wide as DEPTH.
inline void DrawAutopanPic(Bitmap& bm, float rateHz, float depth) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2;
    DrawText(bm, 0, kPicTop, "L"); DrawText(bm, 0, kPicBottom - 6, "R");
    DottedH(bm, mid, 4);
    const float cycles = std::clamp(rateHz, 0.05f, 8.0f) * 2.0f, a = std::clamp(depth, 0.0f, 1.0f) * h;
    Wave(bm, 8, kScreenW - 1, [&](int x) { return mid - a * std::sin(static_cast<float>(x - 8) / (kScreenW - 9) * cycles * 2.0f * kPi); });
}

// LFO RATE / DEPTH: the LFO's wave, as many cycles as the rate knob gives (0..1 = 1..8 shown), as tall as the depth.
// `shape` = the LFO's wave (0 sine, 1 triangle, 2 saw, 3 square: Waveform / the sampler's LFO SHAPE, the same order).
inline void DrawLfoPic(Bitmap& bm, float rateN, float depthN, int shape = 0) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2;
    DottedH(bm, mid, 4);
    const float cycles = 1.0f + std::clamp(rateN, 0.0f, 1.0f) * 7.0f, a = std::clamp(depthN, 0.0f, 1.0f) * h;
    Wave(bm, 0, kScreenW - 1, [&](int x) {
        const float ph = static_cast<float>(x) / (kScreenW - 1) * cycles, f = ph - std::floor(ph);   // 0..1 within a cycle
        float v;
        switch (shape) {
            case 1: v = f < 0.25f ? 4.0f * f : f < 0.75f ? 2.0f - 4.0f * f : 4.0f * f - 4.0f; break;   // triangle
            case 2: v = 1.0f - 2.0f * f; break;                                                         // saw (down)
            case 3: v = f < 0.5f ? 1.0f : -1.0f; break;                                                 // square
            default: v = std::sin(f * 2.0f * kPi); break;
        }
        return mid - a * v;
    });
}

// The sample (START / LENGTH / ATTACK): a made-up hit across the screen; the part that plays solid, the rest dotted; ATTACK as a
// fade-in line over the start. `which` 0 = START, 1 = LENGTH, 2 = ATTACK (that edge drawn thicker).
inline void DrawSamplePic(Bitmap& bm, float start, float length, float attackN, int which) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2, W = kScreenW - 1;
    const int s = static_cast<int>(std::lround(std::clamp(start, 0.0f, 0.95f) * W));
    const int e = std::min(W, s + std::max(2, static_cast<int>(std::lround(std::clamp(length, 0.02f, 1.0f) * (W - s)))));
    const int a = s + static_cast<int>(std::lround(std::clamp(attackN, 0.0f, 1.0f) * (e - s)));
    for (int x = 0; x <= W; ++x) {
        float amp = SampleAmp(x) * h;
        const bool plays = x >= s && x <= e;
        if (plays && a > s && x < a) amp *= static_cast<float>(x - s) / static_cast<float>(a - s);   // the fade-in
        const int hh = static_cast<int>(std::lround(amp));
        if (plays) bm.VLine(x, mid - hh, mid + hh);
        else if (x % 2 == 0) { bm.Set(x, mid - hh); bm.Set(x, mid + hh); }
    }
    bm.VLine(s, kPicTop, kPicBottom, which == 0 ? 0 : 2);
    bm.VLine(e, kPicTop, kPicBottom, which == 1 ? 0 : 2);
    if (which == 0) bm.VLine(s + 1, kPicTop, kPicBottom);
    if (which == 1) bm.VLine(e - 1, kPicTop, kPicBottom);
    if (a > s) { bm.Line(s, mid + h, a, mid - h); if (which == 2) bm.Line(s + 1, mid + h, a + 1, mid - h); }
}

// EUCLID: the figure as a ring of `steps` dots, a hit filled, step 1 at the top (marked by a tick), going clockwise.
inline void DrawEuclidPic(Bitmap& bm, int hits, int steps, int rotate) {
    using namespace pic_detail;
    steps = std::clamp(steps, 1, 32);
    const std::vector<bool> fig = RotatePattern(EuclidPattern(std::clamp(hits, 0, steps), steps), rotate);
    const int cx = kScreenW / 2, cy = Mid() + 1, r = (kPicBottom - kPicTop) / 2 - 4;
    bm.VLine(cx, cy - r - 4, cy - r - 2);
    for (int s = 0; s < steps; ++s) {
        const float a = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(steps) - kPi / 2.0f;
        const int x = static_cast<int>(std::lround(cx + r * std::cos(a))), y = static_cast<int>(std::lround(cy + r * std::sin(a)));
        if (fig[static_cast<size_t>(s)]) Circle(bm, x, y, 2, true); else bm.Set(x, y);
    }
}

} // namespace t8::lk
