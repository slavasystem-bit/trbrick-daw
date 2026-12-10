#pragma once
// Launchkey Mini MK4, part 3: pictures on the 128 x 64 screen while a knob turns (mockup launchkey_oled, option C, approved by the
// person on 2026-12-06): the filter curve for FILTER / RESO, the envelope shape for ATTACK .. RELEASE (the turned part thicker),
// a level bar for REVERB / DELAY. The knob's name and value stay on the top line in a small 5 x 7 font.
//
// Protocol (Novation's Launchkey MK4 programmer's reference v2, "bitmap"): F0 00 20 29 02 13 09 <target> <1216 bytes> F7, target
// 20h (stationary) or 21h (global temporary); 64 rows of 19 bytes, each byte carries 7 pixels, its highest bit (bit 6) is the
// leftmost one, the last byte of a row has 5 unused bits. The reference prints the last byte as "7Fh"; the end of a SysEx message
// is F7h (also what the open-source launchkey-sdk sends), so F7 it is. Not yet checked against a real device.
//
// Everything here is plain drawing into a small array: no locks, no threads; the caller reads the values under the scene lock.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "core/TrackEq.h"

namespace t8::lk {

constexpr int kScreenW = 128, kScreenH = 64;
constexpr int kBitmapRowBytes = 19, kBitmapBytes = kBitmapRowBytes * kScreenH;   // 1216

class Bitmap {
public:
    void Clear() { px_.fill(0); }
    void Set(int x, int y) { if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) px_[static_cast<size_t>(y * kScreenW + x)] = 1; }
    void Unset(int x, int y) { if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) px_[static_cast<size_t>(y * kScreenW + x)] = 0; }
    bool Get(int x, int y) const { return x >= 0 && x < kScreenW && y >= 0 && y < kScreenH && px_[static_cast<size_t>(y * kScreenW + x)] != 0; }
    void HLine(int x0, int x1, int y) { if (x0 > x1) std::swap(x0, x1); for (int x = x0; x <= x1; ++x) Set(x, y); }
    void VLine(int x, int y0, int y1, int dotted = 0) { if (y0 > y1) std::swap(y0, y1); for (int y = y0; y <= y1; ++y) if (!dotted || ((y - y0) % (dotted * 2)) < dotted) Set(x, y); }
    void Line(int x0, int y0, int x1, int y1) {   // Bresenham
        const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (int guard = 0; guard < 4 * (kScreenW + kScreenH); ++guard) {
            Set(x0, y0);
            if (x0 == x1 && y0 == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    void Rect(int x0, int y0, int x1, int y1) { HLine(x0, x1, y0); HLine(x0, x1, y1); VLine(x0, y0, y1); VLine(x1, y0, y1); }
    void Fill(int x0, int y0, int x1, int y1) { for (int y = y0; y <= y1; ++y) HLine(x0, x1, y); }
    void Put(int x, int y, bool on) { if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) px_[static_cast<size_t>(y * kScreenW + x)] = on ? 1 : 0; }
    void Invert() { for (uint8_t& p : px_) p = p ? 0 : 1; }
    int Count() const { int n = 0; for (uint8_t p : px_) n += p; return n; }

    // The 1216 data bytes of the bitmap message.
    std::vector<uint8_t> Pack() const {
        std::vector<uint8_t> out(static_cast<size_t>(kBitmapBytes), 0);
        for (int y = 0; y < kScreenH; ++y)
            for (int x = 0; x < kScreenW; ++x)
                if (Get(x, y)) out[static_cast<size_t>(y * kBitmapRowBytes + x / 7)] |= static_cast<uint8_t>(1u << (6 - x % 7));
        return out;
    }

private:
    std::array<uint8_t, kScreenW * kScreenH> px_{};
};

// The bitmap message for target 20h / 21h (other targets: nothing, the Launchkey ignores them).
inline std::vector<uint8_t> BitmapMessage(int target, const Bitmap& bm) {
    std::vector<uint8_t> b = {0xF0, 0x00, 0x20, 0x29, 0x02, 0x13, 0x09, static_cast<uint8_t>(target & 0x7F)};
    if (target != 0x20 && target != 0x21) return {};
    const std::vector<uint8_t> data = bm.Pack();
    b.insert(b.end(), data.begin(), data.end());
    b.push_back(0xF7);
    return b;
}

// ---- a 5 x 7 font: digits, capitals and a few signs; each row's 5 low bits, bit 4 = the leftmost pixel ----
inline const uint8_t* Glyph(char c) {
    static const uint8_t kDigits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}};
    static const uint8_t kLetters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
        {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}};
    static const uint8_t kSpace[7] = {0}, kPct[7] = {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03}, kPlus[7] = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00},
        kMinus[7] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}, kDot[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
        kSlash[7] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00}, kColon[7] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},
        kAsk[7] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04};
    if (c >= '0' && c <= '9') return kDigits[c - '0'];
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return kLetters[c - 'A'];
    switch (c) {
        case ' ': return kSpace; case '%': return kPct; case '+': return kPlus; case '-': return kMinus;
        case '.': return kDot; case '/': return kSlash; case ':': return kColon; default: return kAsk;
    }
}
constexpr int kCharW = 6;   // 5 pixels and a gap
inline int TextWidth(const std::string& s) { return s.empty() ? 0 : static_cast<int>(s.size()) * kCharW - 1; }
inline void DrawText(Bitmap& bm, int x, int y, const std::string& s) {
    for (char c : s) {
        const uint8_t* g = Glyph(c);
        for (int r = 0; r < 7; ++r) for (int col = 0; col < 5; ++col) if (g[r] & (0x10 >> col)) bm.Set(x + col, y + r);
        x += kCharW;
    }
}
// The top line: the knob's name on the left, its value on the right (cut to fit: 21 characters in all).
inline void DrawHeader(Bitmap& bm, const std::string& name, const std::string& value) {
    std::string v = value.substr(0, 14);
    const int room = 21 - static_cast<int>(v.size()) - 1;
    DrawText(bm, 0, 0, name.substr(0, static_cast<size_t>(std::max(room, 0))));
    DrawText(bm, kScreenW - TextWidth(v), 0, v);
}

// ---- the pictures (area below the top line: rows 12..63) ----
constexpr int kPicTop = 12, kPicBottom = 63;

enum class FilterShape { Low12, Low24, High12, Open };
// The filter's response: frequency 20 Hz .. 20 kHz across, +18 dB .. -42 dB down; the cutoff as a dotted line, the resonance as the
// bump. A sketch of the shape (a textbook 2-pole response, 4-pole = its square), not a measurement of the synth's own filter.
inline void DrawFilter(Bitmap& bm, float cutoffHz, float reso, FilterShape shape) {
    const float top = static_cast<float>(kPicTop), span = static_cast<float>(kPicBottom - kPicTop);
    auto yOf = [&](float db) { return static_cast<int>(std::lround(top + (18.0f - std::clamp(db, -42.0f, 18.0f)) / 60.0f * span)); };
    const int zero = yOf(0.0f);
    for (int x = 0; x < kScreenW; x += 4) bm.Set(x, zero);   // the 0 dB line, dotted
    const float q = 0.707f / std::max(0.06f, 1.0f - 0.95f * std::clamp(reso, 0.0f, 0.99f));
    const float fc = std::clamp(cutoffHz, 20.0f, 20000.0f);
    int px = -1, py = 0;
    for (int x = 0; x < kScreenW; ++x) {
        const float f = 20.0f * std::pow(1000.0f, static_cast<float>(x) / (kScreenW - 1));
        float db = 0.0f;
        if (shape != FilterShape::Open) {
            const float w = f / fc, w2 = w * w;
            const float den = (1.0f - w2) * (1.0f - w2) + (w / q) * (w / q);
            float mag2 = (shape == FilterShape::High12 ? w2 * w2 : 1.0f) / std::max(den, 1e-9f);
            if (shape == FilterShape::Low24) mag2 *= mag2;
            db = 10.0f * std::log10(std::max(mag2, 1e-9f));
        }
        const int y = yOf(db);
        if (px >= 0) bm.Line(px, py, x, y);
        px = x; py = y;
    }
    if (shape != FilterShape::Open) {
        const int cx = static_cast<int>(std::lround(std::log(fc / 20.0f) / std::log(1000.0f) * (kScreenW - 1)));
        bm.VLine(cx, kPicTop, kPicBottom, 2);
    }
}

// The envelope: attack, decay, sustain (a fixed-width hold; all four at most 127 pixels), release; each time is given as its knob position 0..1, so the picture
// moves the way the knob does. `thick` = 0..3 for ATTACK .. RELEASE: that part is drawn twice as thick; -1 = none.
inline void DrawAdsr(Bitmap& bm, float attackN, float decayN, float sustain, float releaseN, int thick) {
    const int floorY = kPicBottom - 1, peakY = kPicTop + 2;
    auto w = [](float n) { return 3 + static_cast<int>(std::lround(std::clamp(n, 0.0f, 1.0f) * 32.0f)); };
    const int x0 = 2, x1 = x0 + w(attackN), x2 = x1 + w(decayN), x3 = x2 + 20, x4 = x3 + w(releaseN);
    const int sy = static_cast<int>(std::lround(floorY - std::clamp(sustain, 0.0f, 1.0f) * (floorY - peakY)));
    const int seg[4][4] = {{x0, floorY, x1, peakY}, {x1, peakY, x2, sy}, {x2, sy, x3, sy}, {x3, sy, x4, floorY}};
    bm.HLine(0, kScreenW - 1, floorY + 1);   // the ground
    for (int i = 0; i < 4; ++i) {
        bm.Line(seg[i][0], seg[i][1], seg[i][2], seg[i][3]);
        if (i == thick) { bm.Line(seg[i][0], seg[i][1] - 1, seg[i][2], seg[i][3] - 1); bm.Line(seg[i][0] + 1, seg[i][1], seg[i][2] + 1, seg[i][3]); }
    }
    for (int x : {x1, x2, x3}) bm.VLine(x, peakY, floorY, 1);   // where the parts meet, dotted
}

// A level bar (REVERB / DELAY send): a frame, filled to `level` 0..1, ticks at a quarter, half and three quarters.
inline void DrawBar(Bitmap& bm, float level) {
    const int l = 4, r = kScreenW - 5, t = 28, b = 50;
    bm.Rect(l, t, r, b);
    const int fill = l + 2 + static_cast<int>(std::lround(std::clamp(level, 0.0f, 1.0f) * (r - l - 4)));
    if (level > 0.0f) bm.Fill(l + 2, t + 2, fill, b - 2);
    for (int i = 1; i < 4; ++i) { const int x = l + (r - l) * i / 4; bm.VLine(x, b + 2, b + 5); }
}

// The channel EQ's response (TrackEq.h, the curve the CHANNEL row draws): 20 Hz .. 20 kHz across, +18 dB .. -18 dB down, the 0 dB
// line dotted; `band` 0..3 = LOW CUT, LOW, MID, HIGH: its frequency as a dotted line (the band the turned knob belongs to).
inline void DrawEq(Bitmap& bm, const TrackEqParams& p, int band) {
    const float top = static_cast<float>(kPicTop), span = static_cast<float>(kPicBottom - kPicTop);
    auto yOf = [&](double db) { return static_cast<int>(std::lround(top + (18.0f - std::clamp(static_cast<float>(db), -18.0f, 18.0f)) / 36.0f * span)); };
    auto xOf = [](float hz) { return static_cast<int>(std::lround(std::log(std::clamp(hz, 20.0f, 20000.0f) / 20.0f) / std::log(1000.0f) * (kScreenW - 1))); };
    const int zero = yOf(0.0);
    for (int x = 0; x < kScreenW; x += 4) bm.Set(x, zero);
    int px = -1, py = 0;
    for (int x = 0; x < kScreenW; ++x) {
        const double f = 20.0 * std::pow(1000.0, static_cast<double>(x) / (kScreenW - 1));
        const int y = yOf(TrackEqResponseDb(p, 48000.0, f));
        if (px >= 0) bm.Line(px, py, x, y);
        px = x; py = y;
    }
    const float hz = band == 0 ? p.hpfHz : band == 1 ? p.lowHz : band == 2 ? p.midHz : p.highHz;
    if (band >= 0 && !(band == 0 && !p.HpfOn())) bm.VLine(xOf(hz), kPicTop, kPicBottom, 2);
}

} // namespace t8::lk
