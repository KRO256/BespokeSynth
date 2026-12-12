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

   // Typed lanes: clips only live on lanes of the same kind.
   PlaylistGrid grid;
   int noteLane = grid.AddLane("melody", PlaylistClipType::Note);
   int audioLane = grid.AddLane("drums", PlaylistClipType::Audio);
   int autoLane = grid.AddLane("filter", PlaylistClipType::Automation);
   int snapLane = grid.AddLane("scenes", PlaylistClipType::Snapshot);
   Check(noteLane != audioLane && grid.GetNumLanes() == 4, "lane ids unique");
   int noteClip = grid.AddClip(PlaylistClipType::Note, noteLane, 0.6, 1.4);
   int audioClip = grid.AddClip(PlaylistClipType::Audio, audioLane, 4.0, 2.0);
   int autoClip = grid.AddClip(PlaylistClipType::Automation, autoLane, 2.0, 2.0);
   int snapClip = grid.AddClip(PlaylistClipType::Snapshot, snapLane, 8.0, 1.0);
   Check(noteClip >= 0 && audioClip >= 0 && autoClip >= 0 && snapClip >= 0, "typed lane clips");
   Check(grid.AddClip(PlaylistClipType::Audio, noteLane, 0.0, 1.0) == -1, "reject mismatched kind");
   Check(grid.AddClip(PlaylistClipType::Note, 9999, 0.0, 1.0) == -1, "reject unknown lane");
   const PlaylistClip* found = grid.FindClipById(noteClip);
   Check(found != nullptr && found->startBar == 1.0 && found->lengthBars == 1.0, "add snaps to bar grid");

   // Overlapping clips on the same lane are allowed and both report.
   int overlap = grid.AddClip(PlaylistClipType::Note, noteLane, 0.5, 2.0);
   Check(overlap >= 0, "overlap allowed");
   Check(grid.GetClipsAtBar(1.0).size() == 2, "overlaps merge at playback query");
   Check(grid.GetClipsOnLane(noteLane).size() == 2, "clips on lane");

   // Move within the same kind, resize, duplicate, remove.
   Check(grid.MoveClip(noteClip, 4.2, noteLane), "move ok");
   Check(grid.FindClipById(noteClip)->startBar == 4.0, "move snaps");
   Check(!grid.MoveClip(noteClip, 4.0, audioLane), "move rejects cross-type lane");
   Check(grid.FindClipById(noteClip)->laneId == noteLane, "rejected move keeps lane");
   Check(grid.ResizeClip(noteClip, 0.2), "resize ok");
   Check(grid.FindClipById(noteClip)->lengthBars == PlaylistGrid::kMinLengthBars, "resize clamps to minimum");
   int copy = grid.DuplicateClip(noteClip, 8.0);
   Check(copy != noteClip && grid.FindClipById(copy)->laneId == noteLane, "duplicate keeps lane");
   Check(grid.RemoveClip(noteClip), "remove ok");
   Check(!grid.RemoveClip(9999), "remove missing fails");

   // Lane removal cascades to its clips.
   Check(grid.RemoveLane(audioLane), "remove lane ok");
   Check(grid.GetClipsOnLane(audioLane).empty(), "lane removal takes its clips");
   Check(!grid.RemoveLane(audioLane), "remove lane twice fails");

   // Lane mute.
   grid.SetLaneMuted(autoLane, true);
   Check(grid.FindLaneById(autoLane)->muted, "lane mute toggles");
   grid.SetLaneMuted(9999, true); //unknown lane is ignored
   Check(grid.FindLaneById(autoLane)->muted, "mute persists");

   // Play position helpers.
   PlaylistClip probe;
   probe.startBar = 2.0;
   probe.lengthBars = 4.0;
   Check(probe.ContainsBar(2.0) && probe.ContainsBar(5.9) && !probe.ContainsBar(6.0), "contains bar range");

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

   // Loop wrapping.
   PlaylistGrid loopGrid;
   loopGrid.SetLoop(true, 4, 8);
   Check(loopGrid.WrapBarForLoop(9.5) == 5.5, "loop wrap");
   Check(loopGrid.WrapBarForLoop(2.0) == 6.0, "positions below the loop wrap into it");
   loopGrid.SetLoop(false, 4, 8);
   Check(loopGrid.WrapBarForLoop(9.5) == 9.5, "loop disabled passthrough");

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

   // Save/restore round trip with typed lanes and embedded content.
   PlaylistGrid saved;
   saved.SetNumBars(64);
   saved.SetLoop(true, 8, 16);
   int leadLane = saved.AddLane("lead", PlaylistClipType::Note);
   int filterLane = saved.AddLane("filter", PlaylistClipType::Automation);
   int sceneLane = saved.AddLane("scenes", PlaylistClipType::Snapshot);
   int drumLane = saved.AddLane("drums", PlaylistClipType::Audio);
   int nc = saved.AddClip(PlaylistClipType::Note, leadLane, 8.0, 4.0);
   PlaylistClip* editable = saved.FindClipById(nc);
   Check(editable != nullptr, "editable clip");
   editable->notes.push_back(PlaylistNoteEvent{ 60, 0.0, 1.0, 100 });
   editable->notes.push_back(PlaylistNoteEvent{ 64, 2.0, 1.0, 90 });
   int ac = saved.AddClip(PlaylistClipType::Automation, filterLane, 12.0, 4.0);
   saved.FindClipById(ac)->automation.push_back(PlaylistAutomationPoint{ 0.0, 0.25f });
   saved.FindClipById(ac)->automation.push_back(PlaylistAutomationPoint{ 4.0, 0.75f });
   saved.FindClipById(ac)->reference = "macroslider";
   int sc = saved.AddClip(PlaylistClipType::Snapshot, sceneLane, 16.0, 1.0);
   saved.FindClipById(sc)->snapshotIndex = 3;
   int auc = saved.AddClip(PlaylistClipType::Audio, drumLane, 20.0, 2.0);
   saved.FindClipById(auc)->samplePath = "samples/kick.wav";
   saved.SetLaneMuted(filterLane, true);

   std::string blob = saved.ToText();
   PlaylistGrid loaded;
   Check(loaded.FromText(blob), "parse blob");
   Check(loaded.GetLanes()[0].kind == PlaylistClipType::Note, "lane kind restored");
   Check(loaded.GetClipsAtBar(9.0).size() == 1, "clips at bar");
   Check(loaded.NumBars() == 64 && loaded.LoopEnabled() && loaded.LoopStart() == 8 && loaded.LoopEnd() == 16, "loop restored");
   Check(loaded.GetNumLanes() == 4 && loaded.GetNumClips() == 4, "counts restored");
   Check(loaded.FindLaneById(filterLane)->muted, "lane mute restored");
   const PlaylistClip* loadedNote = loaded.FindClipById(nc);
   Check(loadedNote != nullptr && loadedNote->notes.size() == 2 && loadedNote->notes[1].pitch == 64, "notes restored");
   Check(loadedNote->laneId == leadLane, "clip lane restored");
   const PlaylistClip* loadedAuto = loaded.FindClipById(ac);
   Check(loadedAuto != nullptr && loadedAuto->automation.size() == 2 && loadedAuto->reference == "macroslider", "automation restored");
   Check(loaded.FindClipById(sc)->snapshotIndex == 3, "snapshot index restored");
   Check(loaded.FindClipById(auc)->samplePath == "samples/kick.wav", "sample path restored");

   // Migration from the typeless lanes format infers kinds from content.
   std::string oldBlob = "playlist-lanes-v1\n0 0 8 32 2 1 1 2\nL 0 0 mixed\nC 0 0 0 1 2 -1\nR \nS \nN 1\n60 0 1 100\nA 0\nC 1 2 0 4 2 -1\nR \nS samples/kick.wav\nN 0\nA 0\n";
   PlaylistGrid migrated;
   Check(migrated.FromText(oldBlob), "migrate typeless blob");
   Check(migrated.GetLanes()[0].kind == PlaylistClipType::Note, "migration infers kind from first clip");
   Check(migrated.FindClipById(1)->samplePath == "samples/kick.wav", "migration keeps paths");

   // Migration from the pre-rebuild typed-track format keeps track kinds.
   std::string ancientBlob = "playlist-grid-v1\n0 0 8 32 2 2 2\nT 0 0 0 note\nT 1 2 0 audio\nC 0 0 0 1 2 -1\nR \nS \nN 1\n60 0 1 100\nA 0\nC 1 2 1 4 2 -1\nR \nS samples/kick.wav\nN 0\nA 0\n";
   PlaylistGrid ancient;
   Check(ancient.FromText(ancientBlob), "migrate ancient blob");
   Check(ancient.GetNumLanes() == 2 && ancient.GetNumClips() == 2, "ancient migration counts");
   Check(ancient.GetLanes()[0].kind == PlaylistClipType::Note && ancient.GetLanes()[1].kind == PlaylistClipType::Audio, "ancient migration keeps track kinds");

   // Corrupt input must not crash and must report failure.
   PlaylistGrid broken;
   Check(!broken.FromText("not-a-playlist"), "reject garbage");
   Check(!broken.FromText("playlist-grid-v1\n1 2"), "reject truncated");

   std::cout << "playlist logic tests passed (" << sChecks << " checks)" << std::endl;
   return 0;
}
