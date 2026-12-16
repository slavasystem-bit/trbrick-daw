#pragma once
// The screen side of the MIDI keys (see MidiKeys.h): what the keys play, read from the app once per frame.
#include "app/AppState.h"
#include "app/MidiKeys.h"
#include "core/ChordPerform.h"
#include <algorithm>

namespace t8 {

class KeyTargetBuilder {
public:
    // The selected instrument (the same one Cmd+Left / Right and the digit keys select) and how it sounds in the edited scene.
    // The chords are rebuilt only when the project key or scale changes (BuildChord allocates).
    KeyTarget Build(AppState& app) {
        if (key_ != app.project.randomizerKeyRoot || scale_ != app.project.randomizerScale) {
            key_ = app.project.randomizerKeyRoot; scale_ = app.project.randomizerScale;
            chords_ = KeyTarget{};
            chords_.BuildChords(key_, scale_);
        }
        KeyTarget t = chords_;
        t.track = std::clamp(app.seqCursorTrack, 0, kNumTracks - 1);
        if (t.track < kNumDrumTracks) {
            const Track& tr = app.CurrentPattern().tracks[static_cast<size_t>(t.track)];
            t.drum.tune = tr.drumTune; t.drum.decay = tr.drumDecay; t.drum.edit = tr.edit; t.drum.level = 0.9f;
            t.drum.keyRoot = app.project.randomizerKeyRoot;
            t.drumVariant = TrackSampleVariant(tr);
        }
        if (IsChordTrackIndex(t.track)) {   // the played scene's PLAY layer (STACK held = auditioned, as before); CHORD 2 its own
            const ChordPlay& cp = ChordPlayOf(app.project.patterns[static_cast<size_t>(std::clamp(app.sequencer.PlayPatternIndex(), 0, kNumPatterns - 1))], ChordLaneOfTrack(t.track));
            const bool performed = !cp.IsDefault() && !ChordPlayIsHeldStack(cp);
            if (app.sequencer.IsPlaying()) t.chordViaPlay = performed;   // in time with the loop
            else t.chordFree = performed;                                // stopped: FREE PLAY while the key is held
        }
        return t;
    }
private:
    int key_ = -1, scale_ = -1;
    KeyTarget chords_;
};

} // namespace t8
