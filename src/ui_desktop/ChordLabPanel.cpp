#include "ChordLabPanel.h"
#include "Visual.h"
#include "LiveWidgets.h"
#include "InfoLine.h"
#include "ValueField.h"
#include "StepGlyphs.h"
#include "TrackStyle.h"
#include "core/ChordProgressions.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <numeric>
#include <string>

namespace t8::desktop {

namespace {

void Text(ImDrawList* dl, ImVec2 p, ImU32 col, const char* s, float size) {
    ImGui::PushFont(nullptr, size);
    dl->AddText(p, col, s);
    ImGui::PopFont();
}
float TextW(const char* s, float size) { ImGui::PushFont(nullptr, size); const float w = ImGui::CalcTextSize(s).x; ImGui::PopFont(); return w; }

void Wrap(ImDrawList* dl, ImVec2 p, float maxW, ImU32 col, const std::string& text, float size, float lineH, int maxLines) {
    std::string line; int lines = 0; size_t i = 0;
    while (i < text.size() && lines < maxLines) {
        size_t j = text.find(' ', i); if (j == std::string::npos) j = text.size();
        const std::string word = text.substr(i, j - i);
        const std::string tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && TextW(tryLine.c_str(), size) > maxW) { Text(dl, ImVec2(p.x, p.y + lines * lineH), col, line.c_str(), size); ++lines; line = word; }
        else line = tryLine;
        i = j + 1;
    }
    if (!line.empty() && lines < maxLines) Text(dl, ImVec2(p.x, p.y + lines * lineH), col, line.c_str(), size);
}

int PerBar(const Pattern& pat) { return std::max(1, 4 * pat.stepsPerBeat); }
int PerBeat(const Pattern& pat) { return std::max(1, pat.stepsPerBeat); }
// C3 chord grid: the chord loop is the chord track's length, as the sequencer plays it (the scene's LEN unless set apart with LEN).
// Nothing in CHORD LAB changes it any more except the LEN choice (no growing when a chord is dropped or recorded past the end).
constexpr int kSynthRows = kNumSynthTracks;   // the rows of notes under the chords
int TrackLoop(const Track& t, const Pattern& p) { return std::clamp(t.useOwnLength ? t.length : p.masterLength, 1, kMaxSteps); }

}  // namespace

// ---- the jam ------------------------------------------------------------------------------------------------------------------------
int ChordLabPanel::SceneShown(const AppState& app) const {
    return app.project.currentPattern;   // v44.51: on TRACK the jam is over the scene of the brick that is open, on LIVE over the live scene
}

// The chords the panel shows and edits: the edited chord slot while the bank is on, the scene's own chord track while it is off
// (then nothing is written until BeginEdit starts a draft).
Track& ChordLabPanel::JamTrack(AppState& app) { return app.StepTrack(app.project.patterns[static_cast<size_t>(SceneShown(app))], app.ChordTi()); }   // CHORD 2: the chord track the lab works on

// Every change goes through here first. Bank on: an ordinary undo step. Bank off: the draft starts (the scene's chords are copied into a
// free slot and the bank goes on) as ONE undo step together with the change that follows. v44.44: opening the panel changes nothing.
// The undo step (and the draft) change the project, so they are taken under the scene lock here; the callers that already hold it
// (Place, Resize, ...) take it again (the lock is recursive). The length handle and the length menu call this without it.
void ChordLabPanel::BeginEdit(AppState& app) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB EDIT");
    if (abBefore_) ListenAB(app, false);   // C2: a change always goes into the draft
    if (app.project.ChordBankOn(app.chordLane)) app.PushUndo(); else app.StartChordDraft();
    jam_ = std::clamp(app.project.ChordSceneEdit(app.chordLane), 0, kNumChordScenes - 1);
}

int ChordLabPanel::DefaultLen(const AppState& app) const {
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    const int bar = PerBar(pat);
    return defLen_ == 0 ? std::max(PerBeat(pat), bar / 2) : (defLen_ == 2 ? bar * 2 : bar);
}

std::vector<ChordLabPanel::Blk> ChordLabPanel::Blocks(const Track& tr) const {
    std::vector<Blk> v;
    for (int j = 0; j < kMaxSteps; ++j) {
        const Step& s = tr.steps[static_cast<size_t>(j)];
        if (s.active && s.chordSize > 0) v.push_back({j, std::max(1, static_cast<int>(s.lengthSteps))});
    }
    return v;
}

void ChordLabPanel::Rebuild(AppState& app) {
    const int key = app.project.randomizerKeyRoot, sc = app.project.randomizerScale;
    if (key == palKey_ && sc == palScale_ && nine_ == palNine_ && !pal_.empty()) return;
    pal_ = BuildLabPalette(key, sc, nine_);
    palKey_ = key; palScale_ = sc; palNine_ = nine_;
}

std::vector<int> ChordLabPanel::SrcTracks() const {
    std::vector<int> tracks;
    for (int i = 0; i < kNumSynthTracks; ++i) if (srcMask_ & (1 << i)) tracks.push_back(kNumDrumTracks + i);
    return tracks;
}

// C2: the palette is always scored against the notes under the place WHAT FITS is about (a block of the loop, or the room after the
// last one). Cheap (a few hundred steps), so it follows every edit of the notes.
void ChordLabPanel::RefreshMatch(AppState& app, int blockStart, int blockLen) {
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    mel_ = LabMelodyFromRange(pat, SrcTracks(), blockStart, blockStart + std::max(1, blockLen));
    ScoreLabChords(pal_, mel_);
}

const LabChord* ChordLabPanel::Selected() const {
    for (const LabChord& c : pal_) if (c.row == selRow_ && c.col == selCol_) return &c;
    return nullptr;
}

void ChordLabPanel::Audition(AppState& app, const LabChord& c) {
    const std::vector<int> n = c.Notes(48);
    int8_t notes[kMaxChordVoices];
    const int cnt = std::min<int>(kMaxChordVoices, static_cast<int>(n.size()));
    for (int i = 0; i < cnt; ++i) notes[i] = static_cast<int8_t>(n[static_cast<size_t>(i)]);
    app.engine.ChordAuditionOn(notes, cnt, 0.85f, app.chordLane);   // its own voices: the loop's chord keeps sounding (v44.44)
    auditionUntil_ = ImGui::GetTime() + 0.9;
}

// C2: a click on a chord. While the loop plays it is played live: from the next beat, through PLAY, until the next chord of the loop
// (REC WHAT I PLAY then writes it there). Stopped, it is only heard (Audition).
void ChordLabPanel::Hear(AppState& app, const LabChord& c) {
    if (!app.sequencer.IsPlaying()) { Audition(app, c); return; }
    const std::vector<int> n = c.Notes(48);
    int8_t notes[kMaxChordVoices];
    const int cnt = std::min<int>(kMaxChordVoices, static_cast<int>(n.size()));
    for (int i = 0; i < cnt; ++i) notes[i] = static_cast<int8_t>(n[static_cast<size_t>(i)]);
    {
        SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB LIVE");
        app.sequencer.QueueLiveChord(notes, cnt, 0.85f, app.chordLane);
    }
    liveChord_ = c;
    liveWait_ = true;
    app.SetStatus("CHORD LAB: " + c.name + (app.sequencer.LaunchQuantize() == 0 ? " FROM THE NEXT STEP" : " FROM THE NEXT BEAT") + (recLive_ ? " (REC)" : ""));
}

// C2: REC WHAT I PLAY: a live chord that has started is written into the loop where it sounded (one undo step each).
void ChordLabPanel::TakeLiveChord(AppState& app) {
    const uint32_t ser = app.sequencer.LiveChordSerial(app.chordLane);
    if (ser == liveSerial_) return;
    liveSerial_ = ser;
    if (!liveWait_) return;
    liveWait_ = false;
    if (!recLive_ || abBefore_ || app.sequencer.PlayPatternIndex() != SceneShown(app)) return;
    if (app.project.ChordBankOn(app.chordLane) && app.sequencer.ChordSceneCur(app.chordLane) != app.project.ChordSceneEdit(app.chordLane)) {   // another slot is playing: its places are not this one's
        app.SetStatus("CHORD LAB: NOT RECORDED - ANOTHER CHORD SLOT IS PLAYING");
        return;
    }
    Place(app, liveChord_, app.sequencer.LiveChordStart(app.chordLane), app.sequencer.LiveChordRecLen(app.chordLane));
}

// Takes the room [start, end) away from the blocks that are in it: a block that starts inside goes, one that reaches into it is shortened.
void ChordLabPanel::Carve(Track& tr, int start, int end) {
    for (const Blk& b : Blocks(tr)) {
        const int bEnd = b.start + b.len;
        if (b.start >= start && b.start < end) tr.steps[static_cast<size_t>(b.start)] = Step{};
        else if (b.start < start && bEnd > start) tr.steps[static_cast<size_t>(b.start)].lengthSteps = static_cast<uint8_t>(start - b.start);
    }
}

void ChordLabPanel::Place(AppState& app, const LabChord& c, int start, int len) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    const int loop = TrackLoop(JamTrack(app), pat);
    if (start < 0 || start >= loop) return;   // C3: a chord goes inside the loop or nowhere (the loop does not grow)
    len = std::clamp(len, 1, loop - start);
    BeginEdit(app);
    Track& tr = JamTrack(app);
    Carve(tr, start, start + len);
    Step s; s.active = true; s.lengthSteps = static_cast<uint8_t>(len);
    const std::vector<int> n = c.Notes(48);
    s.chordSize = static_cast<uint8_t>(std::min<int>(kMaxChordVoices, static_cast<int>(n.size())));
    for (int i = 0; i < kMaxChordVoices; ++i) s.chordNotes[static_cast<size_t>(i)] = static_cast<int8_t>(i < s.chordSize ? n[static_cast<size_t>(i)] : 0);
    tr.steps[static_cast<size_t>(start)] = s;
    const std::vector<Blk> bl = Blocks(tr);
    for (size_t i = 0; i < bl.size(); ++i) if (bl[i].start == start) selBlock_ = static_cast<int>(i);
}

void ChordLabPanel::Resize(AppState& app, int bi, int newEnd) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    Track& tr = JamTrack(app);
    const std::vector<Blk> bl = Blocks(tr);
    if (bi < 0 || bi >= static_cast<int>(bl.size())) return;
    const Blk b = bl[static_cast<size_t>(bi)];
    const int step = 1;   // C3: lengths snap to a step, as in the sequencer
    newEnd = std::clamp(newEnd, b.start + step, std::max(b.start + step, TrackLoop(tr, pat)));
    if (bi + 1 < static_cast<int>(bl.size())) {
        const Blk nb = bl[static_cast<size_t>(bi) + 1];
        const int nbEnd = nb.start + nb.len;
        if (b.start + b.len == nb.start) {                       // neighbours: the edge between them moves
            newEnd = std::min(newEnd, nbEnd - step);
            if (newEnd != nb.start) {
                Step moved = tr.steps[static_cast<size_t>(nb.start)];
                tr.steps[static_cast<size_t>(nb.start)] = Step{};
                moved.lengthSteps = static_cast<uint8_t>(nbEnd - newEnd);
                tr.steps[static_cast<size_t>(newEnd)] = moved;
            }
        } else newEnd = std::min(newEnd, nb.start);
    }
    tr.steps[static_cast<size_t>(b.start)].lengthSteps = static_cast<uint8_t>(newEnd - b.start);
}

// C3: a chord dragged to another step (with Option: a copy). It takes the room it lands on (the chords there give way, as when a chord
// is dropped from the palette) and never leaves the loop. One undo step.
void ChordLabPanel::MoveBlock(AppState& app, int bi, int to, bool copy) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    {   // nothing moves (a key at the edge of the loop, a drop on the same step): no undo step
        const Track& cur = JamTrack(app);
        const std::vector<Blk> cb = Blocks(cur);
        if (bi < 0 || bi >= static_cast<int>(cb.size())) return;
        const Blk b = cb[static_cast<size_t>(bi)];
        if (std::clamp(to, 0, std::max(0, TrackLoop(cur, pat) - b.len)) == b.start) return;
    }
    BeginEdit(app);
    Track& tr = JamTrack(app);   // the draft slot when this change started the draft
    const std::vector<Blk> bl = Blocks(tr);
    if (bi >= static_cast<int>(bl.size())) return;
    const Blk b = bl[static_cast<size_t>(bi)];
    const int loop = TrackLoop(tr, pat);
    to = std::clamp(to, 0, std::max(0, loop - b.len));
    if (to == b.start) return;
    const int len = std::max(1, std::min(b.len, loop - to));
    Step s = tr.steps[static_cast<size_t>(b.start)];
    if (!copy) tr.steps[static_cast<size_t>(b.start)] = Step{};
    Carve(tr, to, to + len);
    s.lengthSteps = static_cast<uint8_t>(len);
    tr.steps[static_cast<size_t>(to)] = s;
    const std::vector<Blk> nb = Blocks(tr);
    for (size_t i = 0; i < nb.size(); ++i) if (nb[i].start == to) selBlock_ = static_cast<int>(i);
}

// C3: LEN of the chord loop. 0 = the scene's length (and it follows the scene's LEN from then on); otherwise the chord track's own
// length, the same setting as the track length of the Chord row in the sequencer. Chords past the end stay but are not played.
void ChordLabPanel::SetLoopLen(AppState& app, int len) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    {   // the length it already has: no undo step
        const Track& cur = JamTrack(app);
        const bool scene = len <= 0 || len == pat.masterLength;
        if (scene ? !cur.useOwnLength : (cur.useOwnLength && cur.length == std::clamp(len, 1, kMaxSteps))) return;
    }
    BeginEdit(app);
    Track& tr = JamTrack(app);
    if (len <= 0 || len == pat.masterLength) { tr.useOwnLength = false; tr.length = std::clamp(pat.masterLength, 1, kMaxSteps); }
    else { tr.useOwnLength = true; tr.length = std::clamp(len, 1, kMaxSteps); }
}

void ChordLabPanel::Split(AppState& app, int bi) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    Track& tr = JamTrack(app);
    const std::vector<Blk> bl = Blocks(tr);
    if (bi < 0 || bi >= static_cast<int>(bl.size())) return;
    const Blk b = bl[static_cast<size_t>(bi)];
    const int beat = PerBeat(pat);
    if (b.len < 2 * beat) { app.SetStatus("CHORD LAB: THE BLOCK IS TOO SHORT TO SPLIT (ONE BEAT IS THE SMALLEST)"); return; }
    const int h = std::max(beat, (b.len / 2 / beat) * beat);
    BeginEdit(app);
    Track& et = JamTrack(app);   // the draft slot when this change started the draft
    Step second = et.steps[static_cast<size_t>(b.start)];
    et.steps[static_cast<size_t>(b.start)].lengthSteps = static_cast<uint8_t>(h);
    second.lengthSteps = static_cast<uint8_t>(b.len - h);
    et.steps[static_cast<size_t>(b.start + h)] = second;
}

void ChordLabPanel::DeleteBlock(AppState& app, int bi) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    Track& tr = JamTrack(app);
    const std::vector<Blk> bl = Blocks(tr);
    if (bi < 0 || bi >= static_cast<int>(bl.size())) return;
    BeginEdit(app);
    Track& et = JamTrack(app);
    et.steps[static_cast<size_t>(bl[static_cast<size_t>(bi)].start)] = Step{};
    selBlock_ = -1;
}

void ChordLabPanel::ClearJam(AppState& app) {
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
    BeginEdit(app);
    Track& tr = JamTrack(app);
    for (Step& s : tr.steps) s = Step{};   // C3: the length stays (only LEN changes it)
    selBlock_ = -1;
}

void ChordLabPanel::StartFrom(AppState& app, int pi) {
    const auto& all = AllChordProgressions();
    if (pi < 0 || pi >= static_cast<int>(all.size())) return;
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    const int row = 0;   // C2 part 3b: START FROM writes triads (the 7TH / TRIAD setting of the old CHORDS tab is gone)
    {
        SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
        BeginEdit(app);
        Track& tr = JamTrack(app);
        for (Step& s : tr.steps) s = Step{};
        // C3: the progression is fitted into the loop (it does not make the loop longer): shorter chords when they do not fit
        const int loop = TrackLoop(tr, pat), beat = PerBeat(pat);
        const int count = static_cast<int>(all[static_cast<size_t>(pi)].degrees.size());
        int len = DefaultLen(app);
        if (count > 0 && count * len > loop) { len = (loop / count / beat) * beat; if (len < 1) len = std::max(1, loop / count); }
        int at = 0;
        for (int d : all[static_cast<size_t>(pi)].degrees) {
            const LabChord* pick = nullptr;
            for (const LabChord& c : pal_) if (c.row == row && c.degree == d) pick = &c;
            if (!pick || at + len > loop) continue;
            Step s; s.active = true; s.lengthSteps = static_cast<uint8_t>(len);
            const std::vector<int> n = pick->Notes(48);
            s.chordSize = static_cast<uint8_t>(std::min<int>(kMaxChordVoices, static_cast<int>(n.size())));
            for (int i = 0; i < kMaxChordVoices; ++i) s.chordNotes[static_cast<size_t>(i)] = static_cast<int8_t>(i < s.chordSize ? n[static_cast<size_t>(i)] : 0);
            tr.steps[static_cast<size_t>(at)] = s;
            at += len;
        }
    }
    selBlock_ = -1;
    app.SetStatus(std::string("CHORD LAB: STARTED FROM ") + all[static_cast<size_t>(pi)].name);
}

// CHORD 2: CHORD LAB works on the chord track that is selected (AppState::chordLane follows the selected instrument). When it changes
// while the lab is open, the state of the other track's jam is let go: its A BEFORE is put back on that track, a chord being heard
// stops, and the draft shown is the new track's. UNDO ALL still goes back to the opening of the lab (both tracks).
void ChordLabPanel::FollowLane(AppState& app) {
    if (lane_ == app.chordLane) return;
    const int now = app.chordLane;
    if (abBefore_) { app.chordLane = lane_; ListenAB(app, false); app.chordLane = now; }
    if (auditionUntil_ > 0.0) { app.engine.ChordAuditionOff(); auditionUntil_ = 0.0; }
    lane_ = now;
    jam_ = -1; selBlock_ = -1; abBefore_ = false;
    liveSerial_ = app.sequencer.LiveChordSerial(now); liveWait_ = false;
}

// CHORD 2: COPY FROM CHORD 1 - the chords CHORD 1 plays in this scene (its chord slot while its bank is on) become CHORD 2's jam,
// in the draft like any other change of the lab (one undo step). The sound and PLAY of CHORD 2 stay its own.
void ChordLabPanel::CopyFromChord1(AppState& app) {
    if (app.chordLane != 1 || abBefore_) return;
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB COPY");
    Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    const Track src = app.StepTrack(pat, ChordTrackOfLane(0));   // a copy: BeginEdit may change what StepTrack gives
    if (!AppState::TrackHasSteps(src)) { app.SetStatus("CHORD 1 HAS NO CHORDS IN THIS SCENE"); return; }
    BeginEdit(app);
    Track& dst = JamTrack(app);
    dst.steps = src.steps; dst.length = src.length; dst.useOwnLength = src.useOwnLength;
    selBlock_ = -1;
    app.SetStatus("CHORD 2: THE CHORDS OF CHORD 1 COPIED");
}

void ChordLabPanel::Leave(AppState& app) {
    if (auditionUntil_ > 0.0) { app.engine.ChordAuditionOff(); auditionUntil_ = 0.0; }
    if (abBefore_) ListenAB(app, false);   // C2: leaving on A BEFORE puts the draft back
    opened_ = false;
}

// C2: A BEFORE plays the scene's own chords, B DRAFT the draft slot. Only what is heard changes (no undo step, nothing is written):
// the bank is switched off and on again and the panel shows the scene's chords read-only while A is on.
void ChordLabPanel::ListenAB(AppState& app, bool before) {
    if (before == abBefore_) return;
    if (before && jam_ < 0) return;
    SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB A/B");
    if (before) {
        abSlot_ = jam_;
        app.project.ChordBankOn(app.chordLane) = false;
        app.sequencer.SetChordSceneNow(0, app.chordLane);
    } else {
        app.project.ChordBankOn(app.chordLane) = true;
        app.project.ChordSceneEdit(app.chordLane) = std::clamp(abSlot_, 0, kNumChordScenes - 1);
        app.sequencer.SetChordSceneNow(app.project.ChordSceneEdit(app.chordLane), app.chordLane);
    }
    abBefore_ = before;
    app.RefreshChordLive(true);
}

// C2: UNDO ALL takes back every undo step made since CHORD LAB was opened (the draft, KEEP IN SCENE, a throw, sound edits, redos),
// one Undo at a time down to the marker taken at open. Steps from before the lab was opened are never touched.
void ChordLabPanel::UndoAll(AppState& app) {
    if (abBefore_) ListenAB(app, false);
    int n = 0;
    {
        SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
        n = app.UndoBackTo(labMark_);
    }
    selBlock_ = -1;
    app.SetStatus(n > 0 ? "CHORD LAB: " + std::to_string(n) + " CHANGE" + (n == 1 ? "" : "S") + " TAKEN BACK" : "CHORD LAB: NOTHING TO TAKE BACK");
}


// C4: what the shared draft strip shows for CHORD LAB. The draft is the chord slot (B); A is the scene's own chords.
DraftStripView ChordLabPanel::DraftView(AppState& app) const {
    DraftStripView v;
    const int steps = opened_ ? app.UndoStepsSince(labMark_) : 0;
    v.hasDraft = opened_ && (jam_ >= 0 || abBefore_);
    v.canKeep = v.hasDraft && !app.ChordSceneEmpty(abBefore_ ? abSlot_ : jam_);
    v.hearingA = abBefore_;
    v.changes = steps;
    v.undoSteps = steps;
    std::snprintf(v.keepWhere, sizeof v.keepWhere, "SCENE %02d", SceneShown(app) + 1);
    v.beforeIs = "the scene's own chords";
    v.draftIs = "the chord draft";
    v.keepDoes = "Write the chord draft into this scene's own chord track, in the key it was built in (the chord slot keeps its copy).";
    return v;
}

void ChordLabPanel::DraftDo(AppState& app, DraftAct act) {
    if (!opened_) return;
    switch (act) {
        case DraftAct::HearA: ListenAB(app, true); break;
        case DraftAct::HearB: ListenAB(app, false); break;
        case DraftAct::Keep:
            if (jam_ < 0 && !abBefore_) break;
            if (abBefore_) ListenAB(app, false);
            if (app.ChordSceneEmpty(jam_)) break;
            app.CommitChordSlotToScene(jam_, SceneShown(app));
            break;
        case DraftAct::UndoAll: UndoAll(app); break;
        case DraftAct::None: break;
    }
}

// ---- drawing ------------------------------------------------------------------------------------------------------------------------
namespace {

// C2: the palette and the loop are coloured by FUNCTION: home dark, away middle, tension bright (legend under the palette).
ImU32 FnFill(LabFn f) { return f == LabFn::Home ? IM_COL32(36, 33, 58, 255) : (f == LabFn::Away ? IM_COL32(66, 55, 122, 255) : IM_COL32(122, 96, 226, 255)); }
ImU32 FnEdge(LabFn f) { return f == LabFn::Home ? IM_COL32(78, 70, 120, 255) : (f == LabFn::Away ? IM_COL32(110, 94, 186, 255) : IM_COL32(160, 134, 250, 255)); }

void DashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float th = 1.2f) {
    const float dash = 5.0f, gap = 4.0f;
    for (float x = a.x; x < b.x; x += dash + gap) { const float x2 = std::min(b.x, x + dash); dl->AddLine(ImVec2(x, a.y), ImVec2(x2, a.y), col, th); dl->AddLine(ImVec2(x, b.y), ImVec2(x2, b.y), col, th); }
    for (float y = a.y; y < b.y; y += dash + gap) { const float y2 = std::min(b.y, y + dash); dl->AddLine(ImVec2(a.x, y), ImVec2(a.x, y2), col, th); dl->AddLine(ImVec2(b.x, y), ImVec2(b.x, y2), col, th); }
}

void Bar(ImDrawList* dl, ImVec2 a, float w, float h, float v, ImU32 col) {
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), IM_COL32(255, 255, 255, 22), h * 0.5f);
    if (v > 0.0f) dl->AddRectFilled(a, ImVec2(a.x + std::max(h, w * std::clamp(v, 0.0f, 1.0f)), a.y + h), col, h * 0.5f);
}

// The note names under a stretch of the scene, in time order (lowest track first on a step), at most `max` of them.
std::string NotesUnder(const Pattern& pat, const std::vector<int>& tracks, int from, int to, int max) {
    std::string out; int n = 0;
    for (int i = std::max(0, from); i < to && n < max; ++i) {
        for (int ti : tracks) {
            if (ti < 0 || ti >= kNumTracks) continue;
            const Track& t = pat.tracks[static_cast<size_t>(ti)];
            if (t.type == TrackType::Chord || t.type == TrackType::Drum || t.type == TrackType::Sampler) continue;
            // format 23: the steps of an own grid that begin in this scene step
            const int len = TrackLoopSteps(t, pat), tspb = TrackGrid(t, pat), sspb = ClampGrid(pat.stepsPerBeat);
            for (int k = (i * tspb + sspb - 1) / sspb; k * sspb < (i + 1) * tspb && n < max; ++k) {
                const Step& s = t.steps[static_cast<size_t>((k % len) % kMaxSteps)];
                if (!s.active || s.chordSize > 0) continue;
                if (!out.empty()) out += " ";
                out += LabPcName(s.note); ++n;
            }
        }
    }
    return out;
}

}  // namespace

ChordLabPanel::Slot ChordLabPanel::AdviceSlot(const AppState& app, const Track& jam, const std::vector<Blk>& blocks) const {
    Slot s;
    if (selBlock_ >= 0 && selBlock_ < static_cast<int>(blocks.size())) {
        s.start = blocks[static_cast<size_t>(selBlock_)].start; s.len = blocks[static_cast<size_t>(selBlock_)].len; s.block = selBlock_;
        return s;
    }
    // C3: the room after the last chord, inside the loop; when the loop is full, the last chord
    const int loop = TrackLoop(jam, app.project.patterns[static_cast<size_t>(SceneShown(app))]);
    s.start = blocks.empty() ? 0 : blocks.back().start + blocks.back().len;
    s.len = std::max(1, std::min(DefaultLen(app), loop - s.start));
    if (s.start >= loop) { s.start = blocks.empty() ? 0 : blocks.back().start; s.len = blocks.empty() ? s.len : blocks.back().len; s.block = blocks.empty() ? -1 : static_cast<int>(blocks.size()) - 1; }
    return s;
}

// Name of the draft, the key and THROW (or BRICK n PLAYS THIS JAM on TRACK).
void ChordLabPanel::DrawHeader(AppState& app, ImDrawList* dl, ImVec2 o, float W, int scene) {
    const int key = app.project.randomizerKeyRoot, scale = app.project.randomizerScale;
    char hb[96];
    if (abBefore_) std::snprintf(hb, sizeof hb, "A \xC2\xB7 SCENE %02d'S OWN CHORDS", scene + 1);
    else if (jam_ >= 0) std::snprintf(hb, sizeof hb, "DRAFT \xC2\xB7 SLOT %d OVER SCENE %02d", jam_ + 1, scene + 1);
    else std::snprintf(hb, sizeof hb, "SCENE %02d \xC2\xB7 ITS OWN CHORDS", scene + 1);
    float x = o.x + 2;
    {   // CHORD 2: which chord track the lab works on. It follows the selected instrument; picking here selects that track.
        int lane = app.chordLane;
        static const char* const kLanes[2] = {"CHORD 1", "CHORD 2"};
        constexpr float segW = 72.0f;
        ImGui::SetCursorScreenPos(ImVec2(x, o.y + 1));
        if (Segmented("##lablane", &lane, kLanes, 2, segW)) { app.seqCursorTrack = ChordTrackOfLane(lane); app.SetChordLaneFromTrack(app.seqCursorTrack); FollowLane(app); }
        if (ImGui::IsItemHovered()) Hint("Which chord track CHORD LAB works on: CHORD 1 or CHORD 2. Each has its own chords, PLAY, sound and chord slots. Selecting the instrument does the same.");
        x += 2.0f * segW + 12.0f;
        if (app.chordLane == 1 && !soundView_) {
            ImGui::SetCursorScreenPos(ImVec2(x, o.y + 1));
            ImGui::BeginDisabled(abBefore_);
            if (ImGui::Button("COPY FROM CHORD 1", ImVec2(140.0f, 0))) CopyFromChord1(app);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The chords CHORD 1 plays in this scene become CHORD 2's loop (in the draft, one undo step). CHORD 2 keeps its own sound and PLAY.");
            x += 140.0f + 12.0f;
        }
    }
    auto pill = [&](const char* t, ImU32 bg, ImU32 fg) {
        const float w = TextW(t, 12.0f) + 18.0f;
        dl->AddRectFilled(ImVec2(x, o.y + 3), ImVec2(x + w, o.y + 25), bg, 11.0f);
        Text(dl, ImVec2(x + 9, o.y + 7), fg, t, 12.0f);
        x += w + 8.0f;
    };
    pill(hb, IM_COL32(50, 42, 86, 255), IM_COL32(205, 184, 255, 255));
    std::string kn = LabKeyName(key, scale);
    for (char& ch : kn) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    pill(kn.c_str(), IM_COL32(24, 60, 52, 255), vis::kTeal);
    if (soundView_) {   // C2 part 3: ALL KNOBS... shows the whole instrument of the chords in the place of the lab (the loop keeps playing)
        ImGui::SetCursorScreenPos(ImVec2(x, o.y));
        if (ImGui::Button("< BACK TO THE JAM", ImVec2(150, 0))) soundView_ = false;
        if (ImGui::IsItemHovered()) Hint("Back to the palette, the loop, what fits, PLAY and the short SOUND column.");
        x += 150.0f + 14.0f;
    }
    // C4: A / B, KEEP and UNDO ALL moved to the shared draft strip in the title strip (DraftView / DraftDo); THROW stays here.
    const bool has = (jam_ >= 0 || abBefore_) && !app.ChordSceneEmpty(abBefore_ ? abSlot_ : jam_);
    const bool onTrack = app.activeTab == 1 && app.project.songChainLength > 0;
    const float throwW = onTrack ? 190.0f : 176.0f;
    ImGui::SetCursorScreenPos(ImVec2(o.x + W - throwW - 2.0f, o.y));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.86f, 0.50f, 0.12f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, vis::kTextOnV);
    if (onTrack) {   // v44.51: on TRACK the jam is over the open brick: put it on the brick instead of throwing a scene
        const int bi = std::clamp(app.selBrick, 0, app.project.songChainLength - 1);
        ImGui::BeginDisabled(!has);
        char use[48]; std::snprintf(use, sizeof use, "BRICK %d PLAYS THIS JAM", bi + 1);
        if (ImGui::Button(use, ImVec2(throwW, 0))) {
            if (abBefore_) ListenAB(app, false);
            SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");
            app.PushSoundUndo();
            if (!app.project.ChordBankOn(app.chordLane)) app.SetChordBank(true);
            (app.chordLane == 1 ? app.project.songChain[static_cast<size_t>(bi)].chordScene2 : app.project.songChain[static_cast<size_t>(bi)].chordScene) = static_cast<int8_t>(jam_);
            app.sequencer.RefreshArrangement();
            app.SetStatus("BRICK " + std::to_string(bi + 1) + " PLAYS CHORD SLOT " + std::to_string(jam_ + 1));
        }
        ImGui::EndDisabled();
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(has ? "The open brick plays this chord slot (the chord bank goes on). The scene's own chords stay as they are. Undo takes it back." : "Build a loop of chords first.");
    } else {
        if (ImGui::Button("THROW ONTO THE TRACK", ImVec2(throwW, 0))) {
            if (abBefore_) ListenAB(app, false);
            SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB");   // TEST-5 found it unlocked
            if (app.ThrowIntoChain()) { app.selBrick = std::max(0, app.project.songChainLength - 1); app.uiTabRequest = 1; }
        }
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) Hint("The scene becomes the next brick of the track and TRACK opens. With the chord bank on, the brick plays the chord slot you are hearing (and keeps the scene's own chords too).");
    }
}

// WHAT FITS IN BAR n: four cards (the best of the chosen mode) with the three measured bars, and the sentence for the chosen card.
void ChordLabPanel::DrawWhatFits(AppState& app, ImDrawList* dl, ImVec2 a, float w, float h, const Track& jam, const std::vector<Blk>& blocks, const Slot& slot) {
    const int key = app.project.randomizerKeyRoot, scale = app.project.randomizerScale;
    const Pattern& pat = app.project.patterns[static_cast<size_t>(SceneShown(app))];
    const int perBar = PerBar(pat);
    // the chords around the place (the loop comes round)
    LabChord prevC, nextC; const LabChord* prev = nullptr; const LabChord* next = nullptr;
    LabSlot ls;
    const int nb = static_cast<int>(blocks.size());
    if (nb > 0) {
        int pi = -1, ni = -1;
        if (slot.block >= 0) { if (nb > 1) { pi = (slot.block - 1 + nb) % nb; ni = (slot.block + 1) % nb; } }
        else { pi = nb - 1; ni = 0; }
        if (pi >= 0) { const Step& st = jam.steps[static_cast<size_t>(blocks[static_cast<size_t>(pi)].start)]; prevC = LabChordFromNotes(st.chordNotes.data(), st.chordSize); prev = &prevC; }
        if (ni >= 0) { const Step& st = jam.steps[static_cast<size_t>(blocks[static_cast<size_t>(ni)].start)]; nextC = LabChordFromNotes(st.chordNotes.data(), st.chordSize); next = &nextC; }
        for (const Blk& b : blocks) { const Step& st = jam.steps[static_cast<size_t>(b.start)]; ls.loopMasks.push_back(LabMask(LabChordFromNotes(st.chordNotes.data(), st.chordSize))); }
    }
    ls.prev = prev; ls.next = next; ls.melody = mel_;
    const std::vector<LabAdvice> adv = LabAdvise(pal_, ls, key, scale, static_cast<LabAdviceMode>(adviceMode_));

    char hd[64]; std::snprintf(hd, sizeof hd, "WHAT FITS IN BAR %d", slot.start / perBar + 1);
    Text(dl, a, vis::kTextDim, hd, 12.0f);
    dl->AddLine(ImVec2(a.x + TextW(hd, 12.0f) + 8, a.y + 7), ImVec2(a.x + w - 3 * 52.0f - 60.0f, a.y + 7), vis::kLine, 1.0f);
    {
        std::string ctx;
        if (prev) ctx += "after " + prev->name;
        if (next) ctx += std::string(ctx.empty() ? "" : " \xC2\xB7 ") + "before " + next->name + (slot.block < 0 || slot.block == nb - 1 ? " (the loop comes round)" : "");
        const std::string notes = NotesUnder(pat, SrcTracks(), slot.start, slot.start + slot.len, 8);
        ctx += std::string(ctx.empty() ? "" : " \xC2\xB7 ") + (notes.empty() ? std::string("no bass / synth notes here") : "notes here: " + notes);
        Wrap(dl, ImVec2(a.x, a.y + 18), w, IM_COL32(210, 213, 224, 255), ctx, 12.0f, 15.0f, 2);
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + 50));
    {
        static const char* const kModes[4] = {"BEST", "SMOOTH", "MORE TENSION", "NEW COLOUR"};
        if (Segmented("##advmode", &adviceMode_, kModes, 4)) adviceSel_ = 0;
        if (ImGui::IsItemHovered()) Hint("BEST: function, voices and notes together.  SMOOTH: the voices move least.  MORE TENSION: chords that pull.  NEW COLOUR: chords that are not in the loop yet (sus, 7ths, borrowed).");
    }
    {   // whose notes are compared (small, at the right end of the title row)
        const char* names[3] = {"BASS", "SYN 2", "SYN 3"};
        const float bx = a.x + w - 3 * 52.0f;
        if (bx > a.x + TextW(hd, 12.0f) + 80.0f) {
            Text(dl, ImVec2(bx - TextW("notes of", 11.0f) - 6, a.y + 1), vis::kTextDim, "notes of", 11.0f);
            ImGui::SetCursorScreenPos(ImVec2(bx, a.y - 4));
            for (int i = 0; i < kNumSynthTracks; ++i) {
                if (i) ImGui::SameLine(0, 3);
                bool on = (srcMask_ >> i) & 1;
                if (Check(names[i], &on, 49.0f)) srcMask_ = on ? (srcMask_ | (1 << i)) : (srcMask_ & ~(1 << i));
                if (ImGui::IsItemHovered()) Hint("Tracks whose notes the chords are compared with (MELODY). The bass counts double on the beat.");
            }
        }
    }
    const float cardsTop = a.y + 84.0f;
    const float sentenceH = 92.0f;
    const int cards = std::clamp(static_cast<int>((h - (cardsTop - a.y) - sentenceH) / 76.0f), 1, 4);
    const float cardH = std::min(80.0f, (h - (cardsTop - a.y) - sentenceH) / cards - 6.0f);
    adviceSel_ = std::clamp(adviceSel_, 0, std::max(0, std::min(cards, static_cast<int>(adv.size())) - 1));
    const bool haveMel = mel_.notes > 0;
    for (int i = 0; i < cards && i < static_cast<int>(adv.size()); ++i) {
        const LabAdvice& ad = adv[static_cast<size_t>(i)];
        const ImVec2 ca(a.x, cardsTop + i * (cardH + 6.0f)), cb(a.x + w, ca.y + cardH);
        ImGui::SetCursorScreenPos(ca);
        ImGui::PushID(5000 + i);
        ImGui::InvisibleButton("##card", ImVec2(w, cardH));
        const bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(0)) {
            adviceSel_ = i;
            Select(ad.chord->row, ad.chord->col);
            if (ImGui::IsMouseDoubleClicked(0)) { liveWait_ = false; Place(app, *ad.chord, slot.start, slot.len); if (!app.sequencer.IsPlaying()) Audition(app, *ad.chord); }
            else Hear(app, *ad.chord);
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 5.0f) && dragRow_ < 0) { dragRow_ = ad.chord->row; dragCol_ = ad.chord->col; }
        const bool sel = i == adviceSel_;
        dl->AddRectFilled(ca, cb, hov ? IM_COL32(40, 42, 54, 255) : IM_COL32(28, 30, 38, 255), 6.0f);
        dl->AddRect(ca, cb, sel ? vis::kAccent : vis::kLine, 6.0f, 0, sel ? 2.0f : 1.0f);
        const float chipW = std::min(78.0f, w * 0.18f), chipH = std::min(40.0f, cardH - 16.0f);
        const ImVec2 pa(ca.x + 10, ca.y + (cardH - chipH) * 0.5f), pb(pa.x + chipW, pa.y + chipH);
        dl->AddRectFilled(pa, pb, FnFill(ad.fn), 5.0f);
        if (ad.chord->degree == 0) DashedRect(dl, pa, pb, FnEdge(ad.fn)); else dl->AddRect(pa, pb, FnEdge(ad.fn), 5.0f);
        Text(dl, ImVec2(pa.x + chipW * 0.5f - TextW(ad.chord->name.c_str(), 15.0f) * 0.5f, pa.y + chipH * 0.5f - 9), vis::kText, ad.chord->name.c_str(), 15.0f);
        const float lx = pb.x + 10, labW = 62.0f, barW = std::max(40.0f, (cb.x - lx - labW) * 0.42f), tx = lx + labW + barW + 10;
        const float rowH = (cardH - 12.0f) / 3.0f;
        char vt[64], mt[64];
        if (ad.haveIn && prev) std::snprintf(vt, sizeof vt, "move %d semitone%s", ad.in.semitones, ad.in.semitones == 1 ? "" : "s");
        else std::snprintf(vt, sizeof vt, "no chord before");
        if (haveMel) std::snprintf(mt, sizeof mt, "%d of %d notes", ad.covered, ad.total); else std::snprintf(mt, sizeof mt, "no notes here");
        const char* labels[3] = {"FUNCTION", "VOICES", "MELODY"};
        const float vals[3] = {ad.fnFit, ad.voiceFit, haveMel ? ad.melFit : 0.0f};
        const std::string texts[3] = {ad.fnWords, vt, mt};
        for (int r = 0; r < 3; ++r) {
            const float ry = ca.y + 6.0f + r * rowH;
            Text(dl, ImVec2(lx, ry + rowH * 0.5f - 7), vis::kTextDim, labels[r], 11.0f);
            Bar(dl, ImVec2(lx + labW, ry + rowH * 0.5f - 2), barW, 4.0f, vals[r], r == 2 ? vis::kTeal : vis::kViolet);
            Text(dl, ImVec2(tx, ry + rowH * 0.5f - 7), IM_COL32(210, 213, 224, 255), texts[r].c_str(), 11.5f);
        }
        if (hov && !ImGui::IsMouseDown(0)) Hint("%s (%s)  -  click: hear it and read why  -  double-click: put it in bar %d  -  drag it into the loop", ad.chord->name.c_str(), ad.chord->roman.c_str(), slot.start / perBar + 1);
        ImGui::PopID();
    }
    if (!adv.empty()) {   // the sentence for the chosen card
        const float sy = cardsTop + cards * (cardH + 6.0f) + 4.0f;
        dl->AddLine(ImVec2(a.x, sy), ImVec2(a.x + w, sy), vis::kLine, 1.0f);
        const std::string why = LabAdviceSentence(adv[static_cast<size_t>(adviceSel_)], ls, key, scale);
        Wrap(dl, ImVec2(a.x, sy + 8), w, IM_COL32(220, 222, 232, 255), why, 12.5f, 16.0f, std::max(1, static_cast<int>((a.y + h - sy - 8) / 16.0f)));
    }
}

// C2: PLAY, how the chords of the scene sound (the scene's ChordPlay, applied by the sequencer while it plays: core/ChordPerform.h).
// Every change is one undo step of the scene; it never starts a draft (the chords stay as they are, only the playing changes).
// Returns the y under what it drew (the SOUND column goes there).
float ChordLabPanel::DrawPlay(AppState& app, ImDrawList* dl, ImVec2 a, float w, float h, const Track& jam, const std::vector<Blk>& blocks, const Slot& slot) {
    const int scene = SceneShown(app);
    Pattern& pat = app.project.patterns[static_cast<size_t>(scene)];
    ChordPlay cp = ChordPlayOf(pat, app.chordLane);
    Text(dl, a, vis::kTextDim, "PLAY \xC2\xB7 HOW IT SOUNDS", 12.0f);
    dl->AddLine(ImVec2(a.x + TextW("PLAY \xC2\xB7 HOW IT SOUNDS", 12.0f) + 8, a.y + 7), ImVec2(a.x + w, a.y + 7), vis::kLine, 1.0f);
    bool changed = false, started = false, cancelled = false;
    auto commitStep = [&]() { started = true; };
    ImGui::PushID("##play");
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + 22));
    {
        int m = cp.mode;
        static const char* const kModes[kNumChordPlayModes] = {"STACK", "ARP", "STRUM", "RHYTHM"};
        if (Segmented("##pmode", &m, kModes, kNumChordPlayModes, (w - 9.0f) / 4.0f)) { cp.mode = static_cast<uint8_t>(m); changed = true; commitStep(); }
        if (ImGui::IsItemHovered()) Hint("STACK: the notes together.  ARP: one note after another.  STRUM: the notes rolled in quickly, like a guitar.  RHYTHM: the chord struck again at the RATE.");
    }
    // On a low screen (the 7-inch touch layout) the rows stand closer, or the STEPS cells would lie over the preset row of SOUND below.
    const bool tight = h < 262.0f;
    const float fy = a.y + (tight ? 48.0f : 58.0f);
    const float cw = (w - 8.0f) / 4.0f, cellH = tight ? 46.0f : 58.0f;   // RATE, GATE, OCTAVES, SMOOTH: a four like every other (CellFace.h)
    DrawFourFrame(dl, ImVec2(a.x, fy), ImVec2(a.x + w, fy + cellH));
    auto fourAt = [&](int i) { ImGui::SetCursorScreenPos(ImVec2(a.x + 5.0f + i * cw, fy + 3.0f)); };
    const bool arp = cp.mode == static_cast<uint8_t>(ChordPlayMode::Arp);
    const bool stack = cp.mode == static_cast<uint8_t>(ChordPlayMode::Stack);
    const char* rateLabel = cp.mode == static_cast<uint8_t>(ChordPlayMode::Strum) ? "SPREAD" : "RATE";
    {
        fourAt(0);
        float v = static_cast<float>(ChordPlayRateRank(cp.rate));   // format 25: the field walks the rates in musical order (1/16T between 1/32 and 1/16)
        ValueSpec sp; sp.lo = 0; sp.hi = kNumChordPlayRates - 1; sp.step = 0.05f; sp.wheel = 1; sp.def = static_cast<float>(ChordPlayRateRank(1)); sp.integer = true; sp.text = ChordPlayRateName(cp.rate); sp.caption = rateLabel; sp.height = cellH - 6.0f;
        const ValueResult r = ValueField("##prate", &v, sp, cw - 4.0f, !stack);
        if (r.started) commitStep();
        if (r.changed) { cp.rate = static_cast<uint8_t>(ChordPlayRateAt(static_cast<int>(std::lround(v)))); changed = true; }
        if (r.cancelled) cancelled = true;
        if (ImGui::IsItemHovered()) Hint(stack ? "RATE is for ARP, STRUM and RHYTHM." : "ARP / RHYTHM: one hit every %s note (T = triplet: 3 in the time of 2).  STRUM: the time from the first note to the last.", ChordPlayRateName(cp.rate));
    }
    {
        fourAt(1);
        float v = cp.gate;
        ValueSpec sp; sp.lo = 10; sp.hi = 100; sp.step = 0.5f; sp.wheel = 5; sp.def = 100; sp.integer = true; sp.unit = "%"; sp.box = true; sp.caption = "GATE"; sp.height = cellH - 6.0f;
        const ValueResult r = ValueField("##pgate", &v, sp, cw - 4.0f);
        if (r.started) commitStep();
        if (r.changed) { cp.gate = static_cast<uint8_t>(std::lround(v)); changed = true; }
        if (r.cancelled) cancelled = true;
        if (ImGui::IsItemHovered()) Hint("How long a note holds: 100 %% = until the next hit (STACK / STRUM: the whole chord), less = shorter, more air.");
    }
    {
        fourAt(2);
        float v = cp.octaves;
        ValueSpec sp; sp.lo = 1; sp.hi = 3; sp.step = 0.05f; sp.wheel = 1; sp.def = 1; sp.integer = true; sp.caption = "OCTAVES"; sp.height = cellH - 6.0f;
        const ValueResult r = ValueField("##poct", &v, sp, cw - 4.0f);
        if (r.started) commitStep();
        if (r.changed) { cp.octaves = static_cast<uint8_t>(std::lround(v)); changed = true; }
        if (r.cancelled) cancelled = true;
        if (ImGui::IsItemHovered()) Hint(arp ? "ARP climbs this many octaves." : "The chord doubled this many octaves up (6 voices at most).");
    }
    {   // SMOOTH VOICES
        const float bh = std::min(cellH - 6.0f - ImGui::GetTextLineHeight() - 3.0f, ImGui::GetTextLineHeight() + 14.0f), lh = ImGui::GetTextLineHeight();
        const ImVec2 p(a.x + 5.0f + 3.0f * cw, fy + 3.0f);
        ParamCellCenteredText(dl, p, ImVec2(p.x + cw - 4.0f, p.y + lh + 2.0f), "SMOOTH", vis::kTextDim, true);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + lh + 3.0f + (cellH - 6.0f - lh - 3.0f - bh) * 0.5f));
        bool sm = cp.smooth;
        if (ToggleButton(sm ? "ON##smooth" : "OFF##smooth", sm, ImVec2(cw - 4.0f, bh), ToggleTab())) { cp.smooth = !sm; changed = true; commitStep(); }
        if (ImGui::IsItemHovered()) Hint("SMOOTH VOICES: each chord takes the inversion nearest the chord before it, so the voices move as little as they can.");
    }
    const float oy = fy + cellH + (tight ? 4.0f : 8.0f);
    Text(dl, ImVec2(a.x, oy), vis::kTextDim, "ORDER", 11.0f);
    ImGui::SetCursorScreenPos(ImVec2(a.x, oy + 16));
    {
        int ord = cp.order;
        static const char* const kOrd[kNumChordPlayOrders] = {"UP", "DOWN", "UP-DN", "RND", "PEDAL"};
        ImGui::BeginDisabled(!(arp || cp.mode == static_cast<uint8_t>(ChordPlayMode::Strum)));
        if (Segmented("##pord", &ord, kOrd, kNumChordPlayOrders, (w - 2.0f * (kNumChordPlayOrders - 1)) / kNumChordPlayOrders)) { cp.order = static_cast<uint8_t>(ord); changed = true; commitStep(); }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("ARP and STRUM: which note comes first. UP-DN strums go down every second chord; RND is the same for the same chord every time. PEDAL (ARP): the lowest note comes back between all the others, 1-3-1-5-1-8 (STRUM plays it as UP).");
    }
    // format 25: STEPS, a pattern of notes and rests for ARP / RHYTHM (the mockup mockups/arp_pedal_steps/)
    const float sy = oy + (tight ? 42.0f : 52.0f);
    const bool stepsUse = arp || cp.mode == static_cast<uint8_t>(ChordPlayMode::Rhythm);
    {
        const char* kStepsHint = "STEPS: the ARP / RHYTHM pattern repeats every %d hits and starts again with each chord. Click a step: note or rest. Drag: paint. Right-click: ALL ON / INVERT / CLEAR. OFF = every hit plays.";
        Text(dl, ImVec2(a.x, sy + 4), stepsUse ? vis::kTextDim : ColorAlpha(vis::kTextDim, 140), "STEPS", 11.0f);
        ImGui::SetCursorScreenPos(ImVec2(a.x + 46.0f, sy));
        float v = cp.stepLen < 2 ? 1.0f : static_cast<float>(cp.stepLen);
        ValueSpec sp; sp.lo = 1; sp.hi = 16; sp.step = 0.05f; sp.wheel = 1; sp.def = 1; sp.integer = true; sp.text = cp.stepLen < 2 ? "OFF" : nullptr;
        const ValueResult r = ValueField("##psteps", &v, sp, 70.0f, stepsUse);
        if (r.started) commitStep();
        if (r.changed) { const int n = static_cast<int>(std::lround(v)); cp.stepLen = static_cast<uint8_t>(n < 2 ? 0 : n); changed = true; }
        if (r.cancelled) cancelled = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(kStepsHint, std::max<int>(2, cp.stepLen));
        {   // ROTATE (format 26): the figure (notes in ORDER and the rests) starts later around its loop, like EUCLID's ROTATE
            const float rx = a.x + 128.0f;
            Text(dl, ImVec2(rx, sy + 4), stepsUse ? vis::kTextDim : ColorAlpha(vis::kTextDim, 140), "ROTATE", 11.0f);
            const float fx = rx + TextW("ROTATE", 11.0f) + 8.0f;
            ImGui::SetCursorScreenPos(ImVec2(fx, sy));
            const int loop = cp.stepLen >= 2 ? cp.stepLen : 16;
            float rv = static_cast<float>(cp.rotate % loop);
            ValueSpec rs; rs.lo = 0; rs.hi = static_cast<float>(loop - 1); rs.step = 0.05f; rs.wheel = 1; rs.def = 0; rs.integer = true;
            const ValueResult rr = ValueField("##prot", &rv, rs, std::max(48.0f, a.x + w - fx), stepsUse);
            if (rr.started) commitStep();
            if (rr.changed) { cp.rotate = static_cast<uint8_t>(std::clamp<long>(std::lround(rv), 0, 15)); changed = true; }
            if (rr.cancelled) cancelled = true;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                Hint("ROTATE: the ARP / RHYTHM figure (the notes and the STEPS rests) moves %d hit(s) around its loop, like EUCLID's ROTATE. 0 = as written.", cp.rotate % loop);
        }
        const int n = cp.stepLen >= 2 ? cp.stepLen : 8;
        const bool live = stepsUse && cp.stepLen >= 2;
        const float cy = sy + (tight ? 34.0f : 36.0f), ch = 20.0f, gap = 3.0f;
        const float cellW = (w - gap * (n - 1)) / n;
        const int hitNow = live && app.sequencer.IsPlaying() && app.sequencer.PlayPatternIndex() == scene ? app.sequencer.PerfHitNow(app.chordLane) : -1;
        for (int i = 0; i < n; ++i) {
            const float x0 = a.x + i * (cellW + gap);
            char num[4]; std::snprintf(num, sizeof num, "%d", i + 1);
            Text(dl, ImVec2(x0 + cellW * 0.5f - TextW(num, 9.5f) * 0.5f, cy - 14.0f), ColorAlpha(vis::kTextDim, live ? 200 : 90), num, 9.5f);
            const bool on = cp.StepPlays(i - cp.rotate);   // the cells show the figure as it plays (turned by ROTATE)
            ImU32 col = on ? vis::kViolet : vis::kCell;
            if (!live) col = on ? ColorAlpha(vis::kViolet, 70) : ColorAlpha(vis::kCell, 120);
            dl->AddRectFilled(ImVec2(x0, cy), ImVec2(x0 + cellW, cy + ch), col, 3.0f);
            if (!on) dl->AddRect(ImVec2(x0, cy), ImVec2(x0 + cellW, cy + ch), vis::kLine, 3.0f);
            if (hitNow >= 0 && hitNow % n == i) dl->AddRect(ImVec2(x0, cy), ImVec2(x0 + cellW, cy + ch), vis::kPlaying, 3.0f, 0, 2.0f);
        }
        ImGui::SetCursorScreenPos(ImVec2(a.x, cy));
        ImGui::BeginDisabled(!live);
        ImGui::InvisibleButton("##pstepcells", ImVec2(w, ch));
        ImGui::EndDisabled();
        auto cellAt = [&]() { return std::clamp(static_cast<int>((ImGui::GetIO().MousePos.x - a.x) / (cellW + gap)), 0, n - 1); };
        if (live && ImGui::IsItemActivated()) {   // a click: this step flips, a drag paints the same on the steps it crosses (one undo step)
            const int i = cellAt();
            stepPaint_ = cp.StepPlays(i - cp.rotate) ? 0 : 1;
            commitStep();
        }
        if (live && ImGui::IsItemActive() && stepPaint_ >= 0) {
            const int i = cellAt();
            const uint16_t bit = static_cast<uint16_t>(1u << (((i - cp.rotate) % n + n) % n));   // the step of the pattern under this cell
            const uint16_t m = stepPaint_ ? static_cast<uint16_t>(cp.stepMask | bit) : static_cast<uint16_t>(cp.stepMask & ~bit);
            if (m != cp.stepMask) { cp.stepMask = m; changed = true; }
        }
        if (!ImGui::IsItemActive()) stepPaint_ = -1;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint(live ? kStepsHint : (stepsUse ? "STEPS is OFF: every hit plays. Set STEPS to 2..16 to make rests." : "STEPS is for ARP and RHYTHM."), n);
        if (live && ImGui::BeginPopupContextItem("##pstepsmenu")) {
            const uint16_t all = static_cast<uint16_t>((1u << n) - 1u);
            if (ImGui::MenuItem("ALL ON")) { commitStep(); cp.stepMask = 0xFFFF; changed = true; }
            if (ImGui::MenuItem("INVERT")) { commitStep(); cp.stepMask = static_cast<uint16_t>((cp.stepMask & ~all) | (~cp.stepMask & all)); changed = true; }
            if (ImGui::MenuItem("CLEAR")) { commitStep(); cp.stepMask = static_cast<uint16_t>(cp.stepMask & ~all); changed = true; }
            ImGui::EndPopup();
        }
    }
    ImGui::PopID();
    if (started) {
        SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB PLAY");
        app.PushUndo();
    }
    if (changed || cancelled) {
        SceneLock lock(app.sequencer.PatternMutex(), "CHORD LAB PLAY");
        if (cancelled) app.DropLastUndo();
        cp.Clamp();
        ChordPlayOf(pat, app.chordLane) = cp;
    }

    // what the chord of this place sounds like through PLAY (the same events the sequencer plays), over up to two bars
    const float py = sy + 66.0f, ph = std::min(110.0f, h - (py - a.y) - 22.0f);
    if (ph < 40.0f) return py;
    const ImVec2 pa(a.x, py), pb(a.x + w, py + ph);
    dl->AddRectFilled(pa, pb, IM_COL32(22, 24, 31, 255), 6.0f);
    dl->AddRect(pa, pb, vis::kLine, 6.0f);
    int bi = slot.block >= 0 ? slot.block : (blocks.empty() ? -1 : 0);
    if (bi < 0) { Text(dl, ImVec2(pa.x + 10, pa.y + ph * 0.5f - 7), vis::kTextDim, "put a chord in the loop to see it played", 11.5f); return pb.y; }
    const Blk& b = blocks[static_cast<size_t>(bi)];
    const Step& st = jam.steps[static_cast<size_t>(b.start)];
    ChordPerf c;
    c.play = ChordPlayOf(pat, app.chordLane);
    ChordPlay one = c.play; one.octaves = 1; one.smooth = false;
    int8_t base[kMaxChordVoices];
    const int baseN = ChordPerfVoice(st.chordNotes.data(), st.chordSize, one, nullptr, 0, base);
    c.count = ChordPerfVoice(base, baseN, c.play, nullptr, 0, c.notes.data());
    c.span = std::min(b.len, 2 * PerBar(pat));
    c.rate = ChordPerfRateSteps(c.play, pat.stepsPerBeat);
    struct NoteBar { double t0, t1; int note; };
    std::vector<NoteBar> bars;
    double onAt[kMaxChordVoices]; int onNote[kMaxChordVoices];
    for (int v = 0; v < kMaxChordVoices; ++v) { onAt[v] = -1.0; onNote[v] = 0; }
    auto close = [&](int v, double t) { if (onAt[v] >= 0.0) { bars.push_back({onAt[v], t, onNote[v]}); onAt[v] = -1.0; } };
    for (int t = 0; t <= static_cast<int>(c.span); ++t)   // one step at a time, as the sequencer asks (a fast ARP has more events than one call holds)
        ChordPerfEvents(c, t, t + 1.0, [&](const ChordPerfEvent& e) {
            if (e.on) { close(e.voice, e.at); onAt[static_cast<size_t>(e.voice)] = e.at; onNote[static_cast<size_t>(e.voice)] = e.note; }
            else if (e.voice < 0) { for (int v = 0; v < kMaxChordVoices; ++v) close(v, e.at); }
            else close(e.voice, e.at);
        });
    for (int v = 0; v < kMaxChordVoices; ++v) close(v, c.span);
    if (bars.empty()) return pb.y;
    int lo = 127, hi = 0;
    for (const NoteBar& nb : bars) { lo = std::min(lo, nb.note); hi = std::max(hi, nb.note); }
    const int rows = std::max(1, hi - lo + 1);
    const float ix0 = pa.x + 8, ix1 = pb.x - 8, iy0 = pa.y + 8, iy1 = pb.y - 8;
    const float rowH = std::min(10.0f, (iy1 - iy0) / rows);
    const float midY = (iy0 + iy1) * 0.5f;
    const int perBeat = PerBeat(pat);
    for (int s = perBeat; s < static_cast<int>(c.span); s += perBeat) {   // the beats
        const float x = ix0 + (ix1 - ix0) * static_cast<float>(s / c.span);
        dl->AddLine(ImVec2(x, iy0), ImVec2(x, iy1), IM_COL32(255, 255, 255, 14), 1.0f);
    }
    for (const NoteBar& nb : bars) {
        const float x0 = ix0 + (ix1 - ix0) * static_cast<float>(nb.t0 / c.span), x1 = ix0 + (ix1 - ix0) * static_cast<float>(nb.t1 / c.span);
        const float yc = midY + (static_cast<float>(lo + hi) * 0.5f - nb.note) * rowH;
        dl->AddRectFilled(ImVec2(x0, yc - rowH * 0.42f), ImVec2(std::max(x0 + 2.0f, x1 - 1.0f), yc + rowH * 0.42f), vis::kViolet, 2.0f);
    }
    if (c.play.stepLen >= 2 && (c.play.mode == static_cast<uint8_t>(ChordPlayMode::Arp) || c.play.mode == static_cast<uint8_t>(ChordPlayMode::Rhythm)))
        for (int k = 0; k * c.rate < c.span; ++k) {   // STEPS: the rests, dashed on the lowest row, so the rhythm reads at a glance
            if (c.play.StepPlays(k - c.play.rotate)) continue;
            const double t0 = k * c.rate, t1 = std::min(c.span, t0 + c.rate * std::clamp<int>(c.play.gate, 10, 100) / 100.0);
            const float x0 = ix0 + (ix1 - ix0) * static_cast<float>(t0 / c.span), x1 = ix0 + (ix1 - ix0) * static_cast<float>(t1 / c.span);
            const float yc = midY + (static_cast<float>(hi - lo) * 0.5f) * rowH;
            for (float x = x0; x < x1 - 1.0f; x += 4.0f) {
                dl->AddLine(ImVec2(x, yc - rowH * 0.42f), ImVec2(std::min(x + 2.0f, x1 - 1.0f), yc - rowH * 0.42f), vis::kLineHi, 1.0f);
                dl->AddLine(ImVec2(x, yc + rowH * 0.42f), ImVec2(std::min(x + 2.0f, x1 - 1.0f), yc + rowH * 0.42f), vis::kLineHi, 1.0f);
            }
        }
    char cap[96];
    {
        const ChordPlay& pc = ChordPlayOf(pat, app.chordLane);
        const bool arpC = pc.mode == static_cast<uint8_t>(ChordPlayMode::Arp), stepsC = pc.stepLen >= 2 && (arpC || pc.mode == static_cast<uint8_t>(ChordPlayMode::Rhythm));
        std::snprintf(cap, sizeof cap, "%s \xC2\xB7 %s%s%s%s", LabChordFromNotes(st.chordNotes.data(), st.chordSize).name.c_str(), ChordPlayModeName(pc.mode),
                      arpC && pc.order == 4 ? " \xC2\xB7 PEDAL" : "", stepsC ? " \xC2\xB7 " : "", stepsC ? (std::to_string(pc.stepLen) + " STEPS").c_str() : "");
    }
    Text(dl, ImVec2(pa.x, pb.y + 4), vis::kTextDim, cap, 11.0f);
    return pb.y + 20.0f;
}

void ChordLabPanel::Draw(AppState& app, float W, float H) {
    if (!opened_) { opened_ = true; Rebuild(app); selBlock_ = -1; labMark_ = app.UndoMark(); abBefore_ = false; liveSerial_ = app.sequencer.LiveChordSerial(app.chordLane); liveWait_ = false; lane_ = app.chordLane; }
    FollowLane(app);
    if (!abBefore_) {   // which chords are shown: the edited slot (bank on) or the scene's own (bank off, nothing changed yet)
        const int now = app.project.ChordBankOn(app.chordLane) ? std::clamp(app.project.ChordSceneEdit(app.chordLane), 0, kNumChordScenes - 1) : -1;
        if (now != jam_) { jam_ = now; selBlock_ = -1; }
    } else if (app.project.ChordBankOn(app.chordLane)) abBefore_ = false;   // something else switched the bank on (undo, a pad): B again
    Rebuild(app);
    TakeLiveChord(app);
    if (auditionUntil_ > 0.0 && ImGui::GetTime() > auditionUntil_) { app.engine.ChordAuditionOff(); auditionUntil_ = 0.0; }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const int scene = SceneShown(app);
    const Pattern& pat = app.project.patterns[static_cast<size_t>(scene)];
    const int perBar = PerBar(pat), perBeat = PerBeat(pat);
    const int key = app.project.randomizerKeyRoot, scale = app.project.randomizerScale;
    ImGui::PushFont(nullptr, 14.0f);

    DrawHeader(app, dl, o, W, scene);
    const float top = 36.0f;
    if (soundView_) {
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + top));
        ImGui::BeginChild("##chordsound", ImVec2(W, std::max(60.0f, H - top - 2.0f)), ImGuiChildFlags_None, ImGuiWindowFlags_None);
        if (soundBody_) soundBody_(app);
        ImGui::EndChild();
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
        ImGui::Dummy(ImVec2(W, H));
        return;
    }
    // C2: HARMONY and THE LOOP on the left, WHAT FITS in the middle, PLAY and under it the short SOUND column on the right
    // Narrow (the Pi touch layout, about 1000 points): WHAT FITS and PLAY + SOUND share the right column, a switch on top of it
    // picks which one is shown (approved mockup pi_touch_v3, CHORDS).
    const bool narrow = W < kNarrowW;
    const float playW = narrow ? 0.0f : std::clamp(W * 0.22f, 260.0f, 400.0f);
    const float leftW = narrow ? std::clamp(W * 0.55f, 480.0f, 900.0f) : std::clamp((W - playW) * 0.57f, 480.0f, 900.0f);
    const float midX = leftW + 20.0f, playX = narrow ? midX : W - playW, midW = narrow ? W - midX : std::max(280.0f, playX - 20.0f - midX);
    dl->AddLine(ImVec2(o.x + midX - 10, o.y + top), ImVec2(o.x + midX - 10, o.y + H - 4), vis::kLine, 1.0f);
    if (!narrow) dl->AddLine(ImVec2(o.x + playX - 10, o.y + top), ImVec2(o.x + playX - 10, o.y + H - 4), vis::kLine, 1.0f);

    Track& jt = JamTrack(app);   // A BEFORE: the bank is off, so this is the scene's own chord track (shown, not edited)
    const std::vector<Blk> blocks = Blocks(jt);
    if (selBlock_ >= static_cast<int>(blocks.size())) selBlock_ = -1;
    const Slot slot = AdviceSlot(app, jt, blocks);
    RefreshMatch(app, slot.start, slot.len);
    const bool readOnly = abBefore_;

    // what sounds now (the white frame)
    unsigned nowMask = 0; int nowRoot = -1;
    const int loopSteps = TrackLoop(jt, pat);
    if (app.sequencer.IsPlaying()) {
        const int pos = app.sequencer.ChordLoopPos(loopSteps, app.chordLane);
        for (const Blk& b : blocks) if (pos >= b.start && pos < b.start + b.len) {
            const Step& st = jt.steps[static_cast<size_t>(b.start)];
            const LabChord lc = LabChordFromNotes(st.chordNotes.data(), st.chordSize);
            nowMask = LabMask(lc); nowRoot = lc.root;
        }
    }

    // ---- 1 HARMONY: the palette
    float y = top;
    Text(dl, ImVec2(o.x + 2, o.y + y + 4), vis::kTextDim, "HARMONY \xC2\xB7 WHAT SOUNDS", 12.0f);
    {
        ImGui::SetCursorScreenPos(ImVec2(o.x + 170, o.y + y));
        int nine = nine_ ? 1 : 0;
        static const char* const kNine[2] = {"7THS", "9THS"};
        if (Segmented("##nine", &nine, kNine, 2, 58.0f)) nine_ = nine == 1;
        if (ImGui::IsItemHovered()) Hint("The second row: 7th chords (four voices) or 9th chords (five). A chord can use up to six voices.");
    }
    y += 30.0f;
    const float rowLabelW = 70.0f, gap = 5.0f;
    const float chipW = (leftW - rowLabelW - gap * 6) / 7.0f;
    for (int c = 0; c < 7; ++c) {
        const char* rn = LabRomanDegree(c + 1, true);
        Text(dl, ImVec2(o.x + rowLabelW + c * (chipW + gap) + chipW * 0.5f - TextW(rn, 11.0f) * 0.5f, o.y + y), vis::kTextDim, rn, 11.0f);
    }
    const float palTop = y + 16.0f;
    const float loopMinH = 205.0f;   // C3: the strip of the sequencer (ruler, Kick, chords, three rows of notes)
    const float chipH = std::clamp((H - palTop - 26.0f - loopMinH - gap * 3) / 4.0f, 24.0f, 48.0f);
    static const char* kRowName[4] = {"TRIADS", "7THS", "SUS \xC2\xB7 ADD", "BORROWED"};
    const char* rowNames[4] = {kRowName[0], nine_ ? "9THS" : kRowName[1], kRowName[2], kRowName[3]};
    int clickedRow = -1, clickedCol = -1; bool dbl = false;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    for (int r = 0; r < 4; ++r) {
        const float cy = palTop + r * (chipH + gap);
        Text(dl, ImVec2(o.x + 2, o.y + cy + chipH * 0.5f - 7), vis::kTextDim, rowNames[r], 11.0f);
        for (int c = 0; c < 7; ++c) {
            const LabChord* chip = nullptr;
            for (const LabChord& x : pal_) if (x.row == r && x.col == c) chip = &x;
            if (!chip) continue;
            const LabFn fn = LabFunctionOf(*chip, key, scale);
            const ImVec2 a(o.x + rowLabelW + c * (chipW + gap), o.y + cy), b(a.x + chipW, a.y + chipH);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(r * 10 + c);
            ImGui::InvisibleButton("##chip", ImVec2(chipW, chipH));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked(0)) { clickedRow = r; clickedCol = c; if (ImGui::IsMouseDoubleClicked(0)) dbl = true; }
            if (!readOnly && ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 5.0f) && dragRow_ < 0) { dragRow_ = r; dragCol_ = c; }
            const bool sel = r == selRow_ && c == selCol_;
            const bool sounding = nowRoot >= 0 && chip->root == nowRoot && LabMask(*chip) == nowMask;
            ImU32 fill = FnFill(fn);
            if (hov) fill = IM_COL32(std::min(255, static_cast<int>((fill >> IM_COL32_R_SHIFT) & 0xFF) + 22), std::min(255, static_cast<int>((fill >> IM_COL32_G_SHIFT) & 0xFF) + 22), std::min(255, static_cast<int>((fill >> IM_COL32_B_SHIFT) & 0xFF) + 22), 255);
            dl->AddRectFilled(a, b, fill, 5.0f);
            if (chip->degree == 0) DashedRect(dl, a, b, FnEdge(fn)); else dl->AddRect(a, b, FnEdge(fn), 5.0f);
            if (sounding) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(255, 255, 255, 235), 5.0f, 0, 2.0f);
            if (sel) dl->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), vis::kAccent, 6.0f, 0, 2.0f);
            Text(dl, ImVec2(a.x + 7, a.y + chipH * 0.5f - (chipH >= 32 ? 11 : 9)), IM_COL32(236, 232, 255, 255), chip->name.c_str(), chipH >= 32 ? 15.0f : 13.0f);
            const float rw2 = TextW(chip->roman.c_str(), 10.0f);
            Text(dl, ImVec2(b.x - rw2 - 5, a.y + 3), IM_COL32(200, 196, 230, 200), chip->roman.c_str(), 10.0f);
            if (mel_.notes > 0) Bar(dl, ImVec2(a.x + 7, b.y - 6), (chipW - 14) * 0.62f, 3.0f, chip->fit, IM_COL32(236, 236, 245, 230));
            if (hov && !ImGui::IsMouseDown(0)) {
                char fit[80] = "";
                if (mel_.notes > 0) std::snprintf(fit, sizeof fit, "  -  holds %d of %d notes in bar %d", chip->covered, mel_.notes, slot.start / perBar + 1);
                Hint("%s (%s, %s)%s%s  -  click: hear it (while the loop plays: it sounds from the next beat)  -  drag it into the loop  -  double-click: put it in bar %d",
                     chip->name.c_str(), chip->roman.c_str(), LabFnName(fn), chip->degree == 0 ? ", borrowed" : "", fit, slot.start / perBar + 1);
            }
            ImGui::PopID();
        }
    }
    if (clickedRow >= 0) {
        Select(clickedRow, clickedCol);
        for (const LabChord& c : pal_) if (c.row == clickedRow && c.col == clickedCol) {
            if (dbl && !readOnly) { liveWait_ = false; Place(app, c, slot.start, slot.len); if (!app.sequencer.IsPlaying()) Audition(app, c); }
            else Hear(app, c);
        }
    }
    {   // legend
        const float ly = palTop + 4 * (chipH + gap) + 2.0f;
        float lx = o.x + 2;
        const LabFn fns[3] = {LabFn::Home, LabFn::Away, LabFn::Tension};
        for (LabFn f : fns) {
            dl->AddRectFilled(ImVec2(lx, o.y + ly + 2), ImVec2(lx + 26, o.y + ly + 13), FnFill(f), 3.0f);
            Text(dl, ImVec2(lx + 31, o.y + ly), vis::kTextDim, LabFnName(f), 11.0f);
            lx += 31 + TextW(LabFnName(f), 11.0f) + 14;
        }
        Text(dl, ImVec2(lx + 4, o.y + ly), vis::kTextDim, "dashed = borrowed    white frame = sounding now    bar = notes it holds", 11.0f);
    }

    // ---- 2 THE LOOP. C3 chord grid: a piece of the sequencer. The same pages of 16 steps (12 on the triplet grids), the same step
    // numbers and the same page as the grid of LIVE (AppState::deskStepPage), the chord track's own length (TrackLoop), Kick above
    // the chords and the notes WHAT FITS reads below them. Nothing changes width when a chord is clicked, dropped or recorded.
    const float loopTop = palTop + 4 * (chipH + gap) + 24.0f;
    const int gridSpb = ClampGrid(pat.stepsPerBeat);
    const int pageSteps = PageStepsFor(gridSpb), groupSteps = GroupStepsFor(gridSpb);
    int maxLen = pat.masterLength;   // the pages of the sequencer (SequencerPanel::Draw counts them the same way)
    for (int ti = 0; ti < kNumTracks; ++ti) { const Track& t = app.StepTrack(pat, ti); if (t.useOwnLength) maxLen = std::max(maxLen, t.length); }
    const int numPages = std::max(1, (maxLen + pageSteps - 1) / pageSteps);
    app.deskStepPage = std::clamp(app.deskStepPage, 0, numPages - 1);
    const int base = app.deskStepPage * pageSteps;
    {
        char hd[64];
        if (loopSteps % perBar == 0) std::snprintf(hd, sizeof hd, "THE LOOP \xC2\xB7 %d BAR%s", loopSteps / perBar, loopSteps / perBar == 1 ? "" : "S");
        else std::snprintf(hd, sizeof hd, "THE LOOP \xC2\xB7 %d STEPS", loopSteps);
        Text(dl, ImVec2(o.x + 2, o.y + loopTop + 4), vis::kTextDim, hd, 12.0f);
        ImGui::SetCursorScreenPos(ImVec2(o.x + 130, o.y + loopTop));
        ImGui::BeginDisabled(readOnly);
        const auto& progs = AllChordProgressions();
        ImGui::SetNextItemWidth(130.0f);
        if (ChoiceBegin("##startfrom", "START FROM...")) {
            for (int i = 0; i < static_cast<int>(progs.size()); ++i) if (ImGui::Selectable(progs[static_cast<size_t>(i)].name, false)) StartFrom(app, i);
            ChoiceEnd();
        }
        if (ImGui::IsItemHovered()) Hint("Start the loop from a typical progression, in this key. It is fitted into the loop (shorter chords when it does not fit).");
        ImGui::SameLine(0, 4);
        {
            const bool rec = recLive_;
            if (rec) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(170, 40, 48, 255));
            if (MiniButton(rec ? "\xE2\x97\x8F REC WHAT I PLAY" : "\xE2\x97\x8B REC WHAT I PLAY", 150.0f)) recLive_ = !recLive_;
            if (rec) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) Hint("While the loop plays, a click on a chord sounds from the next beat until the next chord of the loop. With REC on, every chord you play that way is written into the loop where it sounded (each one undoable). The loop keeps its length.");
        }
        ImGui::SameLine(0, 4);
        if (MiniButton("EMPTY", 58.0f)) ClearJam(app);
        if (ImGui::IsItemHovered()) Hint("Take every chord out of the loop (undoable). The scene's own chords and the length of the loop are not touched.");
        ImGui::SameLine(0, 4);
        const char* dls[3] = {"1/2 BAR", "1 BAR", "2 BARS"};
        ImGui::SetNextItemWidth(84.0f);
        Choice("##newlen", &defLen_, dls, 3, 84.0f);
        if (ImGui::IsItemHovered()) Hint("Length of a chord that is dropped into the loop. Drag the orange edge of a chord to change it afterwards.");
        ImGui::EndDisabled();
    }
    {   // the second row: the page of steps (the same as on LIVE) and LEN of the chord loop
        ImGui::SetCursorScreenPos(ImVec2(o.x + 2, o.y + loopTop + 28.0f));
        const bool canPrev = app.deskStepPage > 0, canNext = app.deskStepPage < numPages - 1;
        ImGui::BeginDisabled(!canPrev);
        if (ArrowKey("##<loopPgPrev", ImGuiDir_Left)) app.deskStepPage--;
        ImGui::EndDisabled();
        ImGui::SameLine(0, 6);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("STEPS %d-%d", base + 1, std::min(base + pageSteps, std::max(maxLen, base + 1)));
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!canNext);
        if (ArrowKey("##>loopPgNext", ImGuiDir_Right)) app.deskStepPage++;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("The page of steps: the same page as the grid of LIVE.");
        if (numPages > 1) { ImGui::SameLine(0, 10); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("page %d/%d", app.deskStepPage + 1, numPages); }
        ImGui::SameLine(0, 18);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("LEN");
        ImGui::SameLine(0, 6);
        char lenTxt[40];
        if (jt.useOwnLength) std::snprintf(lenTxt, sizeof lenTxt, "%d \xC2\xB7 OWN", loopSteps);
        else std::snprintf(lenTxt, sizeof lenTxt, "%d = SCENE", loopSteps);
        ImGui::BeginDisabled(readOnly);
        ImGui::SetNextItemWidth(110.0f);
        if (ChoiceBegin("##looplen", lenTxt)) {
            char it[48]; std::snprintf(it, sizeof it, "Same as the scene (%d)", pat.masterLength);
            if (ImGui::Selectable(it, !jt.useOwnLength)) SetLoopLen(app, 0);
            static const int kBars[4] = {1, 2, 4, 8};
            for (int nb : kBars) {
                const int len = nb * perBar;
                if (len > kMaxSteps) break;
                std::snprintf(it, sizeof it, "%d bar%s (%d)", nb, nb == 1 ? "" : "s", len);
                if (ImGui::Selectable(it, jt.useOwnLength && jt.length == len)) SetLoopLen(app, len);
            }
            ChoiceEnd();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) Hint("Length of the chord loop. = SCENE: as long as the scene (it follows the scene's LEN), so the chords meet the same notes every time round. A length of its own is the track length of the Chord row in the sequencer; chords past the end stay but are not played.");
    }
    const float bx0 = o.x + 2, bx1 = o.x + leftW - 2;
    const float rulerY = o.y + loopTop + 58.0f, gridTop = rulerY + 15.0f, gridBot = o.y + H - 4.0f;
    const float labelW = 50.0f, cellGap = 2.0f, groupGap = 6.0f;
    const float cellW = std::max(6.0f, CellWidthFor(bx1 - bx0, labelW, cellGap, groupGap, pageSteps, groupSteps));
    const PageGeom geom{bx0 + labelW, cellW, cellGap, groupGap, base, pageSteps, groupSteps};
    const int pageEnd = base + pageSteps;
    auto stepAtX = [&](float x) { return base + geom.ColAtX(x); };
    // the part of the steps [s0, s1) on this page, as screen x; false when none of it is here
    auto spanX = [&](int s0, int s1, float& x0, float& x1) {
        const int a = std::max(s0, base), e = std::min(s1, pageEnd);
        if (a >= e) return false;
        x0 = geom.X(a - base); x1 = geom.X(e - 1 - base) + cellW;
        return true;
    };
    const float rowsH = std::max(0.0f, gridBot - gridTop);
    const float kickH = std::clamp(rowsH * 0.06f, 12.0f, 16.0f), noteH = std::clamp(rowsH * 0.06f, 10.0f, 16.0f), rowGap = 3.0f;
    const float kickTop = gridTop;
    const float lineTop = kickTop + kickH + 6.0f, lineH = std::clamp((gridBot - gridTop) * 0.12f, 12.0f, 24.0f);   // the tension line above the chords
    const float blkTop = lineTop + lineH + 4.0f;
    const float notesTop = gridBot - kSynthRows * (noteH + rowGap) + rowGap;
    const float blkBot = std::max(blkTop + 30.0f, notesTop - 6.0f);
    for (int c = 0; c < pageSteps; ++c) {   // the step numbers, as on the grid of LIVE
        char n[16]; std::snprintf(n, sizeof n, "%d", base + c + 1);
        Text(dl, ImVec2(geom.X(c) + 2, rulerY), c % groupSteps == 0 ? vis::kText : vis::kTextDim, n, c % groupSteps == 0 ? 11.0f : 10.0f);
    }
    auto cellCol = [&](int s) { return s >= loopSteps ? IM_COL32(22, 23, 30, 255) : (((s / groupSteps) & 1) ? IM_COL32(36, 38, 52, 255) : IM_COL32(42, 44, 58, 255)); };
    auto rowLabel = [&](float y, float h, const std::string& name, ImU32 col) { Text(dl, ImVec2(bx0, y + h * 0.5f - 6.0f), col, name.c_str(), 11.0f); };
    {   // Kick (shown, not edited here)
        const Track& kt = app.StepTrack(pat, 0);
        rowLabel(kickTop, kickH, TrackDisplayName(kt), vis::kTextDim);
        const int klen = TrackLoopSteps(kt, pat);
        const int ktspb = TrackGrid(kt, pat), sspb = ClampGrid(pat.stepsPerBeat);   // format 23: an own grid is shown at the scene step it falls in
        for (int c = 0; c < pageSteps; ++c) {
            const int st = base + c;
            bool hit = false;
            for (int k = (st * ktspb + sspb - 1) / sspb; k * sspb < (st + 1) * ktspb && !hit; ++k) hit = k < klen && k < kMaxSteps && kt.steps[static_cast<size_t>(k)].active;
            dl->AddRectFilled(ImVec2(geom.X(c), kickTop), ImVec2(geom.X(c) + cellW, kickTop + kickH), hit ? TrackColor(0) : cellCol(st), 3.0f);
        }
    }
    for (int r = 0; r < kSynthRows; ++r) {   // the notes under the chords (BASS / SYN 2 / SYN 3; the ones WHAT FITS reads are bright)
        const int ti = kNumDrumTracks + r;
        const Track& t = app.StepTrack(pat, ti);
        const float y = notesTop + r * (noteH + rowGap);
        const bool used = (srcMask_ & (1 << r)) != 0;
        rowLabel(y, noteH, TrackDisplayName(t), used ? vis::kTextDim : IM_COL32(90, 90, 104, 255));
        for (int c = 0; c < pageSteps; ++c) dl->AddRectFilled(ImVec2(geom.X(c), y), ImVec2(geom.X(c) + cellW, y + noteH), cellCol(base + c), 2.0f);
        const int tlen = TrackLoopSteps(t, pat);
        const int tspb = TrackGrid(t, pat), sspb2 = ClampGrid(pat.stepsPerBeat);   // format 23: own steps drawn at their scene steps
        const ImU32 col = (TrackColor(ti) & ~IM_COL32_A_MASK) | (static_cast<ImU32>(used ? 230 : 90) << IM_COL32_A_SHIFT);
        for (int j = 0; j < std::min(tlen, kMaxSteps); ++j) {
            const Step& st = t.steps[static_cast<size_t>(j)];
            if (!st.active) continue;
            float x0, x1;
            const int sFrom = j * sspb2 / tspb, sTo = std::max(sFrom + 1, (j + StepSpan(st, j, tlen)) * sspb2 / tspb);
            if (spanX(sFrom, sTo, x0, x1)) dl->AddRectFilled(ImVec2(x0, y + 1), ImVec2(x1, y + noteH - 1), col, 2.0f);
        }
    }
    rowLabel(blkTop, blkBot - blkTop, app.chordLane == 1 ? "Chord 2" : "Chord", IM_COL32(201, 184, 255, 255));
    for (int c = 0; c < pageSteps; ++c) dl->AddRectFilled(ImVec2(geom.X(c), blkTop), ImVec2(geom.X(c) + cellW, blkBot), cellCol(base + c), 3.0f);
    if (loopSteps > base && loopSteps < pageEnd) {   // the end of the loop on this page
        const float ex = geom.X(loopSteps - base) - (cellGap + ((loopSteps - base) % groupSteps == 0 ? groupGap : 0.0f)) * 0.5f;
        dl->AddLine(ImVec2(ex, rulerY), ImVec2(ex, gridBot), vis::kAccent, 1.5f);
    }
    Text(dl, ImVec2(bx1 - TextW("tension", 10.0f) - 4, lineTop - 2), vis::kTextDim, "tension", 10.0f);
    Text(dl, ImVec2(bx1 - TextW("home", 10.0f) - 4, lineTop + lineH - 10), vis::kTextDim, "home", 10.0f);
    {   // the tension line: one level per chord (home low, tension high)
        ImVec2 last(-1, -1);
        for (const Blk& b : blocks) {
            const Step& st = jt.steps[static_cast<size_t>(b.start)];
            LabChord lc = LabChordFromNotes(st.chordNotes.data(), st.chordSize);
            int deg = 0; for (const LabChord& pc : pal_) if (pc.root == lc.root && LabMask(pc) == LabMask(lc)) { deg = pc.degree; break; }
            lc.degree = deg;
            float x0, x1;
            if (!spanX(b.start, b.start + b.len, x0, x1)) { last = ImVec2(-1, -1); continue; }
            const float lv = LabFnLevel(LabFunctionOf(lc, key, scale));
            const float yy = lineTop + lineH * (1.0f - lv);
            if (last.x >= 0) dl->AddLine(last, ImVec2(x0, yy), vis::kViolet, 2.0f);
            dl->AddLine(ImVec2(x0, yy), ImVec2(x1, yy), vis::kViolet, 2.0f);
            last = ImVec2(x1, yy);
        }
    }
    const bool overLoop = !readOnly && mouse.x >= geom.x0 && mouse.x <= bx1 && mouse.y >= blkTop - 8.0f && mouse.y <= blkBot + 8.0f;
    if (moveBlk_ >= static_cast<int>(blocks.size()) || readOnly) moveBlk_ = -1;
    int newSel = -2;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const Blk& b = blocks[i];
        float x0, x1;
        if (!spanX(b.start, b.start + b.len, x0, x1)) continue;   // on another page
        const bool startsHere = b.start >= base, endsHere = b.start + b.len <= pageEnd;
        const Step& st = jt.steps[static_cast<size_t>(b.start)];
        LabChord lc = LabChordFromNotes(st.chordNotes.data(), st.chordSize);
        std::string roman;
        for (const LabChord& pc : pal_) if (pc.root == lc.root && LabMask(pc) == LabMask(lc)) { lc.degree = pc.degree; roman = pc.roman; break; }
        const LabFn fn = LabFunctionOf(lc, key, scale);
        const ImVec2 a(x0, blkTop), e(x1, blkBot);
        const bool past = b.start >= loopSteps;   // after the end of the loop: kept, not played
        const bool editEdge = !readOnly && endsHere;
        ImGui::SetCursorScreenPos(a);
        const ImGuiID blkMenuId = ImGui::GetID("##blkmenu");   // the id BeginPopup("##blkmenu") below uses (outside the PushID of the block)
        ImGui::PushID(1000 + static_cast<int>(i));
        ImGui::InvisibleButton("##blk", ImVec2(std::max(4.0f, e.x - a.x - (editEdge ? 8.0f : 0.0f)), e.y - a.y));
        const bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(0)) newSel = static_cast<int>(i);
        if (!readOnly && ImGui::IsItemClicked(1)) { selBlock_ = static_cast<int>(i); ImGui::OpenPopup(blkMenuId); }
        if (!readOnly && ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 4.0f) && moveBlk_ < 0 && resizeBlk_ < 0) {
            moveBlk_ = static_cast<int>(i);
            moveGrab_ = stepAtX(ImGui::GetIO().MouseClickedPos[0].x) - b.start;
        }
        if (hov || moveBlk_ == static_cast<int>(i)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool sel = selBlock_ == static_cast<int>(i);
        const float ra = startsHere ? 5.0f : 0.0f;
        dl->AddRectFilled(a, e, FnFill(fn), ra);
        if (lc.degree == 0) DashedRect(dl, a, e, FnEdge(fn)); else dl->AddRect(a, e, FnEdge(fn), ra);
        if (past) dl->AddRectFilled(a, e, IM_COL32(16, 17, 22, 170), ra);
        if (moveBlk_ == static_cast<int>(i)) dl->AddRectFilled(a, e, IM_COL32(16, 17, 22, 140), ra);   // where it was
        if (sel) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(e.x + 1, e.y + 1), vis::kAccent, ra, 0, 2.0f);
        dl->PushClipRect(a, ImVec2(e.x - 2, e.y), true);
        Text(dl, ImVec2(a.x + 6, a.y + 4), vis::kText, startsHere ? lc.name.c_str() : (lc.name + " \xE2\x80\xA6").c_str(), e.y - a.y > 40.0f ? 17.0f : 14.0f);
        {
            char sub[64]; const float bars = static_cast<float>(b.len) / perBar;
            const std::string rn = roman.empty() ? std::string("") : roman + " \xC2\xB7 ";
            if (past) std::snprintf(sub, sizeof sub, "after the loop end: not played");
            else if (bars >= 1.0f && std::fabs(bars - std::round(bars)) < 0.01f) std::snprintf(sub, sizeof sub, "%s%d bar%s", rn.c_str(), static_cast<int>(std::round(bars)), std::round(bars) == 1.0f ? "" : "s");
            else { const int n = std::max(1, b.len), g = std::gcd(n, perBar); std::snprintf(sub, sizeof sub, "%s%d/%d bar", rn.c_str(), n / g, perBar / g); }
            if (e.y - a.y > 44.0f) Text(dl, ImVec2(a.x + 6, a.y + 25), IM_COL32(200, 196, 230, 220), sub, 11.0f);
        }
        {   // the notes under THIS chord that THIS chord holds
            LabChord tmp = lc;
            const LabMelody under = LabMelodyFromRange(pat, SrcTracks(), b.start, b.start + b.len);
            LabFitOne(tmp, under);
            const float w = e.x - a.x - 12.0f;
            if (under.notes > 0 && e.y - a.y > 56.0f) {
                Bar(dl, ImVec2(a.x + 6, e.y - 12), std::min(60.0f, w * 0.3f), 3.0f, tmp.fit, vis::kTeal);
                char fb[32]; std::snprintf(fb, sizeof fb, "%d of %d notes", tmp.covered, under.notes);
                if (w > 140.0f) Text(dl, ImVec2(a.x + 12 + std::min(60.0f, w * 0.3f), e.y - 18), IM_COL32(214, 210, 236, 230), fb, 11.0f);
            }
        }
        dl->PopClipRect();
        if (hov && !ImGui::IsMouseDown(0)) Hint("%s (%s)  -  click: select it (WHAT FITS shows what could stand here)  -  drag: move it (Option copies)  -  drag the orange edge: length  -  Left / Right: move the selected chord by a step  -  right-click: length, split, delete", lc.name.c_str(), LabFnName(fn));
        if (editEdge) {   // the length handle (on the page where the chord ends)
            const ImVec2 ha(e.x - 7, a.y), hb(e.x, e.y);
            ImGui::SetCursorScreenPos(ha);
            ImGui::InvisibleButton("##edge", ImVec2(7.0f, e.y - a.y));
            const bool hh = ImGui::IsItemHovered() || resizeBlk_ == static_cast<int>(i);
            if (ImGui::IsItemHovered()) { ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); if (!ImGui::IsMouseDown(0)) Hint("Drag to make the chord longer or shorter, step by step. The next chord gives way."); }
            dl->AddRectFilled(ImVec2(ha.x + 1, ha.y + 8), ImVec2(hb.x - 1, hb.y - 8), hh ? vis::kAccentHi : vis::kAccent, 3.0f);
            if (ImGui::IsItemActivated() && moveBlk_ < 0) { resizeBlk_ = static_cast<int>(i); BeginEdit(app); }
            if (resizeBlk_ == static_cast<int>(i) && ImGui::IsItemActive()) {
                const int target = stepAtX(mouse.x) + 1;   // the step under the mouse is the last one the chord holds (as in the sequencer)
                if (target != b.start + b.len) Resize(app, static_cast<int>(i), target);
            }
            if (resizeBlk_ == static_cast<int>(i) && !ImGui::IsMouseDown(0)) resizeBlk_ = -1;
        }
        ImGui::PopID();
    }
    if (slot.block < 0 && !readOnly) {   // the place WHAT FITS is about: the room after the last chord (always inside the loop)
        float x0, x1;
        if (spanX(slot.start, slot.start + slot.len, x0, x1)) {
            const ImVec2 a(x0, blkTop), e(x1, blkBot);
            DashedRect(dl, a, e, vis::kAccent);
            dl->PushClipRect(a, e, true);
            Text(dl, ImVec2(a.x + 6, a.y + 4), vis::kAccent, blocks.empty() ? "first chord" : "next chord ?", 14.0f);
            if (e.y - a.y > 44.0f) Text(dl, ImVec2(a.x + 6, a.y + 25), vis::kTextDim, "drop here", 11.0f);
            dl->PopClipRect();
        }
    }
    if (newSel >= 0) {
        selBlock_ = newSel == selBlock_ ? -1 : newSel;   // a second click lets go: WHAT FITS goes back to the room after the loop
        adviceSel_ = 0;
        if (selBlock_ >= 0) {
            const Blk& b = blocks[static_cast<size_t>(newSel)];
            const Step& st = jt.steps[static_cast<size_t>(b.start)];
            const LabChord lc = LabChordFromNotes(st.chordNotes.data(), st.chordSize);
            for (const LabChord& c : pal_) if (LabMask(c) == LabMask(lc) && c.root == lc.root) { Select(c.row, c.col); break; }
            int8_t nn[kMaxChordVoices]; const int cnt = std::min<int>(kMaxChordVoices, st.chordSize);
            for (int i = 0; i < cnt; ++i) nn[i] = st.chordNotes[static_cast<size_t>(i)];
            app.engine.ChordAuditionOn(nn, cnt, 0.85f, app.chordLane); auditionUntil_ = ImGui::GetTime() + 0.9;
        }
    }
    if (moveBlk_ >= 0) {   // C3: a chord dragged to another step: the orange frame shows where it lands (Option: a copy)
        const Blk& b = blocks[static_cast<size_t>(moveBlk_)];
        const int to = std::clamp(stepAtX(mouse.x) - moveGrab_, 0, std::max(0, loopSteps - b.len));
        const bool copy = ImGui::GetIO().KeyAlt;
        float x0, x1;
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        if (spanX(to, to + std::min(b.len, loopSteps - to), x0, x1)) {
            fg->AddRectFilled(ImVec2(x0, blkTop - 3), ImVec2(x1, blkBot + 3), IM_COL32(242, 163, 61, 50), 5.0f);
            fg->AddRect(ImVec2(x0, blkTop - 3), ImVec2(x1, blkBot + 3), vis::kAccent, 5.0f, 0, 2.0f);
            if (copy) fg->AddText(ImVec2(x0 + 6, blkBot - 18), vis::kAccentHi, "+ copy");
        }
        Hint("Step %d%s  -  let go to put it there  -  Option: copy  -  the chords it lands on give way", to + 1, copy ? " (copy)" : "");
        if (!ImGui::IsMouseDown(0)) {
            if (to != b.start) MoveBlock(app, moveBlk_, to, copy);
            moveBlk_ = -1;
        }
    }
    if (!readOnly && moveBlk_ < 0 && resizeBlk_ < 0 && selBlock_ >= 0 && selBlock_ < static_cast<int>(blocks.size())) {   // C3: Left / Right move the selected chord
        const ImGuiIO& io = ImGui::GetIO();
        const bool free = !io.WantTextInput && !io.KeyAlt && !interaction::IsCmd() && !ImGui::IsAnyItemActive() &&
                          !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        if (free) {
            const int by = io.KeyShift ? perBeat : 1;   // Shift: by a beat (as in the piano roll)
            int d = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) d = -by;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) d = by;
            if (d != 0) {
                const Blk& b = blocks[static_cast<size_t>(selBlock_)];
                MoveBlock(app, selBlock_, b.start + d, false);
                app.rollKeysFrame = ImGui::GetFrameCount();   // the instrument block does not take the same key
            }
            ImGui::SetKeyOwner(ImGuiKey_LeftArrow, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);
            ImGui::SetKeyOwner(ImGuiKey_RightArrow, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);
        }
    }
    if (blocks.empty() && readOnly) Text(dl, ImVec2(geom.x0 + 10, blkTop + 10), vis::kTextDim, "The scene has no chords of its own.", 13.0f);
    if (app.sequencer.IsPlaying()) {   // the playhead: the chord loop runs on its own length
        const int pos = app.sequencer.ChordLoopPos(loopSteps, app.chordLane);
        if (pos >= base && pos < pageEnd) {
            const float px = geom.X(pos - base);
            dl->AddRectFilled(ImVec2(px, rulerY + 12), ImVec2(px + cellW, rulerY + 14), IM_COL32(255, 255, 255, 220));
            dl->AddLine(ImVec2(px, kickTop), ImVec2(px, gridBot), IM_COL32(255, 255, 255, 190), 2.0f);
        }
    }
    if (ImGui::BeginPopup("##blkmenu")) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();   // Esc closes the menu (the keys wait while it is open)
        const bool okSel = selBlock_ >= 0 && selBlock_ < static_cast<int>(blocks.size());
        if (okSel) {
            const int b0 = blocks[static_cast<size_t>(selBlock_)].start;
            auto setLen = [&](int len) { BeginEdit(app); Resize(app, selBlock_, b0 + len); };
            if (ImGui::MenuItem("1/2 bar")) setLen(std::max(perBeat, perBar / 2));
            if (ImGui::MenuItem("1 bar")) setLen(perBar);
            if (ImGui::MenuItem("2 bars")) setLen(perBar * 2);
            ImGui::Separator();
            if (ImGui::MenuItem("Split in two")) Split(app, selBlock_);
            if (ImGui::MenuItem("Delete this chord")) DeleteBlock(app, selBlock_);
        }
        ImGui::EndPopup();
    }
    if (dragRow_ >= 0) {   // a chord dragged towards the loop (from the palette or a WHAT FITS card)
        const LabChord* dc = nullptr; for (const LabChord& c : pal_) if (c.row == dragRow_ && c.col == dragCol_) dc = &c;
        if (dc) {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            const LabFn fn = LabFunctionOf(*dc, key, scale);
            const ImVec2 a(mouse.x - chipW * 0.5f, mouse.y - chipH * 0.5f);
            fg->AddRectFilled(a, ImVec2(a.x + chipW, a.y + chipH), FnFill(fn), 5.0f);
            fg->AddRect(a, ImVec2(a.x + chipW, a.y + chipH), vis::kAccent, 5.0f, 0, 2.0f);
            ImGui::PushFont(nullptr, 15.0f); fg->AddText(ImVec2(a.x + 7, a.y + 4), vis::kText, dc->name.c_str()); ImGui::PopFont();
            const int s = (stepAtX(mouse.x) / perBeat) * perBeat;   // a dropped chord starts on a beat
            const bool fits = overLoop && s < loopSteps;
            const int ln = std::max(1, std::min(DefaultLen(app), loopSteps - s));
            float x0, x1;
            if (fits && spanX(s, s + ln, x0, x1)) {
                fg->AddRectFilled(ImVec2(x0, blkTop), ImVec2(x1, blkBot), IM_COL32(242, 163, 61, 50), 5.0f);
                fg->AddRect(ImVec2(x0, blkTop), ImVec2(x1, blkBot), vis::kAccent, 5.0f, 0, 2.0f);
            }
            if (!ImGui::IsMouseDown(0)) {
                if (fits) { if (!app.sequencer.IsPlaying()) Audition(app, *dc); Place(app, *dc, s, ln); Select(dragRow_, dragCol_); }
                dragRow_ = dragCol_ = -1;
            }
        } else dragRow_ = dragCol_ = -1;
    }

    // ---- 3 WHAT FITS, 4 PLAY, 5 SOUND
    float colTop = top + 4.0f;
    bool showFits = true, showPlay = true;
    if (narrow) {
        ImGui::SetCursorScreenPos(ImVec2(o.x + midX, o.y + colTop));
        static const char* const kRight[2] = {"WHAT FITS", "PLAY \xC2\xB7 SOUND"};
        Segmented("##narrowRight", &narrowRight_, kRight, 2, 0.0f);
        if (ImGui::IsItemHovered()) Hint("WHAT FITS: chords that fit the selected place of the loop. PLAY \xC2\xB7 SOUND: how the chords play (STACK, ARP, STRUM, RHYTHM) and the chord instrument.");
        colTop += ImGui::GetFrameHeight() + 8.0f;
        showFits = narrowRight_ == 0; showPlay = !showFits;
    }
    const float colW = narrow ? midW : playW;
    if (showFits) DrawWhatFits(app, dl, ImVec2(o.x + midX, o.y + colTop), midW, H - colTop - 4.0f, jt, blocks, slot);
    const float soundH = soundColumn_ ? (narrow ? 112.0f : 178.0f) : 0.0f;
    if (showPlay) {
        const float playEnd = DrawPlay(app, dl, ImVec2(o.x + playX, o.y + colTop), colW - 2.0f, H - colTop - 4.0f - soundH, jt, blocks, slot);
        if (soundColumn_) {   // 5 SOUND: the preset and six knobs of the chord instrument, under PLAY
            const ImVec2 sa(o.x + playX, std::min(playEnd + 12.0f, o.y + H - soundH));
            Text(dl, sa, vis::kTextDim, "SOUND \xC2\xB7 THE CHORD INSTRUMENT", 12.0f);
            dl->AddLine(ImVec2(sa.x + TextW("SOUND \xC2\xB7 THE CHORD INSTRUMENT", 12.0f) + 8, sa.y + 7), ImVec2(sa.x + colW - 2.0f, sa.y + 7), vis::kLine, 1.0f);
            if (soundColumn_(app, ImVec2(sa.x, sa.y + 22.0f), colW - 2.0f, soundH - 24.0f)) { soundView_ = true; app.seqCursorTrack = app.ChordTi(); }
        }
    }

    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
    ImGui::Dummy(ImVec2(W, H));
}

}  // namespace t8::desktop
