#pragma once
// The names of the 12 instruments, in one place (track index: 6 drums, Bass, Synth 2, Synth 3, Chord, Sampler, Chord 2). Every screen
// takes them from here, so an instrument is called the same everywhere; only the length differs with the room there is.
// Track::name (what a project file stores: "ClosedHH", "Synth1" ...) stays as it is and is not shown.
#include "Types.h"
#include <algorithm>
#include <string>

namespace t8 {

namespace track_names {
struct Names { const char* text; const char* full; const char* brief; const char* tiny; };
constexpr Names kAll[] = {
    {"Kick", "KICK", "KICK", "KIK"},        {"Snare", "SNARE", "SNARE", "SNR"},     {"Clap", "CLAP", "CLAP", "CLP"},
    {"C.Hat", "CLOSED HAT", "C.HAT", "CHH"}, {"O.Hat", "OPEN HAT", "O.HAT", "OHH"},  {"Perc", "PERC", "PERC", "PRC"},
    {"Bass", "BASS", "BASS", "BAS"},        {"Synth 2", "SYNTH 2", "SYN 2", "SY2"}, {"Synth 3", "SYNTH 3", "SYN 3", "SY3"},
    {"Chord", "CHORD", "CHORD", "CHD"},     {"Sampler", "SAMPLER", "SMPL", "SMP"},  {"Chord 2", "CHORD 2", "CHRD2", "CD2"}};
static_assert(sizeof(kAll) / sizeof(kAll[0]) == static_cast<size_t>(kNumTracks), "one row for every instrument");
inline const Names& Of(int track) { return kAll[std::clamp(track, 0, kNumTracks - 1)]; }
} // namespace track_names

inline const char* TrackNameText(int track) { return track_names::Of(track).text; }     // "Synth 2": sentences, lists, the grid
inline const char* TrackNameFull(int track) { return track_names::Of(track).full; }     // "SYNTH 2": headings
inline const char* TrackNameShort(int track) { return track_names::Of(track).brief; }   // "SYN 2": at most 5 letters, narrow cells
inline const char* TrackNameTiny(int track) { return track_names::Of(track).tiny; }     // "SY2": 3 letters, the Launchkey screen

// Which instrument a Track is, from its type and slot.
inline int TrackIndexOf(const Track& t) {
    switch (t.type) {
        case TrackType::Drum: return std::clamp(static_cast<int>(t.slotIndex), 0, kNumDrumTracks - 1);
        case TrackType::Synth: return kNumDrumTracks + std::clamp(static_cast<int>(t.slotIndex), 0, kNumSynthTracks - 1);
        case TrackType::Chord: return ChordTrackOfLane(static_cast<int>(t.slotIndex));
        case TrackType::Sampler: return kSamplerTrackIndex;
    }
    return 0;
}
inline std::string TrackDisplayName(const Track& t) { return TrackNameText(TrackIndexOf(t)); }

} // namespace t8
