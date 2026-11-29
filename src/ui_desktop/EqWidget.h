#pragma once
// C3 part 3: THE channel EQ picture. One drawing and one set of gestures for every place that shows a track's four-band EQ
// (the CHANNEL tab of the instrument block, MIX LAB > CHANNEL): the response curve on a log 20 Hz - 20 kHz axis, four coloured
// dots (red = low cut, teal = low shelf, orange = mid bell, blue = high shelf), drag a dot = frequency (left / right) and gain
// (up / down), mouse wheel on the mid dot = its width (Q), double-click a dot = that band off / flat.
// The widget only DRAWS and REPORTS what the mouse asks for (EqGesture); the caller applies it to its own copy of the values
// (the edited scene through SetChannelValue, or MIX LAB's analysed scene with A / B), and decides about Undo.
// An optional backdrop is drawn under the grid (MIX LAB: the instrument's spectrum and the overlap zones).
#include "imgui.h"
#include "Visual.h"
#include "InfoLine.h"
#include "core/TrackEq.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

namespace t8::desktop {

// Where things are inside the picture (handed to the backdrop so it lines up with the curve).
struct EqGeom {
    ImVec2 p0, p1;   // the picture's corners (screen)
    float Fx(float hz) const {
        const float lo = std::log10(20.0f), span = std::log10(20000.0f) - lo;
        return p0.x + (std::log10(std::clamp(hz, 20.0f, 20000.0f)) - lo) / span * (p1.x - p0.x);
    }
    float Gy(float db) const {
        const float h = p1.y - p0.y;
        return p0.y + h * 0.5f - std::clamp(db, kEqMinDb, kEqMaxDb) / kEqMaxDb * (h * 0.5f - 4.0f);
    }
    float HzAt(float x) const {
        const float lo = std::log10(20.0f), span = std::log10(20000.0f) - lo;
        return std::pow(10.0f, lo + span * std::clamp((x - p0.x) / (p1.x - p0.x), 0.0f, 1.0f));
    }
    float DbAt(float y) const {
        const float h = p1.y - p0.y;
        return std::clamp((p0.y + h * 0.5f - y) / (h * 0.5f - 4.0f) * kEqMaxDb, kEqMinDb, kEqMaxDb);
    }
};

// What the mouse asked for this frame. At most one of drag / flatten / qMul is set.
struct EqGesture {
    bool begin = false;      // a drag on a dot started (push one Undo step now)
    bool end = false;        // the drag ended (MIX LAB listens again)
    int node = -1;           // the dot dragged / flattened (0 low cut, 1 low shelf, 2 mid bell, 3 high shelf)
    bool drag = false;       // node goes to hz (+ db for 1..3), already kept in the band's range
    float hz = 0.0f, db = 0.0f;
    bool flatten = false;    // double-click: node off (low cut) / flat (the others)
    float qMul = 1.0f;       // != 1: multiply the mid bell's Q (mouse wheel on the mid dot), keep it in 0.3..6
};

inline constexpr ImU32 kEqNodeCol[4] = {IM_COL32(240, 110, 110, 255), IM_COL32(95, 220, 200, 255), IM_COL32(242, 163, 61, 255), IM_COL32(150, 170, 255, 255)};
inline const char* const kEqNodeName[4] = {"LOW CUT", "LOW SHELF", "MID BELL", "HIGH SHELF"};

inline std::string EqHzText(float hz) {
    char b[24];
    if (hz >= 1000.0f) std::snprintf(b, sizeof b, "%.1fk", static_cast<double>(hz / 1000.0f)); else std::snprintf(b, sizeof b, "%.0f", static_cast<double>(hz));
    return b;
}

// The picture. `drag` is the caller's state (the dot being dragged, -1 = none). `who` names the instrument in the info line.
inline EqGesture EqCurve(const char* id, ImVec2 size, const TrackEqParams& ep, double sampleRate, int* drag, const char* who,
                         const std::function<void(ImDrawList*, const EqGeom&)>& backdrop = nullptr) {
    EqGesture g;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    EqGeom geo;
    geo.p0 = ImGui::GetCursorScreenPos();
    geo.p1 = ImVec2(geo.p0.x + size.x, geo.p0.y + size.y);
    ImGui::InvisibleButton(id, size);
    const bool hov = ImGui::IsItemHovered();
    const ImVec2 p0 = geo.p0, p1 = geo.p1;
    const bool big = size.x >= 380.0f;   // MIX LAB: every frequency label, in the normal font

    dl->AddRectFilled(p0, p1, vis::kInset, 4.0f);
    if (backdrop) { dl->PushClipRect(p0, p1, true); backdrop(dl, geo); dl->PopClipRect(); }
    for (float f : {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f})
        dl->AddLine(ImVec2(geo.Fx(f), p0.y + 1), ImVec2(geo.Fx(f), p1.y - 1), (f == 100.0f || f == 1000.0f || f == 10000.0f) ? IM_COL32(255, 255, 255, 26) : IM_COL32(255, 255, 255, 12), 1.0f);
    for (float d : {-10.0f, 10.0f}) dl->AddLine(ImVec2(p0.x + 1, geo.Gy(d)), ImVec2(p1.x - 1, geo.Gy(d)), IM_COL32(255, 255, 255, 12), 1.0f);
    dl->AddLine(ImVec2(p0.x + 1, geo.Gy(0)), ImVec2(p1.x - 1, geo.Gy(0)), vis::kLineHi, 1.0f);
    const float fs = big ? ImGui::GetFontSize() : 10.0f;
    dl->AddText(nullptr, fs, ImVec2(p0.x + 3, p0.y + 1), vis::kTextDim, "+15 dB");
    static const float kAllHz[8] = {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f};
    for (float f : kAllHz) {
        if (!big && f != 100.0f && f != 1000.0f && f != 10000.0f) continue;
        const std::string l = EqHzText(f);
        dl->AddText(nullptr, fs, ImVec2(geo.Fx(f) + 2.0f, p1.y - fs - 2.0f), IM_COL32(120, 124, 140, 255), l.c_str());
    }

    const double sr = std::max(8000.0, sampleRate);
    {
        ImVec2 pts[121];
        for (int i = 0; i <= 120; ++i) {
            const float x = p0.x + size.x * static_cast<float>(i) / 120.0f;
            pts[i] = ImVec2(x, geo.Gy(static_cast<float>(TrackEqResponseDb(ep, sr, geo.HzAt(x)))));
        }
        dl->PushClipRect(p0, p1, true);
        dl->AddPolyline(pts, 121, ep.Flat() ? vis::kTextDim : vis::kAccent, ImDrawFlags_None, 2.0f);
        dl->PopClipRect();
    }

    const float nodeHz[4] = {ep.hpfHz, ep.lowHz, ep.midHz, ep.highHz};
    const bool nodeOn[4] = {ep.HpfOn(), ep.lowDb != 0.0f, ep.midDb != 0.0f, ep.highDb != 0.0f};
    ImVec2 npos[4];
    for (int n = 0; n < 4; ++n) {
        npos[n] = ImVec2(geo.Fx(nodeHz[n]), geo.Gy(static_cast<float>(TrackEqResponseDb(ep, sr, nodeHz[n]))));
        if (n == 0 && !nodeOn[0]) npos[0] = ImVec2(geo.Fx(20.0f) + 6.0f, geo.Gy(0));
        if (n != 0 && !nodeOn[n]) npos[n].y = geo.Gy(0);
    }
    const ImVec2 mp = ImGui::GetIO().MousePos;
    auto nearest = [&]() {
        int best = 0; float bd = 1e9f;
        for (int n = 0; n < 4; ++n) { const float d = std::fabs(mp.x - npos[n].x) + 0.35f * std::fabs(mp.y - npos[n].y); if (d < bd) { bd = d; best = n; } }
        return best;
    };
    const int hoverNode = hov ? nearest() : -1;
    for (int n = 0; n < 4; ++n) {
        const float r = (n == hoverNode || n == *drag) ? 6.0f : 4.5f;
        if (nodeOn[n]) dl->AddCircleFilled(npos[n], r, kEqNodeCol[n]); else dl->AddCircle(npos[n], r, kEqNodeCol[n], 0, 1.5f);
    }

    if (hov && ImGui::IsMouseDoubleClicked(0)) {           // double-click: that band off / flat
        g.flatten = true; g.node = nearest(); *drag = -1;
    } else if (ImGui::IsItemActivated()) {
        *drag = nearest(); g.begin = true; g.node = *drag;
    } else if (ImGui::IsItemActive() && *drag >= 0) {
        const float f = geo.HzAt(mp.x);
        const float db = std::round(geo.DbAt(mp.y) * 2.0f) / 2.0f;
        g.drag = true; g.node = *drag; g.db = db;
        switch (*drag) {
            case 0: g.hz = f < 22.0f ? 20.0f : std::clamp(f, 20.0f, 500.0f); g.db = 0.0f; break;
            case 1: g.hz = std::clamp(f, 30.0f, 500.0f); break;
            case 2: g.hz = std::clamp(f, 80.0f, 10000.0f); break;
            default: g.hz = std::clamp(f, 1500.0f, 16000.0f); break;
        }
    }
    if (ImGui::IsItemDeactivated() && *drag >= 0) { g.end = true; *drag = -1; }
    if (!ImGui::IsMouseDown(0) && *drag >= 0 && !ImGui::IsItemActive()) *drag = -1;
    if (hov && !g.drag && !g.flatten && hoverNode == 2 && ImGui::GetIO().MouseWheel != 0.0f)
        g.qMul = std::pow(1.12f, ImGui::GetIO().MouseWheel);

    if (hov && hoverNode >= 0) {
        const int n = hoverNode;
        if (n == 0) Hint("%s LOW CUT: %s Hz%s. Drag = move. Double-click = off.", who, EqHzText(ep.hpfHz).c_str(), ep.HpfOn() ? "" : " (off)");
        else {
            const float gdb = n == 1 ? ep.lowDb : n == 2 ? ep.midDb : ep.highDb;
            char q[24] = "";
            if (n == 2) std::snprintf(q, sizeof q, ", Q %.1f", static_cast<double>(ep.midQ));
            Hint("%s %s: %s Hz, %+.1f dB%s. Drag = frequency and gain. %sDouble-click = flat.", who, kEqNodeName[n], EqHzText(nodeHz[n]).c_str(),
                 static_cast<double>(gdb), q, n == 2 ? "Wheel = width. " : "");
        }
    }
    return g;
}

} // namespace t8::desktop
