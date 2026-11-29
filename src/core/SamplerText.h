#pragma once
// v44.50 / v44.53: the one-line text form of a sampler's settings ("file|root|start|attackMs|decay|poly|reverse[|tune|gain|mode|slices|fit[|marks[|filter]]]"),
// used by the project file (the sampler track and, since v44.53, the SAMPLE engine of a synth) and by the synth presets.
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace t8 {

// v44.50: "file|root|start|attackMs|decay|poly|reverse" (the file name never contains a '|': it is sanitised when a sample is copied in).
inline std::string SamplerToString(const SamplerPatch& s) {
    std::ostringstream o;
    o << s.file << "|" << static_cast<int>(s.root) << "|" << s.start << "|" << s.attackMs << "|" << s.decay << "|" << (s.poly ? 1 : 0) << "|" << (s.reverse ? 1 : 0);
    const bool filter = !s.FilterIsDefault() || !s.EnvLfoIsDefault() || s.keySemi != 0;   // field 13: the FILTER (format 15), the ENV + LFO (format 17), KEY (format 18)
    if (s.tuneCents != 0 || s.gainDb != 0 || s.mode != 0 || s.slices != 8 || s.fitBars != -1 || s.markCount > 0 || filter)   // v44.51 / v44.52, only when used: older files stay byte for byte the same
        o << "|" << static_cast<int>(s.tuneCents) << "|" << static_cast<int>(s.gainDb) << "|" << static_cast<int>(s.mode) << "|" << static_cast<int>(s.slices) << "|" << static_cast<int>(s.fitBars);
    if (s.markCount > 0 || filter) { o << "|"; for (int i = 0; i < s.markCount; ++i) o << (i ? "," : "") << s.marks[static_cast<size_t>(i)]; }   // v44.52.1 (empty when only the filter follows)
    if (filter) {   // format 15 / 17: field 13, the FILTER and the ENV + LFO as name:value pairs (only the values that differ from the default; unknown names are skipped)
        const SamplerPatch d;
        std::string sep;
        o << "|";
        auto put = [&](const char* k, double v) { o << sep << k << ":" << v; sep = ","; };
        if (s.cutoffHz != d.cutoffHz) put("fc", s.cutoffHz);
        if (s.resonance != d.resonance) put("fr", s.resonance);
        if (s.filterType != d.filterType) put("ft", s.filterType);
        if (s.filterEnv != d.filterEnv) put("fe", s.filterEnv);
        if (s.filterDecay != d.filterDecay) put("fd", s.filterDecay);
        if (s.keytrack != d.keytrack) put("fk", s.keytrack);
        if (s.envDecay != d.envDecay) put("ed", s.envDecay);
        if (s.sustain != d.sustain) put("es", s.sustain);
        if (s.release != d.release) put("er", s.release);
        if (s.lfoTarget != d.lfoTarget) put("lt", s.lfoTarget);
        if (s.lfoRate != d.lfoRate) put("lr", s.lfoRate);
        if (s.lfoDepth != d.lfoDepth) put("ld", s.lfoDepth);
        if (s.lfoShape != d.lfoShape) put("ls", s.lfoShape);
        if (s.keySemi != d.keySemi) put("ky", s.keySemi);
    }
    return o.str();
}
inline SamplerPatch SamplerFromString(const std::string& v) {
    SamplerPatch s;
    std::vector<std::string> f;
    size_t pos = 0;
    for (;;) { const size_t q = v.find('|', pos); f.push_back(v.substr(pos, q == std::string::npos ? q : q - pos)); if (q == std::string::npos) break; pos = q + 1; }
    if (f.size() < 7) { s.file = f.empty() ? std::string() : f[0]; return s; }
    s.file = f[0];
    s.root = static_cast<int8_t>(std::clamp(std::atoi(f[1].c_str()), 0, 127));
    s.start = std::clamp(static_cast<float>(std::atof(f[2].c_str())), 0.0f, 0.95f);
    s.attackMs = std::clamp(static_cast<float>(std::atof(f[3].c_str())), 0.0f, 2000.0f);   // format 17: the ENV ATTACK goes to 2 s
    s.decay = std::clamp(static_cast<float>(std::atof(f[4].c_str())), 0.02f, 1.0f);
    s.poly = std::atoi(f[5].c_str()) != 0;
    s.reverse = std::atoi(f[6].c_str()) != 0;
    if (f.size() >= 9) { s.tuneCents = static_cast<int8_t>(std::clamp(std::atoi(f[7].c_str()), -100, 100)); s.gainDb = static_cast<int8_t>(std::clamp(std::atoi(f[8].c_str()), -24, 12)); }
    if (f.size() >= 12) {
        s.mode = static_cast<uint8_t>(std::clamp(std::atoi(f[9].c_str()), 0, 2));
        const int sl = std::atoi(f[10].c_str()); s.slices = static_cast<uint8_t>(sl == 0 || sl == 4 || sl == 8 || sl == 16 || sl == 32 ? sl : 8);
        const int fb = std::atoi(f[11].c_str()); s.fitBars = static_cast<int8_t>(fb == -1 || fb == 0 || fb == 1 || fb == 2 || fb == 4 || fb == 8 || fb == 16 ? fb : -1);
    }
    if (f.size() >= 13 && !f[12].empty()) {   // v44.52.1: the marks of the HITS slices
        size_t at = 0; int cnt = 0; int prev = -1;
        while (at < f[12].size() && cnt < 32) {
            const size_t q = f[12].find(',', at);
            const int v = std::clamp(std::atoi(f[12].substr(at, q == std::string::npos ? q : q - at).c_str()), 0, 65535);
            if (v > prev) { s.marks[static_cast<size_t>(cnt++)] = static_cast<uint16_t>(v); prev = v; }
            if (q == std::string::npos) break;
            at = q + 1;
        }
        s.markCount = static_cast<uint8_t>(cnt);
    }
    if (f.size() >= 14 && !f[13].empty()) {   // format 15 / 17: the FILTER and the ENV + LFO ("fc:2400,fr:0.3,..."); a damaged or unknown value keeps the default
        size_t at = 0;
        while (at < f[13].size()) {
            const size_t q = f[13].find(',', at);
            const std::string kv = f[13].substr(at, q == std::string::npos ? q : q - at);
            const size_t c = kv.find(':');
            if (c != std::string::npos) {
                const std::string k = kv.substr(0, c);
                const double v = std::atof(kv.c_str() + c + 1);
                if (std::isfinite(v)) {
                    if (k == "fc") s.cutoffHz = std::clamp(static_cast<float>(v), 20.0f, kSamplerFilterOpenHz);
                    else if (k == "fr") s.resonance = std::clamp(static_cast<float>(v), 0.0f, 0.99f);
                    else if (k == "ft") s.filterType = static_cast<uint8_t>(std::clamp(static_cast<int>(v), 0, kNumSamplerFilterTypes - 1));
                    else if (k == "fe") s.filterEnv = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
                    else if (k == "fd") s.filterDecay = std::clamp(static_cast<float>(v), 0.01f, 2.0f);
                    else if (k == "fk") s.keytrack = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
                    else if (k == "ed") s.envDecay = std::clamp(static_cast<float>(v), 0.005f, 4.0f);
                    else if (k == "es") s.sustain = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
                    else if (k == "er") s.release = std::clamp(static_cast<float>(v), 0.005f, kSamplerReleaseEnd);
                    else if (k == "lt") s.lfoTarget = static_cast<uint8_t>(std::clamp(static_cast<int>(v), 0, kNumSamplerLfoTargets - 1));
                    else if (k == "lr") s.lfoRate = std::clamp(static_cast<float>(v), 0.05f, 20.0f);
                    else if (k == "ld") s.lfoDepth = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
                    else if (k == "ls") s.lfoShape = static_cast<uint8_t>(std::clamp(static_cast<int>(v), 0, kNumSamplerLfoShapes - 1));
                    else if (k == "ky") s.keySemi = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(v)), -12, 12));   // format 18
                }
            }
            if (q == std::string::npos) break;
            at = q + 1;
        }
    }
    return s;
}


} // namespace t8
