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
//  Owns tracks, clips, loop range, grid snapping, and the text
//  serialization used for both unit tests and .bsk save/restore.
//  The audio thread only reads this data; all mutation happens on the
//  UI thread, so no locks are taken here.
//

#pragma once

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

enum class PlaylistClipType
{
   Note = 0,
   Snapshot = 1,
   Audio = 2,
   Automation = 3
};

inline int PlaylistClipTypeToInt(PlaylistClipType type)
{
   return static_cast<int>(type);
}

inline PlaylistClipType PlaylistClipTypeFromInt(int value)
{
   switch (value)
   {
      case 1:
         return PlaylistClipType::Snapshot;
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
   float value{ 0 };
};

struct PlaylistClip
{
   int id{ -1 };
   PlaylistClipType type{ PlaylistClipType::Note };
   int trackIndex{ 0 };
   double startBar{ 0 }; //in bars (measures), fractional allowed pre-snap
   double lengthBars{ 1 }; //in bars, always >= kMinLengthBars after edits
   std::string reference; //source module path for reference-type clips, empty means embedded
   int snapshotIndex{ -1 }; //snapshot clips only
   std::string samplePath; //audio clips only, stored like SamplePlayer (relative when possible)
   std::vector<PlaylistNoteEvent> notes; //embedded note clips
   std::vector<PlaylistAutomationPoint> automation; //embedded automation clips

   double EndBar() const { return startBar + lengthBars; }
   bool ContainsBar(double bar) const { return bar >= startBar && bar < EndBar(); }
};

struct PlaylistTrack
{
   int index{ 0 };
   PlaylistClipType kind{ PlaylistClipType::Note };
   std::string name;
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

   static double WrapIntoLoop(double bar, int loopStart, double length)
   {
      double rel = std::fmod(bar - (double)loopStart, length);
      if (rel < 0)
         rel += length;
      return (double)loopStart + rel;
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

   int GetNumTracks() const { return (int)mTracks.size(); }
   int GetNumClips() const { return (int)mClips.size(); }
   const std::vector<PlaylistTrack>& GetTracks() const { return mTracks; }
   const std::vector<PlaylistClip>& GetClips() const { return mClips; }

   void SetTrackMuted(int trackIndex, bool muted)
   {
      for (auto& track : mTracks)
      {
         if (track.index == trackIndex)
         {
            track.muted = muted;
            return;
         }
      }
   }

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

   static double SnapBar(double bar, double gridBars)
   {
      if (gridBars <= 0)
         return std::max(0.0, bar);
      return std::max(0.0, std::floor(bar / gridBars + 0.5) * gridBars);
   }

   // Wraps a transport bar position into the loop range. No-op when the
   // loop is disabled or degenerate. Pure function for testability.
   double WrapBarForLoop(double bar) const
   {
      if (!mLoopEnabled || mLoopEnd <= mLoopStart)
         return bar;
      double length = (double)(mLoopEnd - mLoopStart);
      double wrapped = std::fmod(bar - (double)mLoopStart, length);
      if (wrapped < 0)
         wrapped += length;
      return (double)mLoopStart + wrapped;
   }

   int AddTrack(PlaylistClipType kind, const std::string& name)
   {
      PlaylistTrack track;
      track.index = (int)mTracks.size();
      track.kind = kind;
      track.name = name;
      mTracks.push_back(track);
      return track.index;
   }

   void ClearTracks()
   {
      mTracks.clear();
      mClips.clear();
   }

   // Returns the new clip id, or -1 on invalid input.
   int AddClip(PlaylistClipType type, int trackIndex, double startBar, double lengthBars, double gridBars = 1.0)
   {
      if (trackIndex < 0 || lengthBars <= 0)
         return -1;
      PlaylistClip clip;
      clip.id = mNextClipId++;
      clip.type = type;
      clip.trackIndex = trackIndex;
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

   bool MoveClip(int clipId, double newStartBar, int newTrackIndex = -1, double gridBars = 1.0)
   {
      auto it = FindClip(clipId);
      if (it == mClips.end())
         return false;
      it->startBar = SnapBar(newStartBar, gridBars);
      if (newTrackIndex >= 0)
         it->trackIndex = newTrackIndex;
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

   void ClearClips() { mClips.clear(); }

   // Text serialization shared by unit tests and .bsk save/restore.
   // The module stores this blob as a single string in the FileStream.
   std::string ToText() const
   {
      std::ostringstream out;
      out << "playlist-grid-v1\n";
      out << (mLoopEnabled ? 1 : 0) << ' ' << mLoopStart << ' ' << mLoopEnd << ' ' << mNumBars << ' ' << mNextClipId << ' ' << mTracks.size() << ' ' << mClips.size() << '\n';
      for (const auto& track : mTracks)
      {
         out << "T " << track.index << ' ' << PlaylistClipTypeToInt(track.kind) << ' ' << (track.muted ? 1 : 0) << ' ' << track.name << '\n';
      }
      for (const auto& clip : mClips)
      {
         out << "C " << clip.id << ' ' << PlaylistClipTypeToInt(clip.type) << ' ' << clip.trackIndex << ' ' << clip.startBar << ' ' << clip.lengthBars << ' ' << clip.snapshotIndex << '\n';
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
      if (!std::getline(in, header) || header != "playlist-grid-v1")
         return false;
      size_t trackCount = 0, clipCount = 0;
      int loopFlag = 0;
      if (!(in >> loopFlag >> mLoopStart >> mLoopEnd >> mNumBars >> mNextClipId >> trackCount >> clipCount))
         return false;
      mLoopEnabled = (loopFlag != 0);
      std::string line;
      std::getline(in, line); //consume end of line
      mTracks.clear();
      mClips.clear();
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
         PlaylistTrack track;
         track.index = index;
         track.kind = PlaylistClipTypeFromInt(kind);
         track.muted = (muted != 0);
         track.name = name;
         mTracks.push_back(track);
      }
      for (size_t i = 0; i < clipCount; ++i)
      {
         PlaylistClip clip;
         char tag = 0;
         int typeInt = 0;
         size_t noteCount = 0, autoCount = 0;
         if (!(in >> tag >> clip.id >> typeInt >> clip.trackIndex >> clip.startBar >> clip.lengthBars >> clip.snapshotIndex) || tag != 'C')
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
         mClips.push_back(clip);
      }
      return true;
   }

private:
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

   std::vector<PlaylistTrack> mTracks;
   std::vector<PlaylistClip> mClips;
   bool mLoopEnabled{ false };
   int mLoopStart{ 0 };
   int mLoopEnd{ 8 };
   int mNumBars{ 32 };
   int mNextClipId{ 0 };
};
