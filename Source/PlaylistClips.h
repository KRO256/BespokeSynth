/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2021 Ryan Challinor (contact: awwbees@gmail.com)

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/
//
//  PlaylistClips.h
//  Bespoke
//
//  UI-independent playlist data model (no JUCE/Bespoke dependencies).
//  FL-studio-style: lanes are untyped, clips of any kind can be freely
//  placed on any lane, and overlapping clips are allowed (they merge).
//  The audio thread only reads this data; all mutation happens on the
//  UI thread, so no locks are taken here.
//

#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

enum class PlaylistClipType
{
   Note = 0,
   Automation = 2,
   Audio = 3
};

inline int PlaylistClipTypeToInt(PlaylistClipType type)
{
   return static_cast<int>(type);
}

inline PlaylistClipType PlaylistClipTypeFromInt(int value)
{
   switch (value)
   {
      case 2:
         return PlaylistClipType::Audio;
      case 3:
         return PlaylistClipType::Automation;
      case 0:
      default:
         return PlaylistClipType::Note;
   }
}

struct PlaylistNoteEvent
{
   int pitch{ 60 }; //0-127
   double startBeats{ 0 }; //offset within the clip, in beats
   double lengthBeats{ 1 };
   int velocity{ 100 }; //0-127
};

struct PlaylistAutomationPoint
{
   double timeBeats{ 0 }; //offset within the clip, in beats
   float value{ 0 }; //normalized 0..1
};

struct PlaylistClip
{
   int id{ -1 };
   PlaylistClipType type{ PlaylistClipType::Note };
   int laneId{ 0 };
   double startBar{ 0 }; //in bars (measures), fractional allowed pre-snap
   double lengthBars{ 1 }; //in bars, always >= kMinLengthBars after edits
   std::string reference; //source module path for reference-type clips, empty means embedded
   int snapshotIndex{ -1 }; //legacy field, kept for save-format compatibility
   std::string samplePath; //audio clips only, stored like SamplePlayer (relative when possible)
   std::vector<PlaylistNoteEvent> notes; //embedded note clips
   std::vector<PlaylistAutomationPoint> automation; //embedded automation clips

   double EndBar() const { return startBar + lengthBars; }
   bool ContainsBar(double bar) const { return bar >= startBar && bar < EndBar(); }
};

struct PlaylistLane
{
   int id{ 0 };
   std::string name;
   PlaylistClipType kind{ PlaylistClipType::Note };
   bool muted{ false };
};

class PlaylistGrid
{
public:
   static constexpr double kMinLengthBars = 1.0;
   static constexpr double kMaxBars = 4096.0;

   static double BeatsToBars(double beats, double beatsPerBar)
   {
      if (beatsPerBar <= 0)
         return 0;
      return beats / beatsPerBar;
   }

   static double SnapBar(double bar, double gridBars)
   {
      if (gridBars <= 0)
         return std::max(0.0, bar);
      return std::max(0.0, std::floor(bar / gridBars + 0.5) * gridBars);
   }

   static double WrapIntoLoop(double bar, int loopStart, double length)
   {
      double rel = std::fmod(bar - (double)loopStart, length);
      if (rel < 0)
         rel += length;
      return (double)loopStart + rel;
   }

   // Wraps a transport bar position into the loop range. No-op when the
   // loop is disabled or degenerate. Pure function for testability.
   double WrapBarForLoop(double bar) const
   {
      if (!mLoopEnabled || mLoopEnd <= mLoopStart)
         return bar;
      double length = (double)(mLoopEnd - mLoopStart);
      return WrapIntoLoop(bar, mLoopStart, length);
   }

   // Loop-aware trigger test: does an event at eventBar fall inside the
   // half-open scheduling window (windowStart, windowEnd]? Pure function.
   static bool IsBarTriggered(double eventBar, double windowStart, double windowEnd, bool loopEnabled, int loopStart, int loopEnd)
   {
      if (!(windowEnd > windowStart))
         return false;
      if (!loopEnabled || loopEnd <= loopStart)
         return eventBar > windowStart && eventBar <= windowEnd;
      double length = (double)(loopEnd - loopStart);
      if (windowEnd - windowStart >= length)
         return true; //window covers the whole loop, so every loop-relative position triggers
      double event = WrapIntoLoop(eventBar, loopStart, length);
      double start = WrapIntoLoop(windowStart, loopStart, length);
      double end = WrapIntoLoop(windowEnd, loopStart, length);
      if (end >= start)
         return event > start && event <= end;
      // Window spans the loop boundary; it covers (start, loopEnd) and [loopStart, end].
      return event > start || event <= end;
   }

   static bool AutomationPointEarlier(const PlaylistAutomationPoint& a, const PlaylistAutomationPoint& b)
   {
      return a.timeBeats < b.timeBeats;
   }

   static void SortAutomation(PlaylistClip& clip)
   {
      std::sort(clip.automation.begin(), clip.automation.end(), AutomationPointEarlier);
   }

   // Linear interpolation of an embedded automation curve at a beat offset.
   // Returns false when the clip holds no points. Assumes points are sorted.
   static bool EvaluateAutomation(const PlaylistClip& clip, double beat, float& valueOut)
   {
      if (clip.automation.empty())
         return false;
      if (beat <= clip.automation.front().timeBeats)
      {
         valueOut = clip.automation.front().value;
         return true;
      }
      for (size_t i = 1; i < clip.automation.size(); ++i)
      {
         if (beat <= clip.automation[i].timeBeats)
         {
            double span = clip.automation[i].timeBeats - clip.automation[i - 1].timeBeats;
            double t = (span > 0) ? (beat - clip.automation[i - 1].timeBeats) / span : 0;
            valueOut = (float)(clip.automation[i - 1].value + t * (clip.automation[i].value - clip.automation[i - 1].value));
            return true;
         }
      }
      valueOut = clip.automation.back().value;
      return true;
   }

   int GetNumLanes() const { return (int)mLanes.size(); }
   int GetNumClips() const { return (int)mClips.size(); }
   const std::vector<PlaylistLane>& GetLanes() const { return mLanes; }
   const std::vector<PlaylistClip>& GetClips() const { return mClips; }

   bool LoopEnabled() const { return mLoopEnabled; }
   int LoopStart() const { return mLoopStart; }
   int LoopEnd() const { return mLoopEnd; }
   int NumBars() const { return mNumBars; }

   void SetLoop(bool enabled, int startBar, int endBar)
   {
      mLoopEnabled = enabled;
      mLoopStart = std::max(0, startBar);
      mLoopEnd = std::max(mLoopStart + 1, endBar);
   }

   void SetNumBars(int numBars) { mNumBars = std::max(4, std::min(numBars, (int)kMaxBars)); }

   int AddLane(const std::string& name, PlaylistClipType kind = PlaylistClipType::Note)
   {
      PlaylistLane lane;
      lane.id = mNextLaneId++;
      lane.name = name;
      lane.kind = kind;
      mLanes.push_back(lane);
      return lane.id;
   }

   // Removing a lane also removes its clips, like FL Studio does.
   bool RemoveLane(int laneId)
   {
      auto it = FindLane(laneId);
      if (it == mLanes.end())
         return false;
      mLanes.erase(it);
      for (size_t i = 0; i < mClips.size();)
      {
         if (mClips[i].laneId == laneId)
            mClips.erase(mClips.begin() + i);
         else
            ++i;
      }
      return true;
   }

   void SetLaneMuted(int laneId, bool muted)
   {
      auto it = FindLane(laneId);
      if (it != mLanes.end())
         it->muted = muted;
   }

   const PlaylistLane* FindLaneById(int laneId) const
   {
      auto it = FindLaneConst(laneId);
      return it == mLanes.end() ? nullptr : &(*it);
   }

   PlaylistLane* FindLaneById(int laneId)
   {
      auto it = FindLane(laneId);
      return it == mLanes.end() ? nullptr : &(*it);
   }

   int LaneOrder(int laneId) const
   {
      for (size_t i = 0; i < mLanes.size(); ++i)
      {
         if (mLanes[i].id == laneId)
            return (int)i;
      }
      return -1;
   }

   // Clips can only live on a lane of the same kind. Overlapping clips
   // on the same lane are allowed; they merge at playback.
   int AddClip(PlaylistClipType type, int laneId, double startBar, double lengthBars, double gridBars = 1.0)
   {
      auto laneIt = FindLaneConst(laneId);
      if (laneIt == mLanes.end() || laneIt->kind != type || lengthBars <= 0)
         return -1;
      PlaylistClip clip;
      clip.id = mNextClipId++;
      clip.type = type;
      clip.laneId = laneId;
      clip.startBar = SnapBar(startBar, gridBars);
      clip.lengthBars = std::max(kMinLengthBars, SnapBar(lengthBars, gridBars));
      if (clip.lengthBars < kMinLengthBars)
         clip.lengthBars = kMinLengthBars;
      mClips.push_back(clip);
      return clip.id;
   }

   bool RemoveClip(int clipId)
   {
      auto it = FindClip(clipId);
      if (it == mClips.end())
         return false;
      mClips.erase(it);
      return true;
   }

   bool MoveClip(int clipId, double newStartBar, int newLaneId = -1, double gridBars = 1.0)
   {
      auto it = FindClip(clipId);
      if (it == mClips.end())
         return false;
      if (newLaneId >= 0)
      {
         auto laneIt = FindLaneConst(newLaneId);
         if (laneIt == mLanes.end() || laneIt->kind != it->type)
            return false;
      }
      it->startBar = SnapBar(newStartBar, gridBars);
      if (newLaneId >= 0)
         it->laneId = newLaneId;
      return true;
   }

   bool ResizeClip(int clipId, double newLengthBars, double gridBars = 1.0)
   {
      auto it = FindClip(clipId);
      if (it == mClips.end())
         return false;
      it->lengthBars = std::max(kMinLengthBars, SnapBar(newLengthBars, gridBars));
      return true;
   }

   int DuplicateClip(int clipId, double destStartBar, double gridBars = 1.0)
   {
      auto it = FindClip(clipId);
      if (it == mClips.end())
         return -1;
      PlaylistClip copy = *it;
      copy.id = mNextClipId++;
      copy.startBar = SnapBar(destStartBar, gridBars);
      mClips.push_back(copy);
      return copy.id;
   }

   PlaylistClip* FindClipById(int clipId)
   {
      auto it = FindClip(clipId);
      return it == mClips.end() ? nullptr : &(*it);
   }

   const PlaylistClip* FindClipById(int clipId) const
   {
      auto it = FindClipConst(clipId);
      return it == mClips.end() ? nullptr : &(*it);
   }

   std::vector<const PlaylistClip*> GetClipsAtBar(double bar) const
   {
      std::vector<const PlaylistClip*> result;
      for (const auto& clip : mClips)
      {
         if (clip.ContainsBar(bar))
            result.push_back(&clip);
      }
      return result;
   }

   std::vector<const PlaylistClip*> GetClipsOnLane(int laneId) const
   {
      std::vector<const PlaylistClip*> result;
      for (const auto& clip : mClips)
      {
         if (clip.laneId == laneId)
            result.push_back(&clip);
      }
      return result;
   }

   void ClearClips() { mClips.clear(); }

   void Clear()
   {
      mLanes.clear();
      mClips.clear();
   }

   // Text serialization shared by unit tests and .bsk save/restore.
   // The module stores this blob as a single string in the FileStream.
   std::string ToText() const
   {
      std::ostringstream out;
      out << "playlist-lanes-v2\n";
      out << (mLoopEnabled ? 1 : 0) << ' ' << mLoopStart << ' ' << mLoopEnd << ' ' << mNumBars << ' ' << mNextClipId << ' ' << mNextLaneId << ' ' << mLanes.size() << ' ' << mClips.size() << '\n';
      for (const auto& lane : mLanes)
      {
         out << "L " << lane.id << ' ' << (lane.muted ? 1 : 0) << ' ' << PlaylistClipTypeToInt(lane.kind) << ' ' << lane.name << '\n';
      }
      for (const auto& clip : mClips)
      {
         out << "C " << clip.id << ' ' << PlaylistClipTypeToInt(clip.type) << ' ' << clip.laneId << ' ' << clip.startBar << ' ' << clip.lengthBars << ' ' << clip.snapshotIndex << '\n';
         out << "R " << clip.reference << '\n';
         out << "S " << clip.samplePath << '\n';
         out << "N " << clip.notes.size() << '\n';
         for (const auto& note : clip.notes)
            out << note.pitch << ' ' << note.startBeats << ' ' << note.lengthBeats << ' ' << note.velocity << '\n';
         out << "A " << clip.automation.size() << '\n';
         for (const auto& point : clip.automation)
            out << point.timeBeats << ' ' << point.value << '\n';
      }
      return out.str();
   }

   bool FromText(const std::string& text)
   {
      std::istringstream in(text);
      std::string header;
      if (!std::getline(in, header))
         return false;
      if (header == "playlist-grid-v1")
         return MigrateFromTracks(in);
      if (header != "playlist-lanes-v2" && header != "playlist-lanes-v1")
         return false;
      bool hasKinds = (header == "playlist-lanes-v2");
      size_t laneCount = 0, clipCount = 0;
      int loopFlag = 0;
      if (!(in >> loopFlag >> mLoopStart >> mLoopEnd >> mNumBars >> mNextClipId >> mNextLaneId >> laneCount >> clipCount))
         return false;
      mLoopEnabled = (loopFlag != 0);
      std::string line;
      std::getline(in, line); //consume end of line
      mLanes.clear();
      mClips.clear();
      for (size_t i = 0; i < laneCount; ++i)
      {
         if (!std::getline(in, line))
            return false;
         std::istringstream row(line);
         char tag = 0;
         int id = 0, muted = 0, kind = 0;
         std::string name;
         if (hasKinds)
         {
            if (!(row >> tag >> id >> muted >> kind) || tag != 'L')
               return false;
         }
         else
         {
            if (!(row >> tag >> id >> muted) || tag != 'L')
               return false;
         }
         std::getline(row, name);
         if (!name.empty() && name[0] == ' ')
            name.erase(0, 1);
         PlaylistLane lane;
         lane.id = id;
         lane.muted = (muted != 0);
         lane.kind = hasKinds ? PlaylistClipTypeFromInt(kind) : PlaylistClipType::Note;
         lane.name = name;
         if (lane.id >= mNextLaneId)
            mNextLaneId = lane.id + 1;
         mLanes.push_back(lane);
      }
      if (!ReadClips(in, clipCount))
         return false;
      if (!hasKinds)
         ConformLaneTypes();
      return true;
   }

   // Assigns each lane the kind of its first clip (grandfathering any
   // mixed content, which keeps playing). Used when loading blobs that
   // predate lane kinds.
   void ConformLaneTypes()
   {
      for (auto& lane : mLanes)
      {
         for (const auto& clip : mClips)
         {
            if (clip.laneId == lane.id)
            {
               lane.kind = clip.type;
               break;
            }
         }
      }
   }

private:
   bool ReadClips(std::istringstream& in, size_t clipCount)
   {
      std::string line;
      for (size_t i = 0; i < clipCount; ++i)
      {
         PlaylistClip clip;
         char tag = 0;
         int typeInt = 0;
         size_t noteCount = 0, autoCount = 0;
         if (!(in >> tag >> clip.id >> typeInt >> clip.laneId >> clip.startBar >> clip.lengthBars >> clip.snapshotIndex) || tag != 'C')
            return false;
         clip.type = PlaylistClipTypeFromInt(typeInt);
         std::getline(in, line); //consume end of line
         if (!std::getline(in, line) || line.size() < 2 || line[0] != 'R')
            return false;
         clip.reference = line.size() > 2 ? line.substr(2) : std::string();
         if (!std::getline(in, line) || line.size() < 1 || line[0] != 'S')
            return false;
         clip.samplePath = line.size() > 2 ? line.substr(2) : std::string();
         if (!(in >> tag >> noteCount) || tag != 'N')
            return false;
         clip.notes.clear();
         for (size_t n = 0; n < noteCount; ++n)
         {
            PlaylistNoteEvent note;
            if (!(in >> note.pitch >> note.startBeats >> note.lengthBeats >> note.velocity))
               return false;
            clip.notes.push_back(note);
         }
         if (!(in >> tag >> autoCount) || tag != 'A')
            return false;
         clip.automation.clear();
         for (size_t n = 0; n < autoCount; ++n)
         {
            PlaylistAutomationPoint point;
            if (!(in >> point.timeBeats >> point.value))
               return false;
            clip.automation.push_back(point);
         }
         std::getline(in, line); //consume end of line
         if (clip.id >= mNextClipId)
            mNextClipId = clip.id + 1;
         // Snapshot clips were retired; old saves may still contain them.
         if (typeInt != 1)
            mClips.push_back(clip);
      }
      return true;
   }

   // Reads the pre-rebuild typed-track format ("playlist-grid-v1") and
   // converts tracks 1:1 into lanes. Clips migrate with their content;
   // cable patches are not migrated (fresh outputs, needs re-patching).
   bool MigrateFromTracks(std::istringstream& in)
   {
      size_t trackCount = 0, clipCount = 0;
      int loopFlag = 0, numBars = 32, nextClipId = 0;
      int loopStart = 0, loopEnd = 8;
      if (!(in >> loopFlag >> loopStart >> loopEnd >> numBars >> nextClipId >> trackCount >> clipCount))
         return false;
      mLoopEnabled = (loopFlag != 0);
      mLoopStart = loopStart;
      mLoopEnd = loopEnd;
      mNumBars = numBars;
      mNextClipId = nextClipId;
      std::string line;
      std::getline(in, line); //consume end of line
      mLanes.clear();
      mClips.clear();
      mNextLaneId = 0;
      std::map<int, int> trackToLane;
      for (size_t i = 0; i < trackCount; ++i)
      {
         if (!std::getline(in, line))
            return false;
         std::istringstream row(line);
         char tag = 0;
         int index = 0, kind = 0, muted = 0;
         std::string name;
         if (!(row >> tag >> index >> kind >> muted) || tag != 'T')
            return false;
         std::getline(row, name);
         if (!name.empty() && name[0] == ' ')
            name.erase(0, 1);
         PlaylistLane lane;
         lane.id = mNextLaneId++;
         lane.muted = (muted != 0);
         lane.kind = PlaylistClipTypeFromInt(kind);
         lane.name = name;
         trackToLane[index] = lane.id;
         mLanes.push_back(lane);
      }
      if (!ReadClips(in, clipCount))
         return false;
      // Remap the old track indices to the new lane ids.
      for (auto& clip : mClips)
      {
         auto found = trackToLane.find(clip.laneId);
         if (found == trackToLane.end())
            return false;
         clip.laneId = found->second;
      }
      return true;
   }

   typename std::vector<PlaylistClip>::iterator FindClip(int clipId)
   {
      for (auto it = mClips.begin(); it != mClips.end(); ++it)
      {
         if (it->id == clipId)
            return it;
      }
      return mClips.end();
   }

   typename std::vector<PlaylistClip>::const_iterator FindClipConst(int clipId) const
   {
      for (auto it = mClips.begin(); it != mClips.end(); ++it)
      {
         if (it->id == clipId)
            return it;
      }
      return mClips.end();
   }

   typename std::vector<PlaylistLane>::iterator FindLane(int laneId)
   {
      for (auto it = mLanes.begin(); it != mLanes.end(); ++it)
      {
         if (it->id == laneId)
            return it;
      }
      return mLanes.end();
   }

   typename std::vector<PlaylistLane>::const_iterator FindLaneConst(int laneId) const
   {
      for (auto it = mLanes.begin(); it != mLanes.end(); ++it)
      {
         if (it->id == laneId)
            return it;
      }
      return mLanes.end();
   }

   std::vector<PlaylistLane> mLanes;
   std::vector<PlaylistClip> mClips;
   bool mLoopEnabled{ false };
   int mLoopStart{ 0 };
   int mLoopEnd{ 8 };
   int mNumBars{ 32 };
   int mNextClipId{ 0 };
   int mNextLaneId{ 0 };
};
