#pragma once
// E3: the touch layout's own on-screen keyboard. On the Pi the system keyboard (squeekboard) opens BEHIND the full-screen
// window (sem, 2026-12-16), so while a text field is being typed in (a project name, a search ...) the touch layout draws
// its own keyboard along the bottom edge, over everything (the foreground draw list, so it also sits over a modal dialog).
// Its taps are taken in main's event loop before ImGui sees them (HandleButton), so a tap on a key never counts as a click
// outside the dialog; the keys go to ImGui as typed characters, Backspace, Enter and Escape.
#include "imgui.h"
#include "ui_desktop/Visual.h"

namespace t8::desktop::touchkbd {

enum Special : int { kChar = 0, kBack, kShift, kSpace, kEnter, kEsc };
struct Key { const char* lo; const char* up; int special; float units; };

struct State {
    bool visible = false;
    bool shift = false;
    int pressedRow = -1, pressedCol = -1;
    double pressedAt = 0.0;
};
inline State& S() { static State s; return s; }

constexpr int kRows = 5;
inline const Key* Row(int r, int* n) {
    static const Key r0[] = {{"1","!",0,1},{"2","@",0,1},{"3","#",0,1},{"4","$",0,1},{"5","%",0,1},{"6","&",0,1},{"7","(",0,1},{"8",")",0,1},{"9","+",0,1},{"0","=",0,1},{"DEL","DEL",kBack,1.5f}};
    static const Key r1[] = {{"q","Q",0,1},{"w","W",0,1},{"e","E",0,1},{"r","R",0,1},{"t","T",0,1},{"y","Y",0,1},{"u","U",0,1},{"i","I",0,1},{"o","O",0,1},{"p","P",0,1},{"'","\"",0,1}};
    static const Key r2[] = {{"a","A",0,1},{"s","S",0,1},{"d","D",0,1},{"f","F",0,1},{"g","G",0,1},{"h","H",0,1},{"j","J",0,1},{"k","K",0,1},{"l","L",0,1},{"-","_",0,1},{",",";",0,1}};
    static const Key r3[] = {{"SHIFT","SHIFT",kShift,1.5f},{"z","Z",0,1},{"x","X",0,1},{"c","C",0,1},{"v","V",0,1},{"b","B",0,1},{"n","N",0,1},{"m","M",0,1},{".",":",0,1},{"/","?",0,1}};
    static const Key r4[] = {{"CANCEL","CANCEL",kEsc,2.0f},{"SPACE","SPACE",kSpace,6.0f},{"DONE","DONE",kEnter,3.0f}};
    switch (r) {
        case 0: *n = 11; return r0;
        case 1: *n = 11; return r1;
        case 2: *n = 11; return r2;
        case 3: *n = 10; return r3;
        default: *n = 3; return r4;
    }
}

// The keyboard's place: the bottom of the screen, a finger-size key grid (logical points, like the UI).
struct Box { float x, y, z, w; };   // left, top, right, bottom
inline Box Rect() {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float h = d.y * 0.46f > 270.0f ? 270.0f : d.y * 0.46f;
    return Box{0.0f, d.y - h, d.x, d.y};
}
constexpr float kPad = 8.0f, kGap = 6.0f;

template <class F> inline void ForEachKey(F&& f) {   // f(row, col, key, x0, y0, x1, y1)
    const Box r = Rect();
    const float rowH = (r.w - r.y - kPad * 2.0f - kGap * (kRows - 1)) / kRows;
    for (int row = 0; row < kRows; ++row) {
        int n = 0; const Key* keys = Row(row, &n);
        float units = 0.0f; for (int i = 0; i < n; ++i) units += keys[i].units;
        const float unitW = (r.z - r.x - kPad * 2.0f - kGap * (n - 1)) / units;
        float x = r.x + kPad;
        const float y = r.y + kPad + row * (rowH + kGap);
        for (int i = 0; i < n; ++i) {
            const float w = unitW * keys[i].units;
            f(row, i, keys[i], x, y, x + w, y + rowH);
            x += w + kGap;
        }
    }
}

inline void Tap(const Key& k) {
    ImGuiIO& io = ImGui::GetIO();
    State& s = S();
    auto key = [&](ImGuiKey kk) { io.AddKeyEvent(kk, true); io.AddKeyEvent(kk, false); };
    switch (k.special) {
        case kBack: key(ImGuiKey_Backspace); break;
        case kShift: s.shift = !s.shift; break;
        case kSpace: io.AddInputCharacter(' '); break;
        case kEnter: key(ImGuiKey_Enter); break;
        case kEsc: key(ImGuiKey_Escape); break;
        default: io.AddInputCharactersUTF8(s.shift ? k.up : k.lo); s.shift = false; break;
    }
}

// A mouse / finger button event at (x, y) in logical points. true = it belongs to the keyboard (do not pass it to ImGui).
inline bool HandleButton(float x, float y, bool down) {
    State& s = S();
    if (!s.visible) return false;
    const Box r = Rect();
    if (y < r.y || y > r.w || x < r.x || x > r.z) return false;
    if (down) {
        ForEachKey([&](int row, int col, const Key& k, float x0, float y0, float x1, float y1) {
            if (x >= x0 && x < x1 + kGap && y >= y0 && y < y1 + kGap) { Tap(k); s.pressedRow = row; s.pressedCol = col; s.pressedAt = ImGui::GetTime(); }
        });
    }
    return true;
}

inline void SetVisible(bool on) { if (!on) S().shift = false; S().visible = on; }

inline void Draw() {
    State& s = S();
    if (!s.visible) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const Box r = Rect();
    dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.z, r.w), vis::kInset);
    dl->AddLine(ImVec2(r.x, r.y), ImVec2(r.z, r.y), vis::kLineHi, 1.0f);
    const bool flash = ImGui::GetTime() - s.pressedAt < 0.15;
    ImFont* font = ImGui::GetFont();
    ForEachKey([&](int row, int col, const Key& k, float x0, float y0, float x1, float y1) {
        const bool hot = flash && row == s.pressedRow && col == s.pressedCol;
        const bool lit = (k.special == kShift && s.shift) || k.special == kEnter;
        const ImU32 bg = hot ? vis::kAccent : lit ? vis::kAccentDim : k.special ? vis::kCellHover : vis::kLine;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), bg, 6.0f);
        const char* t = s.shift ? k.up : k.lo;
        const float size = k.special ? 15.0f : 22.0f;
        const ImVec2 ts = font->CalcTextSizeA(size, 1000.0f, 0.0f, t);
        dl->AddText(font, size, ImVec2((x0 + x1 - ts.x) * 0.5f, (y0 + y1 - ts.y) * 0.5f), vis::kText, t);
    });
}

} // namespace t8::desktop::touchkbd
