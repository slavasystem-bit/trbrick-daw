#pragma once
// v44.52.1: the tempo written in a file name ("Drum and Bass Down 170 bpm.wav", "loop_90BPM.wav", "BPM 128 break.wav", "amen-174-bpm.wav"),
// 0 when there is none. Used for the library list, the audition at the project tempo and the AUTO tempo fit of the sampler.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <cstdlib>
#include <string>

namespace t8 {

inline double TempoFromName(const std::string& name) {
    std::string n; for (char c : name) n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (size_t at = n.find("bpm"); at != std::string::npos; at = n.find("bpm", at + 1)) {
        auto number = [&](long i, int dir) -> double {   // the digits next to "bpm", skipping spaces, '_' and '-'
            while (i >= 0 && i < static_cast<long>(n.size()) && (n[static_cast<size_t>(i)] == ' ' || n[static_cast<size_t>(i)] == '_' || n[static_cast<size_t>(i)] == '-')) i += dir;
            std::string d;
            while (i >= 0 && i < static_cast<long>(n.size()) && std::isdigit(static_cast<unsigned char>(n[static_cast<size_t>(i)]))) { if (dir < 0) d.insert(d.begin(), n[static_cast<size_t>(i)]); else d += n[static_cast<size_t>(i)]; i += dir; }
            return d.empty() || d.size() > 3 ? 0.0 : std::atof(d.c_str());
        };
        for (double v : {number(static_cast<long>(at) - 1, -1), number(static_cast<long>(at) + 3, 1)}) if (v >= 50.0 && v <= 300.0) return v;
    }
    return 0.0;
}

// How much faster (> 1) or slower a one-shot of `seconds` plays so that it sits in the project tempo (a beat lasts `beatSec`): with a
// tempo in its name exactly project / file tempo, otherwise the whole number of beats from `beats` that needs the smallest change of
// speed (the same guess as the sampler's AUTO, in beats). Clamped to 1/4 .. 4. Used by the LIVE sample fill and the own transitions.
inline double TempoFitRate(double seconds, double beatSec, const std::string& name, std::initializer_list<double> beats) {
    if (seconds <= 0.0 || beatSec <= 0.0) return 1.0;
    const double fb = TempoFromName(name);
    double r = 1.0;
    if (fb > 0.0) r = (60.0 / beatSec) / fb;
    else {
        double best = 1e9;
        for (double c : beats) { const double d = std::fabs(std::log(seconds / (c * beatSec))); if (d < best) { best = d; r = seconds / (c * beatSec); } }
    }
    return std::clamp(r, 0.25, 4.0);
}

} // namespace t8
