#pragma once
// Live pictures for the Launchkey knobs that only had a bar (mockup launchkey_live_pictures, 2026-12-07): each is drawn again from
// the knob's value every time it turns, like the filter curve. Area below the top line: rows kPicTop..kPicBottom. Sketches of what
// the sound does, not measurements. No AppState here (the values come in), so t8_selftest and the mockup tool can draw them.
#include "app/LaunchkeyBitmap.h"
#include "core/Euclid.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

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

// LENGTH: the track's loop as 4 rows of 16 steps (64 = the most), the steps it plays filled, the rest a dot.
inline void DrawLengthPic(Bitmap& bm, int len) {
    len = std::clamp(len, 1, 64);
    const int top = kPicTop + 2, cellW = kScreenW / 16, cellH = (kPicBottom - top + 1) / 4;
    for (int s = 0; s < 64; ++s) {
        const int x = (s % 16) * cellW, y = top + (s / 16) * cellH;
        if (s < len) bm.Fill(x + 1, y + 1, x + cellW - 2, y + cellH - 3);
        else bm.Set(x + cellW / 2, y + cellH / 2 - 1);
    }
}

// ---- The SAMPLES page (approved mockup launchkey_samples_pages, sem 2026-12-11) ----
// A short list (MODE: ONE-SHOT / SLICES / LOOP, DIRECTION: FWD / REV), the chosen entry drawn inverted.
inline void DrawListPic(Bitmap& bm, const std::vector<std::string>& items, int sel) {
    const int n = static_cast<int>(items.size());
    if (n <= 0) return;
    const int rowH = std::min(14, (kPicBottom - kPicTop + 1) / n), top = kPicTop + 1;
    for (int i = 0; i < n; ++i) {
        const int y = top + i * rowH;
        DrawText(bm, 4, y + (rowH - 7) / 2, items[static_cast<size_t>(i)]);
        if (i == sel) for (int yy = y; yy < y + rowH - 1 && yy <= kPicBottom; ++yy) for (int x = 0; x < kScreenW; ++x) bm.Put(x, yy, !bm.Get(x, yy));
    }
}
// SLICES: a made-up hit with the cuts as dotted lines (n equal parts; 0 = HITS: `marks` cuts where the hits are, drawn evenly here).
inline void DrawSlicesPic(Bitmap& bm, int n, int marks) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 2, W = kScreenW - 1;
    for (int x = 0; x <= W; ++x) { const int hh = static_cast<int>(std::lround(SampleAmp(x) * h)); bm.VLine(x, mid - hh, mid + hh); }
    const int parts = n > 0 ? n : std::max(1, marks);
    for (int i = 1; i < parts; ++i) {
        const int x = i * W / parts;
        for (int y = kPicTop; y <= kPicBottom; ++y) bm.Put(x, y, (y % 3) != 0);
    }
}
// FIT TO: the bars the played part lasts (OFF / AUTO in words).
inline void DrawFitPic(Bitmap& bm, int bars) {
    if (bars <= 0) { const std::string w = bars < 0 ? "OWN SPEED" : "AUTO"; DrawText(bm, (kScreenW - TextWidth(w)) / 2, (kPicTop + kPicBottom) / 2 - 3, w); return; }
    const int n = std::clamp(bars, 1, 16), gap = 3, w = (kScreenW - gap * (n - 1)) / n;
    for (int i = 0; i < n; ++i) { const int x = i * (w + gap); bm.Rect(x, kPicTop + 10, x + w - 1, kPicBottom - 10); for (int b = 1; b < 4; ++b) bm.VLine(x + b * w / 4, kPicTop + 14, kPicBottom - 14); }
}

// ---- More live pictures (sem 2026-12-10: every knob gets a picture) ----

// TUNE: the wave gets more cycles the higher the pitch (-24..+24 st = 1..7 cycles); the middle (0 st) dotted for reference.
inline void DrawPitchPic(Bitmap& bm, float norm) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    const float c = 1.0f + std::clamp(norm, 0.0f, 1.0f) * 6.0f;
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * std::sin(static_cast<float>(x) / (kScreenW - 1) * 4.0f * 2.0f * kPi / 2.0f); }, true);
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * std::sin(static_cast<float>(x) / (kScreenW - 1) * c * 2.0f * kPi); });
}
// DECAY (a drum's, FLT DECAY, the sampler's): a hit that dies away, longer the higher the knob; the end marked.
inline void DrawDecayPic(Bitmap& bm, float norm) {
    using namespace pic_detail;
    const int top = kPicTop + 2, bot = kPicBottom - 1, W = kScreenW - 1;
    bm.HLine(0, W, bot);
    const float len = 0.06f + std::clamp(norm, 0.0f, 1.0f) * 0.94f;   // of the screen width
    int px = 0, py = top;
    for (int x = 0; x <= W; ++x) {
        const float t = static_cast<float>(x) / W / len;
        const int y = static_cast<int>(std::lround(bot - (bot - top) * std::exp(-4.0f * t)));
        bm.Line(px, py, x, y); px = x; py = y;
    }
    const int ex = std::min(W, static_cast<int>(std::lround(len * W)));
    bm.VLine(ex, top, bot, 2);
}
// KEY / SCALE / a sample's KEY: one octave of a keyboard; `mask` bit n = note n (C = 0) gets a dot, `mark` (or -1) is filled.
inline void DrawKeysPic(Bitmap& bm, unsigned mask, int mark) {
    static const int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int kBlackAfter[5] = {0, 1, 3, 4, 5};   // a black key sits after these white keys
    static const int kBlackNote[5] = {1, 3, 6, 8, 10};
    const int x0 = 8, kw = 16, top = kPicTop + 2, bot = kPicBottom - 1, bh = (bot - top) * 6 / 10;
    for (int w = 0; w < 7; ++w) {
        const int x = x0 + w * kw, n = kWhite[w];
        bm.Rect(x, top, x + kw, bot);
        if (n == mark) bm.Fill(x + 3, bot - 12, x + kw - 3, bot - 3);
        else if (mask & (1u << n)) { bm.Fill(x + 6, bot - 8, x + kw - 6, bot - 5); }
    }
    for (int b = 0; b < 5; ++b) {   // a black key: an outline over the white keys (lit pixels are white on the screen)
        const int cx = x0 + (kBlackAfter[b] + 1) * kw, n = kBlackNote[b];
        for (int y = top + 1; y < top + bh; ++y) for (int x = cx - 4; x <= cx + 4; ++x) bm.Unset(x, y);
        bm.Rect(cx - 4, top, cx + 4, top + bh);
        if (n == mark) bm.Fill(cx - 2, top + bh - 9, cx + 2, top + bh - 3);
        else if (mask & (1u << n)) bm.Fill(cx - 1, top + bh - 6, cx + 1, top + bh - 4);
    }
}
// BPM: the beats as hits over the screen width (3 s), closer together the faster.
inline void DrawBpmPic(Bitmap& bm, float bpm) {
    const int top = kPicTop + 3, bot = kPicBottom - 1, W = kScreenW - 1;
    bm.HLine(0, W, bot);
    const float gap = std::max(4.0f, W * 60.0f / (std::max(20.0f, bpm) * 3.0f));
    int beat = 0;
    for (float x = 2.0f; x <= W; x += gap, ++beat) {
        const int xi = static_cast<int>(std::lround(x));
        const int h = beat % 4 == 0 ? bot - top : (bot - top) * 6 / 10;
        bm.VLine(xi, bot - h, bot); bm.VLine(xi + 1, bot - h, bot);
    }
}
// SWING: 16 steps; every second one moves later as SWING grows (0..75 %); the straight places dotted.
inline void DrawSwingPic(Bitmap& bm, float swing) {
    const int top = kPicTop + 6, bot = kPicBottom - 4, step = 8, x0 = 2;
    const float sw = std::clamp(swing, 0.0f, 0.75f);
    for (int i = 0; i < 16; ++i) {
        const int straight = x0 + i * step;
        const bool off = i % 2 == 1;
        const int x = off ? straight + static_cast<int>(std::lround(sw * step)) : straight;
        if (off) bm.VLine(straight, top, bot, 1);
        bm.Fill(x, off ? top + 10 : top, x + 2, bot);
    }
}
// NOISE: noise dots over the screen, as dense as the knob (a fixed pattern, the same each time).
inline void DrawNoisePic(Bitmap& bm, float norm) {
    const float d = std::clamp(norm, 0.0f, 1.0f);
    unsigned r = 12345u;
    for (int y = kPicTop + 1; y <= kPicBottom; ++y)
        for (int x = 0; x < kScreenW; ++x) { r = r * 1103515245u + 12345u; if (((r >> 16) & 0x3FF) < static_cast<unsigned>(d * 420.0f)) bm.Set(x, y); }
}
// UNISON: as many waves stacked as voices (1..`max`), each a little out of tune.
inline void DrawUnisonPic(Bitmap& bm, int voices) {
    using namespace pic_detail;
    voices = std::clamp(voices, 1, 8);
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    for (int v = 0; v < voices; ++v) {
        const float det = (v - (voices - 1) * 0.5f) * 0.35f;
        Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * std::sin(static_cast<float>(x) / (kScreenW - 1) * (3.0f + det * 0.3f) * 2.0f * kPi + det); }, v != 0);
    }
}
// WT POS: one cycle that morphs sine -> triangle -> saw -> square as the knob goes up (a sketch of a wavetable).
inline void DrawMorphPic(Bitmap& bm, float norm) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    const float m = std::clamp(norm, 0.0f, 1.0f) * 3.0f;
    auto shape = [](int s, float f) {
        switch (s) {
            case 0: return std::sin(f * 2.0f * kPi);
            case 1: return f < 0.25f ? 4.0f * f : f < 0.75f ? 2.0f - 4.0f * f : 4.0f * f - 4.0f;
            case 2: return 1.0f - 2.0f * f;
            default: return f < 0.5f ? 1.0f : -1.0f;
        }
    };
    const int a = std::min(2, static_cast<int>(m));
    const float t = m - a;
    DottedH(bm, mid, 4);
    Wave(bm, 0, kScreenW - 1, [&](int x) {
        const float ph = static_cast<float>(x) / (kScreenW - 1) * 2.0f, f = ph - std::floor(ph);
        return mid - h * ((1.0f - t) * shape(a, f) + t * shape(a + 1, f));
    });
}
// FM RANGE: a sine bent by another one; more range = a wilder wave.
inline void DrawFmPic(Bitmap& bm, float norm) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    const float idx = std::clamp(norm, 0.0f, 1.0f) * 6.0f;
    Wave(bm, 0, kScreenW - 1, [&](int x) {
        const float p = static_cast<float>(x) / (kScreenW - 1) * 2.0f * kPi * 2.0f;
        return mid - h * std::sin(p + idx * std::sin(p * 2.0f));
    });
}
// GLIDE: a note sliding up to the next one; the slide takes longer the higher the knob.
inline void DrawGlidePic(Bitmap& bm, float norm) {
    const int lo = kPicBottom - 8, hi = kPicTop + 8, x0 = 20, W = kScreenW - 1;
    const int x1 = x0 + 2 + static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * 80.0f));
    bm.HLine(0, x0, lo); bm.HLine(0, x0, lo - 1);
    bm.Line(x0, lo, x1, hi); bm.Line(x0, lo - 1, x1, hi - 1);
    bm.HLine(x1, W, hi); bm.HLine(x1, W, hi - 1);
    bm.VLine(x0, kPicTop, kPicBottom, 2); bm.VLine(x1, kPicTop, kPicBottom, 2);
}
// SUB: the wave and one an octave below it, as loud as the knob.
inline void DrawSubPic(Bitmap& bm, float norm) {
    using namespace pic_detail;
    const int mid = Mid(), h = (kPicBottom - kPicTop) / 2 - 3;
    const float a = std::clamp(norm, 0.0f, 1.0f);
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * 0.6f * std::sin(static_cast<float>(x) / (kScreenW - 1) * 4.0f * 2.0f * kPi); }, true);
    Wave(bm, 0, kScreenW - 1, [&](int x) { return mid - h * a * std::sin(static_cast<float>(x) / (kScreenW - 1) * 2.0f * 2.0f * kPi); });
}
// FLT ENV: the filter opening with each note and closing again: the curve as tall as the amount, over a dotted floor.
inline void DrawEnvAmtPic(Bitmap& bm, float norm) {
    const int bot = kPicBottom - 2, W = kScreenW - 1, span = kPicBottom - kPicTop - 6;
    pic_detail::DottedH(bm, bot, 4);
    const float a = std::clamp(norm, 0.0f, 1.0f);
    for (int n = 0; n < 2; ++n) {   // two notes
        const int x0 = 4 + n * 62;
        int px = x0, py = bot;
        for (int x = x0; x < x0 + 58 && x <= W; ++x) {
            const float t = static_cast<float>(x - x0);
            const float env = t < 4.0f ? t / 4.0f : std::exp(-(t - 4.0f) / 14.0f);
            const int y = static_cast<int>(std::lround(bot - span * a * env));
            bm.Line(px, py, x, y); px = x; py = y;
        }
    }
}
// PRE-DELAY: the dry hit, a gap as long as the pre-delay, then the reverb's tail.
inline void DrawPreDelayPic(Bitmap& bm, float norm) {
    const int top = kPicTop + 2, bot = kPicBottom - 1, W = kScreenW - 1;
    bm.HLine(0, W, bot);
    bm.Fill(2, top, 4, bot);   // the dry hit
    const int gx = 8 + static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * 50.0f));
    for (int x = 6; x < gx; x += 3) bm.Set(x, top + 4);
    for (int x = gx; x <= W; x += 2) {
        const int h = static_cast<int>(std::lround((bot - top - 8) * std::exp(-static_cast<float>(x - gx) / 30.0f)));
        bm.VLine(x, bot - h, bot);
    }
}
// DELAY TIME: the hit and its echoes, as far apart as the division (`norm` 0 = shortest .. 1 = longest).
inline void DrawDelayTimePic(Bitmap& bm, float norm) {
    const int top = kPicTop + 2, bot = kPicBottom - 1, W = kScreenW - 1;
    bm.HLine(0, W, bot);
    const int gap = 8 + static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * 50.0f));
    int h = bot - top;
    for (int x = 2; x <= W && h > 2; x += gap, h = h * 2 / 3) bm.Fill(x, bot - h, x + 2, bot);
}

// The SAMPLES browser (approved mockup launchkey_samples): the title line, 4 rows (the selected one inverted, a small square = a
// favourite), the selected file's wave in the bottom rows (`peaks` = lo / hi pairs, -1..1; empty = not in memory: a flat line).
inline void DrawBrowserPic(Bitmap& bm, const std::string& title, const std::string& where, const std::vector<std::string>& rows,
                           const std::vector<bool>& fav, int sel, const std::vector<float>& peaks) {
    bm.Clear();
    DrawHeader(bm, title, where);
    for (int r = 0; r < static_cast<int>(rows.size()) && r < 4; ++r) {
        const int y = 10 + r * 9;
        Bitmap row;
        DrawText(row, 8, 0, rows[static_cast<size_t>(r)].substr(0, 20));
        if (r < static_cast<int>(fav.size()) && fav[static_cast<size_t>(r)]) row.Fill(2, 2, 4, 4);
        const bool on = r == sel;
        if (on) bm.Fill(0, y - 1, kScreenW - 1, y + 7);
        for (int yy = 0; yy < 7; ++yy) for (int x = 0; x < kScreenW; ++x) if (row.Get(x, yy)) { if (on) bm.Unset(x, y + yy); else bm.Set(x, y + yy); }
    }
    if (rows.empty()) DrawText(bm, 8, 24, "NO FILES HERE");
    const int top = 49, bot = 63, mid = (top + bot) / 2, h = (bot - top) / 2;
    const int cols = static_cast<int>(peaks.size()) / 2;
    if (cols <= 0) { bm.HLine(0, kScreenW - 1, mid); return; }
    for (int x = 0; x < kScreenW; ++x) {
        const int c = std::min(cols - 1, x * cols / kScreenW);
        const float lo = std::clamp(peaks[static_cast<size_t>(c) * 2], -1.0f, 1.0f), hi = std::clamp(peaks[static_cast<size_t>(c) * 2 + 1], -1.0f, 1.0f);
        bm.VLine(x, mid - static_cast<int>(std::lround(hi * h)), mid - static_cast<int>(std::lround(lo * h)));
    }
}

} // namespace t8::lk
