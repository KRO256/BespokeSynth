// Playlist logic unit tests (no external dependencies).
// Build: c++ -std=c++17 -I../Source tests/playlist_logic_test.cpp -o /tmp/playlist_logic_test
// Run: /tmp/playlist_logic_test

#include "PlaylistClips.h"

#include <cassert>
#include <iostream>

namespace
{
int sChecks = 0;
void Check(bool condition, const char* label)
{
   ++sChecks;
   if (!condition)
   {
      std::cerr << "FAIL: " << label << std::endl;
      std::exit(1);
   }
}
}

int main()
{
   // Grid snapping.
   Check(PlaylistGrid::SnapBar(0.4, 1.0) == 0.0, "snap down");
   Check(PlaylistGrid::SnapBar(0.6, 1.0) == 1.0, "snap up");
   Check(PlaylistGrid::SnapBar(-2.0, 1.0) == 0.0, "snap clamp negative");

   // Add / move / resize / duplicate / remove.
   PlaylistGrid grid;
   int track = grid.AddTrack(PlaylistClipType::Note, "melody");
   Check(track == 0, "track index");
   int clip = grid.AddClip(PlaylistClipType::Note, track, 0.6, 1.4);
   Check(clip == 0, "clip id");
   const PlaylistClip* found = grid.FindClipById(clip);
   Check(found != nullptr && found->startBar == 1.0 && found->lengthBars == 1.0, "add snaps to bar grid");
   Check(grid.MoveClip(clip, 4.2), "move ok");
   Check(grid.FindClipById(clip)->startBar == 4.0, "move snaps");
   Check(grid.ResizeClip(clip, 0.2), "resize ok");
   Check(grid.FindClipById(clip)->lengthBars == PlaylistGrid::kMinLengthBars, "resize clamps to minimum");
   int copy = grid.DuplicateClip(clip, 8.0);
   Check(copy != clip && grid.GetNumClips() == 2, "duplicate");
   Check(grid.FindClipById(copy)->trackIndex == track, "duplicate keeps track");
   Check(grid.RemoveClip(clip), "remove ok");
   Check(!grid.RemoveClip(9999), "remove missing fails");
   Check(grid.GetNumClips() == 1, "clip count");

   // Play position helpers.
   PlaylistClip probe;
   probe.startBar = 2.0;
   probe.lengthBars = 4.0;
   Check(probe.ContainsBar(2.0) && probe.ContainsBar(5.9) && !probe.ContainsBar(6.0), "contains bar range");
   Check(grid.GetClipsAtBar(8.0).size() == 1, "clips at bar");
   Check(grid.GetClipsAtBar(2.0).empty(), "no clips at empty bar");

   // Track mute.
   {
      PlaylistGrid muteGrid;
      int noteTrack = muteGrid.AddTrack(PlaylistClipType::Note, "lead");
      int otherTrack = muteGrid.AddTrack(PlaylistClipType::Audio, "drums");
      muteGrid.SetTrackMuted(noteTrack, true);
      Check(muteGrid.GetTracks()[0].muted && !muteGrid.GetTracks()[1].muted, "track mute toggles");
      muteGrid.SetTrackMuted(otherTrack, true);
      muteGrid.SetTrackMuted(999, false); //unknown track is ignored
      Check(muteGrid.GetTracks()[0].muted && muteGrid.GetTracks()[1].muted, "mute persists");
   }

   // Loop-aware trigger detection.
   Check(PlaylistGrid::BeatsToBars(4.0, 4.0) == 1.0, "beats to bars");
   Check(PlaylistGrid::BeatsToBars(2.0, 0.0) == 0.0, "beats to bars guards zero");
   Check(PlaylistGrid::IsBarTriggered(5.0, 4.0, 6.0, false, 0, 0), "trigger inside window");
   Check(!PlaylistGrid::IsBarTriggered(4.0, 4.0, 6.0, false, 0, 0), "window start is exclusive");
   Check(PlaylistGrid::IsBarTriggered(6.0, 4.0, 6.0, false, 0, 0), "window end is inclusive");
   Check(!PlaylistGrid::IsBarTriggered(7.0, 4.0, 6.0, false, 0, 0), "trigger outside window");
   Check(!PlaylistGrid::IsBarTriggered(5.0, 6.0, 6.0, false, 0, 0), "empty window never triggers");
   Check(PlaylistGrid::IsBarTriggered(5.5, 9.4, 9.6, true, 4, 8), "loop wrap triggers");
   Check(!PlaylistGrid::IsBarTriggered(6.5, 9.4, 9.6, true, 4, 8), "loop wrap misses");
   Check(PlaylistGrid::IsBarTriggered(4.05, 7.9, 8.1, true, 4, 8), "window across loop boundary triggers head");
   Check(PlaylistGrid::IsBarTriggered(7.95, 7.9, 8.1, true, 4, 8), "window across loop boundary triggers tail");
   Check(PlaylistGrid::IsBarTriggered(5.0, 4.0, 12.0, true, 4, 8), "full loop coverage triggers");
   Check(PlaylistGrid::IsBarTriggered(5.0, 4.0, 5.5, true, 8, 8), "degenerate loop falls back to raw");
   Check(!PlaylistGrid::IsBarTriggered(9.0, 4.0, 5.5, true, 8, 8), "degenerate loop raw miss");

   // Automation curve evaluation.
   {
      PlaylistClip clip;
      float value = -1;
      Check(!PlaylistGrid::EvaluateAutomation(clip, 0.0, value), "empty automation has no value");
      clip.automation.push_back(PlaylistAutomationPoint{ 0.0, 0.0f });
      clip.automation.push_back(PlaylistAutomationPoint{ 4.0, 1.0f });
      Check(PlaylistGrid::EvaluateAutomation(clip, 0.0, value) && value == 0.0f, "automation start");
      Check(PlaylistGrid::EvaluateAutomation(clip, 2.0, value) && std::fabs(value - 0.5f) < 1e-5, "automation midpoint");
      Check(PlaylistGrid::EvaluateAutomation(clip, 8.0, value) && value == 1.0f, "automation clamps at end");
      Check(PlaylistGrid::EvaluateAutomation(clip, -2.0, value) && value == 0.0f, "automation clamps at start");
      PlaylistClip unsorted;
      unsorted.automation.push_back(PlaylistAutomationPoint{ 4.0, 1.0f });
      unsorted.automation.push_back(PlaylistAutomationPoint{ 0.0, 0.0f });
      PlaylistGrid::SortAutomation(unsorted);
      Check(PlaylistGrid::EvaluateAutomation(unsorted, 2.0, value) && std::fabs(value - 0.5f) < 1e-5, "sorted automation interpolates");
   }

   // Loop wrapping.
   grid.SetLoop(true, 4, 8);
   Check(grid.WrapBarForLoop(9.5) == 5.5, "loop wrap");
   Check(grid.WrapBarForLoop(2.0) == 6.0, "positions below the loop wrap into it");
   grid.SetLoop(false, 4, 8);
   Check(grid.WrapBarForLoop(9.5) == 9.5, "loop disabled passthrough");

   // Save/restore round trip, including embedded note + automation data.
   PlaylistGrid saved;
   saved.SetNumBars(64);
   saved.SetLoop(true, 8, 16);
   int noteTrack = saved.AddTrack(PlaylistClipType::Note, "lead");
   int autoTrack = saved.AddTrack(PlaylistClipType::Automation, "filter");
   int noteClip = saved.AddClip(PlaylistClipType::Note, noteTrack, 8.0, 4.0);
   PlaylistClip* editable = saved.FindClipById(noteClip);
   Check(editable != nullptr, "editable clip");
   editable->notes.push_back(PlaylistNoteEvent{ 60, 0.0, 1.0, 100 });
   editable->notes.push_back(PlaylistNoteEvent{ 64, 2.0, 1.0, 90 });
   int autoClip = saved.AddClip(PlaylistClipType::Automation, autoTrack, 12.0, 4.0);
   saved.FindClipById(autoClip)->automation.push_back(PlaylistAutomationPoint{ 0.0, 0.25f });
   saved.FindClipById(autoClip)->automation.push_back(PlaylistAutomationPoint{ 4.0, 0.75f });
   saved.FindClipById(autoClip)->reference = "macroslider";
   int snapClip = saved.AddClip(PlaylistClipType::Snapshot, 0, 16.0, 1.0);
   saved.FindClipById(snapClip)->snapshotIndex = 3;
   int audioClip = saved.AddClip(PlaylistClipType::Audio, 0, 20.0, 2.0);
   saved.FindClipById(audioClip)->samplePath = "samples/kick.wav";

   std::string blob = saved.ToText();
   PlaylistGrid loaded;
   Check(loaded.FromText(blob), "parse blob");
   Check(loaded.NumBars() == 64 && loaded.LoopEnabled() && loaded.LoopStart() == 8 && loaded.LoopEnd() == 16, "loop restored");
   Check(loaded.GetNumTracks() == 2 && loaded.GetNumClips() == 4, "counts restored");
   const PlaylistClip* loadedNote = loaded.FindClipById(noteClip);
   Check(loadedNote != nullptr && loadedNote->notes.size() == 2 && loadedNote->notes[1].pitch == 64, "notes restored");
   const PlaylistClip* loadedAuto = loaded.FindClipById(autoClip);
   Check(loadedAuto != nullptr && loadedAuto->automation.size() == 2 && loadedAuto->reference == "macroslider", "automation restored");
   Check(loaded.FindClipById(snapClip)->snapshotIndex == 3, "snapshot index restored");
   Check(loaded.FindClipById(audioClip)->samplePath == "samples/kick.wav", "sample path restored");

   // Corrupt input must not crash and must report failure.
   PlaylistGrid broken;
   Check(!broken.FromText("not-a-playlist"), "reject garbage");
   Check(!broken.FromText("playlist-grid-v1\n1 2"), "reject truncated");

   std::cout << "playlist logic tests passed (" << sChecks << " checks)" << std::endl;
   return 0;
}
