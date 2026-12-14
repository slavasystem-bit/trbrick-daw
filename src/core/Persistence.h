#pragma once
// Save/load a Project as a small human-readable text format (easy to diff,
// back up, or hand-edit on the SD card). See Persistence.cpp for the
// format description.
#include "Project.h"
#include <string>
#include <vector>

namespace t8 {

// File format version written as "format=N" under [project]. 1 = files from
// before the key existed; 2 adds the trailing [end] completeness marker.
constexpr int kProjectFormatVersion = 26;   // 26: ROTATE of the PLAY layer (a 9th field in chordPlay= / chord2Play=; an older program would play the figure unturned, so it keeps the file and saves a copy); 25: ARP / RHYTHM of the PLAY layer: PEDAL order (4), rates 1/16T (5) and 1/8T (6), STEPS (two more fields in chordPlay= / chord2Play=; an older program would play every hit, clamp the new rates to 1/2 and PEDAL to RND, so it keeps the file and saves a copy); 24: CHORD 2, the 12th track (track11, [patternN.chord2patch], chords2Key / chords2Scale / chord2Play, [chord2sceneN], chordBankOn2 / chordSceneEdit2, a 4th field in the chain's stepN=; the kit part of ownSound moved from bit 11 to bit 12; an older program would drop the second chord track, so it keeps the file and saves a copy); 23: the own grid of a track (grid= in a track; an older program would drop it and play the track's steps on the scene's grid, so it keeps the file and saves a copy); 22: step conditions (cond, condA, condB after the 6th chord tone in stepN= / eorigN=; an older program would drop them and play those steps on every loop, so it keeps the file and saves a copy); 21: the sample KEY of the drum tracks (drumKey=) and of the SAMPLE engines of the synths and the chord (ky in sample=; an older program would drop them and play the samples at their own pitch, so it keeps the file and saves a copy); 20: launchTempo=2, RAMP (an older program would read KEEP, so it keeps the file and saves a copy); 19: the tempo a LIVE scene takes when it is launched (launchTempo=, KEEP; an older program would drop it and jump to the scene's own tempo, so it keeps the file and saves a copy); 18: the sampler KEY (ky in field 13 of sampler=; an older program would drop it and play the sample at its own pitch, so it keeps the file and saves a copy); 17: the sampler ENV + LFO (ed/es/er/lt/lr/ld/ls in field 13 of sampler=, ATTACK up to 2 s; an older program would drop them, so it keeps the file and saves a copy); 16: the LIVE fill samples (liveFillN=; an older program would drop the list, so it keeps the file and saves a copy); 15: the sampler FILTER (field 13 of sampler=, "fc:..,fr:.."; an older program would drop it and play the sample unfiltered, so it keeps the file and saves a copy; 14 is taken by the LIVE mute groups); 14: the performer's own LIVE mute buttons (liveGroupN=; an older program would drop them, so it keeps the file and saves a copy); 13: sidechain pumps (pump*N= in [fx]; an older program would drop them and play its one Kick -> Bass sidechain off, so it keeps the file and saves a copy); 12: C2, the PLAY layer of the chord track (chordPlay=); 11: C4b (e), a kit may live in the project's own folder (kitFolder / trackKit = "samples/kits/<kit>"; an older program would look for it beside itself and lose the drums, so it keeps the file and saves a copy); 10: C4b, a fill may last half a beat (fill beats 0; an older program would read 1 beat, so it keeps the file and saves a copy); 9: C4b, the SAMPLE fill (fillSample=, fsmN=); 8: v44.59, keys added in v44.51-v44.58 (sceneLink, euclid, sedit, sample, keytrack ...); every new key bumps it (selftest checks); 3: v44.5.4, the sound (patches, kick, kit) is saved per scene; 4: v44.21, dynamics lanes with free points (dyn / lv2); 5: v44.22, every brick has its own scene slot (pattern16..79); 7: v44.50, the sampler is the 11th track (sampler= per scene; the kit part of ownSound moved from bit 10 to bit 11); 6: v44.24, a brick can have its own sound for some instruments (ownSound), the sound of the track holds whole channels

// Crash-safe: writes <path>.tmp, fsyncs, renames over <path>, keeps the old
// file as <path>.bak.
// keepHistory = false writes a plain copy (the recovery file of the open project): no dated backup, no .bak.
bool SaveProject(const Project& project, const std::string& path, bool keepHistory = true);
// The text SaveProject would write (used to tell whether the open project differs from the saved one).
std::string ProjectToString(const Project& project);
// Never throws. A malformed / cut-short file falls back to <path>.bak (see
// LastLoadNote() for a human-readable "RECOVERED ..." message). On success a
// dated copy is also written to backups/ (BackupProjectFile).
bool LoadProject(Project& project, const std::string& path);
const std::string& LastLoadNote();
// After LoadProject: the format number of a file written by a NEWER version (0 = not newer). Such a file may hold data this
// version does not know; saving over it would drop that data, so the app saves a copy instead (DATA-1).
int LastLoadNewerFormat();
// After LoadProject: how many damaged values (out of range, NaN) the load had to put back into range (DATA-3).
int LastLoadFixedValues();
// Writes `bytes` to <dest>.tmp, flushes to the disk, renames over `dest` (never half a file).
bool WriteFileAtomic(const std::string& dest, const std::string& bytes);
// Plain-text dump of one instrument's sound (synth patch / drum voice + kick synth, track mixer / EQ / sends / steps, the
// effects) -- the COPY PARAMS button puts it on the clipboard so it can be pasted into a question.
std::string DescribeInstrument(const Project& project, const Pattern& pattern, int trackIndex);
// The text of one part of a scene's sound (see SoundParts.h): two scenes sound the same in that part when the texts are equal.
std::string SoundPartText(const Pattern& pattern, int part);
bool BackupProjectFile(const std::string& path, int keep = 10);
// All backups/*.t8proj next to `path`, newest first.
std::vector<std::string> ListProjectBackups(const std::string& path);
// The folder of the dated copies of `projectPath` (shared by the projects of one service folder; legacy: backups/ beside it).
std::string ProjectBackupDir(const std::string& projectPath);
// "2026-11-25  14:03:12" for a backup file name (what the Versions list shows).
std::string BackupLabel(const std::string& backupPath);

} // namespace t8
