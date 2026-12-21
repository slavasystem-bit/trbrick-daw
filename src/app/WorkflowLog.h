#pragma once
// WORKFLOW LOG (sem 2026-12-21): while it is on, every Launchkey pad, button and knob gesture goes into Library/workflow_log.txt
// with the time, where the Launchkey was (pad page, knob page, selected instrument) and what the program answered (its status
// line). sem plays, sends the file, and the hardware groovebox's panel is planned from what is used most. Main loop only (the
// DAW port's messages are popped there): no locks, no audio thread. Keys (notes) are not written.
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string>

namespace t8::wflog {

struct Log {
    std::string path;   // set by main (Library/workflow_log.txt)
    bool On() const { return out_.is_open(); }
    bool Start() {
        if (On() || path.empty()) return On();
        out_.open(path, std::ios::app);
        if (!out_) return false;
        char t[32]; const std::time_t now = std::time(nullptr); std::strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        out_ << "# WORKFLOW LOG start " << t << "\n# time(s)\tevent\twhere\tresult\n";
        out_.flush();
        return true;
    }
    void Stop(double now) { if (!On()) return; FlushKnob(now, true); out_ << "# stop\n"; out_.close(); }
    // A press (pad, button). `where` = the Launchkey's pages and the selected instrument before it; `result` = the status line after.
    void Event(double now, const std::string& what, const std::string& where, const std::string& result) {
        if (!On()) return;
        FlushKnob(now, true);
        Write(now, what, where, result);
    }
    // Knob detents: one line per gesture (the same knob, no gap over 0.8 s), with the sum of the detents.
    void Knob(double now, int knob, int delta, const std::string& where, const std::string& result) {
        if (!On()) return;
        if (knob != knob_ || now - knobAt_ > kGap) { FlushKnob(now, true); knob_ = knob; sum_ = 0; start_ = now; where_ = where; }
        sum_ += delta; knobAt_ = now;
        if (!result.empty()) result_ = result;
    }
    // Called each frame: a gesture that stopped is written.
    void Tick(double now) { if (On()) FlushKnob(now, false); }

private:
    static constexpr double kGap = 0.8;
    void FlushKnob(double now, bool force) {
        if (knob_ < 0 || (!force && now - knobAt_ <= kGap)) return;
        char w[32]; std::snprintf(w, sizeof w, "KNOB %d %+d", knob_ + 1, sum_);
        Write(start_, w, where_, result_);
        knob_ = -1; result_.clear();
    }
    void Write(double t, const std::string& what, const std::string& where, const std::string& result) {
        char ts[24]; std::snprintf(ts, sizeof ts, "%.2f", t);
        out_ << ts << '\t' << what << '\t' << where << '\t' << result << '\n';
        out_.flush();
    }
    std::ofstream out_;
    int knob_ = -1, sum_ = 0;
    double knobAt_ = -100.0, start_ = 0.0;
    std::string where_, result_;
};
inline Log& G() { static Log l; return l; }

} // namespace t8::wflog
