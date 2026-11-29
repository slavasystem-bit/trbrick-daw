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

// How much faster (> 1) or slower a one-shot of `seconds` plays so that it sits in the project tempo (a beat lasts `beatSec`).
// `nameBpm` (> 0: the tempo written in its file name, TempoFromName, read OFF the audio thread): project / file tempo, folded by
// x2 / /2 into half an octave around 1 (a 60 BPM loop at 120 BPM plays as it is: its beats fall on every other beat). Without one: the
// whole number of beats from `beats` that needs the smallest change of speed, but only when that change is at most `maxGuessSemis`
// semitones (else 1: a short hit or a long pad is not re-pitched on a guess). No allocation: safe on the audio thread.
inline double TempoFitRate(double seconds, double beatSec, double nameBpm, std::initializer_list<double> beats, double maxGuessSemis) {
    if (seconds <= 0.0 || beatSec <= 0.0) return 1.0;
    if (nameBpm > 0.0) {
        double r = (60.0 / beatSec) / nameBpm;
        const double hi = std::sqrt(2.0), lo = 1.0 / hi;
        for (int k = 0; k < 8 && r > hi; ++k) r *= 0.5;
        for (int k = 0; k < 8 && r < lo; ++k) r *= 2.0;
        return r;
    }
    if (maxGuessSemis <= 0.0) return 1.0;
    double best = 1e9, r = 1.0;
    for (double c : beats) { const double d = std::fabs(std::log(seconds / (c * beatSec))); if (d < best) { best = d; r = seconds / (c * beatSec); } }
    return std::fabs(12.0 * std::log2(r)) <= maxGuessSemis ? r : 1.0;
}

} // namespace t8
