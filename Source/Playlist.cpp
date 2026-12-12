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
//  Playlist.cpp
//  Bespoke
//
//  FL-studio-style clip timeline. Lanes are untyped: any clip kind can be
//  freely placed on any lane, and overlapping clips merge at playback.
//  The timeline view edits arrangement; the editor view edits the
//  selected clip's content. All editing works with tap and drag only:
//  no right-click, hover, or keyboard shortcuts are required.
//
//  NOTE: overrides of OnClicked/MouseMoved/MouseReleased must call the
//  IDrawableModule base implementations first, otherwise buttons,
//  checkboxes, and sliders stop working (the base dispatches to them).
//

#include "Playlist.h"
#include "ControlRecorder.h"
#include "IAudioReceiver.h"
#include "LFO.h"
#include "ModularSynth.h"
#include "NoteCanvas.h"
#include "Sample.h"
#include "SaveTarget.h"
#include "SynthGlobals.h"
#include "ofxJSONElement.h"

#include <algorithm>
#include <cmath>

static const float kTimelineMargin = 6;
static const float kLaneHeight = 30;
static const float kLaneGap = 4; //room for a touch-friendly cable nub per lane
static const float kResizeZone = 10; //touch-friendly edge handle width
static const float kLabelWidth = 60; //tap zone that toggles lane mute
static const int kEditorRows = 12;
static const int kPianoRows = 24; //two octaves in the note editor
static const float kEditorCellH = 12;
static const float kPianoKeysWidth = 44;

static ModuleCategory ClipTypeCategory(PlaylistClipType type)
{
   switch (type)
   {
      case PlaylistClipType::Audio:
         return kModuleCategory_Audio;
      case PlaylistClipType::Automation:
         return kModuleCategory_Modulator;
      case PlaylistClipType::Note:
      default:
         return kModuleCategory_Note;
   }
}

Playlist::Playlist()
: IDrawableModule(400, 0)
{
   mGrid.SetNumBars(mNumBars);
}

Playlist::~Playlist()
{
   if (mTransportListenerInfo != nullptr)
      TheTransport->RemoveListener(this);
   if (mAudioPollerAdded)
      TheTransport->RemoveAudioPoller(this);
   for (auto& entry : mLaneNoteCables)
      delete entry.second;
   mLaneNoteCables.clear();
   ClearAudioSamples();
}

void Playlist::ClearAudioSamples()
{
   for (auto& entry : mAudioSamples)
      delete entry.second;
   mAudioSamples.clear();
   mMissingAudioPaths.clear();
   mLastAudioPreStart = 0;
}

void Playlist::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   mPositionSlider = new FloatSlider(this, "position", 3, 3, mWidth - 6, 15, &mPlayheadBar, 0, mNumBars);
   mLaneKindButton = new ClickButton(this, "lane:note", 3, 20);
   mDeleteButton = new ClickButton(this, "del", -1, -1);
   mDuplicateButton = new ClickButton(this, "dup", -1, -1);
   mEditButton = new ClickButton(this, "edit", -1, -1);
   mBackButton = new ClickButton(this, "back", 3, 20);
   mResetButton = new ClickButton(this, "reset", 3, 37);
   mLaneAddButton = new ClickButton(this, "lane+", -1, -1);
   mLaneRemoveButton = new ClickButton(this, "lane-", -1, -1);
   mLoopCheckbox = new Checkbox(this, "loop", -1, -1, &mLoopEnabled);
   mLinkButton = new ClickButton(this, "link", -1, -1);
   mCaptureCheckbox = new Checkbox(this, "rec", -1, -1, &mCaptureArmed);
   mOctDownButton = new ClickButton(this, "oct-", -1, -1);
   mOctUpButton = new ClickButton(this, "oct+", -1, -1);
   mLoopStartSlider = new IntSlider(this, "loop start", -1, -1, mWidth - 6, 15, &mLoopStart, 0, mNumBars);
   mLoopEndSlider = new IntSlider(this, "loop end", -1, -1, mWidth - 6, 15, &mLoopEnd, 0, mNumBars);
   mLearnSlider = new FloatSlider(this, "learn", -1, -1, 120, 15, &mLearnValue, 0, 1);
   mLoadAudioButton = new ClickButton(this, "load", -1, -1);
   mLaneNameEntry = new TextEntry(this, "lane name", -1, -1, 12, &mLaneNameEdit);

   mDeleteButton->PositionTo(mLaneKindButton, kAnchor_Right_Padded);
   mDuplicateButton->PositionTo(mDeleteButton, kAnchor_Right_Padded);
   mEditButton->PositionTo(mDuplicateButton, kAnchor_Right_Padded);

   mLaneAddButton->PositionTo(mResetButton, kAnchor_Right_Padded);
   mLaneRemoveButton->PositionTo(mLaneAddButton, kAnchor_Right_Padded);
   mLoopCheckbox->PositionTo(mLaneRemoveButton, kAnchor_Right_Padded);

   mBackButton->PositionTo(mDeleteButton, kAnchor_Right);
   mLinkButton->PositionTo(mBackButton, kAnchor_Right_Padded);
   mCaptureCheckbox->PositionTo(mLinkButton, kAnchor_Right_Padded);
   mOctDownButton->PositionTo(mCaptureCheckbox, kAnchor_Right_Padded);
   mOctUpButton->PositionTo(mOctDownButton, kAnchor_Right_Padded);

   // Fresh modules start with one lane per clip kind. Saved modules
   // overwrite the grid from their blob in LoadState.
   mGrid.AddLane("note", PlaylistClipType::Note);
   mGrid.AddLane("auto", PlaylistClipType::Automation);
   mGrid.AddLane("audio", PlaylistClipType::Audio);
   SyncLaneOutputs();
   SetView(View::Timeline);
}

void Playlist::Init()
{
   IDrawableModule::Init();
   mTransportListenerInfo = TheTransport->AddListener(this, kInterval_4n, OffsetInfo(0, true), false);
   TheTransport->AddAudioPoller(this);
   mAudioPollerAdded = true;
   mLastWindowEnd = 0;
}

void Playlist::OnTimeEvent(double time)
{
   // Audio-thread-adjacent callback: store values only, no allocation.
   mPlayheadBar = TheTransport->GetMeasureTime(time);
}

void Playlist::PlayNote(NoteMessage note)
{
   // Called on the audio thread for live input: only enqueue, never allocate.
   mCaptureQueue.try_enqueue(note);
}

void Playlist::OnTransportAdvanced(float amount)
{
   if (!mEnabled)
   {
      // Don't leave notes sounding or audio positioned while disabled;
      // keep the windows current so re-enabling doesn't burst.
      FlushPendingOffs(gTime);
      for (auto& entry : mAudioSamples)
         entry.second->Reset();
      mLastWindowEnd = TheTransport->GetMeasureTime(gTime) + amount;
      return;
   }

   double windowStart = TheTransport->GetMeasureTime(gTime);
   double windowEnd = windowStart + amount;

   if (windowStart < mLastWindowEnd - 1e-6)
   {
      // Transport jumped (reset, loop wrap, scrub): sounding notes from the
      // old position can never receive their note-offs, so end them now.
      FlushPendingOffs(gTime);
   }
   mLastWindowEnd = windowEnd;

   ScheduleNoteClips(windowStart, windowEnd);
   OutputAutomation(windowEnd, gTime);
}

void Playlist::ScheduleNoteClips(double windowStart, double windowEnd)
{
   double beatsPerBar = BeatsPerBar();
   double msPerBar = TheTransport->MsPerBar();
   for (const auto& clip : mGrid.GetClips())
   {
      if (clip.type != PlaylistClipType::Note)
         continue;
      const PlaylistLane* lane = mGrid.FindLaneById(clip.laneId);
      if (lane != nullptr && lane->muted)
         continue;
      auto cableIt = mLaneNoteCables.find(clip.laneId);
      if (cableIt == mLaneNoteCables.end() || cableIt->second == nullptr)
         continue;
      for (const auto& note : clip.notes)
      {
         double startBar = clip.startBar + PlaylistGrid::BeatsToBars(note.startBeats, beatsPerBar);
         if (!PlaylistGrid::IsBarTriggered(startBar, windowStart, windowEnd, mLoopEnabled, mLoopStart, mLoopEnd))
            continue;
         double time = gTime + (startBar - windowStart) * msPerBar;
         if (time < gTime)
            time = gTime;
         cableIt->second->PlayNoteOutput(NoteMessage(time, note.pitch, note.velocity));
         PendingNoteOff pending;
         pending.laneId = clip.laneId;
         pending.pitch = note.pitch;
         pending.endBar = startBar + PlaylistGrid::BeatsToBars(note.lengthBeats, beatsPerBar);
         mPendingOffs.push_back(pending);
      }
   }

   for (size_t i = 0; i < mPendingOffs.size();)
   {
      if (PlaylistGrid::IsBarTriggered(mPendingOffs[i].endBar, windowStart, windowEnd, mLoopEnabled, mLoopStart, mLoopEnd))
      {
         double time = gTime + (mPendingOffs[i].endBar - windowStart) * msPerBar;
         if (time < gTime)
            time = gTime;
         auto cableIt = mLaneNoteCables.find(mPendingOffs[i].laneId);
         if (cableIt != mLaneNoteCables.end() && cableIt->second != nullptr)
            cableIt->second->PlayNoteOutput(NoteMessage(time, mPendingOffs[i].pitch, 0));
         mPendingOffs.erase(mPendingOffs.begin() + i);
      }
      else
      {
         ++i;
      }
   }
}

void Playlist::FlushPendingOffs(double time)
{
   for (const auto& pending : mPendingOffs)
   {
      auto cableIt = mLaneNoteCables.find(pending.laneId);
      if (cableIt != mLaneNoteCables.end() && cableIt->second != nullptr)
         cableIt->second->PlayNoteOutput(NoteMessage(time, pending.pitch, 0));
   }
   mPendingOffs.clear();
}

void Playlist::OutputAutomation(double bar, double time)
{
   double beatsPerBar = BeatsPerBar();
   for (const auto& lane : mGrid.GetLanes())
   {
      if (lane.muted)
         continue;
      auto cableIt = mLaneAutoCables.find(lane.id);
      if (cableIt == mLaneAutoCables.end() || cableIt->second == nullptr)
         continue;
      const PlaylistClip* active = nullptr;
      for (const auto& clip : mGrid.GetClips())
      {
         if (clip.type == PlaylistClipType::Automation && clip.laneId == lane.id && clip.ContainsBar(bar))
            active = &clip; //last match wins
      }
      if (active == nullptr)
         continue;
      float value = 0;
      if (!PlaylistGrid::EvaluateAutomation(*active, (bar - active->startBar) * beatsPerBar, value))
         continue;
      for (auto* cable : cableIt->second->GetPatchCables())
      {
         IUIControl* target = dynamic_cast<IUIControl*>(cable->GetTarget());
         if (target == nullptr)
            continue;
         if (target->ModulatorUsesLiteralValue())
            target->SetValue(value, time);
         else
            target->SetValue(target->GetValueForMidiCC(value), time);
      }
   }
}

void Playlist::Poll()
{
   DrainCaptureQueue();
   CaptureAutomation();
   EnsureAudioLoaded();
   SyncLaneNameEntry();
   if (mView == View::Editor && mGrid.FindClipById(mSelectedClipId) == nullptr)
      SetView(View::Timeline);
}

void Playlist::SyncLaneNameEntry()
{
   int targetId = -1;
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   if (clip != nullptr)
      targetId = clip->laneId;
   else if (mGrid.GetNumLanes() > 0)
      targetId = mGrid.GetLanes().back().id;
   if (targetId == mLaneNameSyncId)
      return;
   mLaneNameSyncId = targetId;
   const PlaylistLane* lane = mGrid.FindLaneById(targetId);
   mLaneNameEdit = (lane != nullptr) ? lane->name : std::string();
   mLaneNameEntry->SetText(mLaneNameEdit);
}

void Playlist::TextEntryComplete(TextEntry* entry)
{
   if (entry == mLaneNameEntry && !mLaneNameEdit.empty())
   {
      int targetId = -1;
      const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
      if (clip != nullptr)
         targetId = clip->laneId;
      else if (mGrid.GetNumLanes() > 0)
         targetId = mGrid.GetLanes().back().id;
      PlaylistLane* lane = mGrid.FindLaneById(targetId);
      if (lane != nullptr)
         lane->name = mLaneNameEdit;
      mLaneNameSyncId = -2; //force resync
   }
}

void Playlist::DrainCaptureQueue()
{
   NoteMessage note;
   while (mCaptureQueue.try_dequeue(note))
      RecordCapturedNote(note);
}

void Playlist::RecordCapturedNote(const NoteMessage& note)
{
   if (!mCaptureArmed)
      return;
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Note)
      return;
   double beatsPerBar = BeatsPerBar();
   double noteBar = TheTransport->GetMeasureTime(note.time);
   double beat = (noteBar - clip->startBar) * beatsPerBar;
   double clipBeats = clip->lengthBars * beatsPerBar;
   if (beat < 0 || beat >= clipBeats)
      return; //outside the armed clip
   double quantized = std::floor(beat * 4 + 0.5) / 4;
   if (note.velocity > 0)
   {
      for (const auto& existing : clip->notes)
      {
         if (existing.pitch == note.pitch && std::fabs(existing.startBeats - quantized) < 1e-6)
            return; //already captured
      }
      PlaylistNoteEvent captured;
      captured.pitch = note.pitch;
      captured.startBeats = quantized;
      captured.lengthBeats = 1.0;
      captured.velocity = note.velocity;
      clip->notes.push_back(captured);
   }
   else
   {
      for (auto& existing : clip->notes)
      {
         if (existing.pitch == note.pitch && existing.startBeats <= quantized && quantized < existing.startBeats + existing.lengthBeats)
         {
            existing.lengthBeats = std::max(0.25, quantized - existing.startBeats);
            break;
         }
      }
   }
}

void Playlist::CaptureAutomation()
{
   if (!mCaptureArmed)
      return;
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Automation)
      return;
   double beatsPerBar = BeatsPerBar();
   double nowBar = TheTransport->GetMeasureTime(gTime);
   double beat = (nowBar - clip->startBar) * beatsPerBar;
   double clipBeats = clip->lengthBars * beatsPerBar;
   if (beat < 0 || beat >= clipBeats)
      return; //outside the armed clip
   double quantized = std::floor(beat * 4 + 0.5) / 4;
   for (auto& point : clip->automation)
   {
      if (std::fabs(point.timeBeats - quantized) < 1e-6)
      {
         point.value = mLearnValue;
         return;
      }
   }
   PlaylistAutomationPoint captured;
   captured.timeBeats = quantized;
   captured.value = mLearnValue;
   clip->automation.push_back(captured);
   PlaylistGrid::SortAutomation(*clip);
}

void Playlist::Process(double time)
{
   if (!mEnabled)
      return;

   double msPerBar = TheTransport->MsPerBar();
   if (!(msPerBar > 0))
      return;

   // Jump detection runs once for the whole block (all lanes share the
   // transport timeline), before any per-lane work below.
   double blockAmount = gBufferSize * gInvSampleRateMs / msPerBar;
   double blockPreStart = TheTransport->GetMeasureTime(time) - blockAmount;
   if (blockPreStart < mLastAudioPreStart - 1e-6 || blockPreStart > mLastAudioPreStart + blockAmount * 1.5 + 1e-6)
   {
      // Transport jumped (reset, loop wrap, scrub): stop everything so
      // clips re-arm from their new positions below.
      for (auto& entry : mAudioSamples)
         entry.second->Reset();
   }
   mLastAudioPreStart = blockPreStart;

   double beatsPerBar = BeatsPerBar();
   double tempo = TheTransport->GetTempo();
   double secPerBeat = 60.0 / std::max(1.0, tempo);

   for (const auto& lane : mGrid.GetLanes())
   {
      if (lane.kind != PlaylistClipType::Audio || lane.muted)
         continue;
      auto cableIt = mLaneAudioCables.find(lane.id);
      if (cableIt == mLaneAudioCables.end() || cableIt->second == nullptr)
         continue;
      IAudioReceiver* target = cableIt->second->GetAudioReceiver();
      if (target == nullptr)
         continue;
      int bufferSize = target->GetBuffer()->BufferSize();
      if (bufferSize <= 0)
         continue;
      double amount = bufferSize * gInvSampleRateMs / msPerBar;
      double postEnd = TheTransport->GetMeasureTime(time);
      double preStart = postEnd - amount;
      double blockStartMs = time - bufferSize * gInvSampleRateMs;
      int targetChans = target->GetBuffer()->NumActiveChannels();
      bool wroteViz = false;

      for (const auto& clip : mGrid.GetClips())
      {
         if (clip.type != PlaylistClipType::Audio || clip.laneId != lane.id)
            continue;
         auto it = mAudioSamples.find(clip.id);
         if (it == mAudioSamples.end() || it->second == nullptr)
            continue;
         Sample* sample = it->second;

         double clipStart = clip.startBar;
         double clipEnd = clip.startBar + clip.lengthBars;
         if (preStart >= clipEnd || preStart + amount <= clipStart)
         {
            if (sample->IsPlaying())
               sample->Reset();
            continue;
         }

         double startSampleIdx = (clipStart - preStart) / amount * bufferSize;
         bool startsInBlock = startSampleIdx >= 0 && startSampleIdx < bufferSize;
         if (startsInBlock || !sample->IsPlaying())
         {
            double offsetBeats = std::max(0.0, preStart - clipStart) * beatsPerBar;
            double offsetSamples = offsetBeats * secPerBeat * sample->GetOriginalSampleRate();
            double stopSamples = clip.lengthBars * beatsPerBar * secPerBeat * sample->GetOriginalSampleRate();
            double eventMs = blockStartMs + std::max(0.0, startSampleIdx) * gInvSampleRateMs;
            sample->Play(eventMs, 1.0f, (int)offsetSamples, (int)stopSamples);
         }

         gWorkChannelBuffer.SetNumActiveChannels(2);
         if (!sample->ConsumeData(time, &gWorkChannelBuffer, bufferSize, true))
            continue;
         for (int ch = 0; ch < 2; ++ch)
         {
            int targetCh = std::min(ch, std::max(0, targetChans - 1));
            Add(target->GetBuffer()->GetChannel(targetCh), gWorkChannelBuffer.GetChannel(ch), bufferSize);
            if (!wroteViz)
               GetVizBuffer()->WriteChunk(gWorkChannelBuffer.GetChannel(ch), bufferSize, ch);
         }
         wroteViz = true;
      }
   }
}

void Playlist::LoadAudioFileForSelectedClip()
{
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Audio)
      return;
   int clipId = clip->id;
   auto filePattern = TheSynth->GetAudioFormatManager().getWildcardForAllFormats();
   if (juce::File::areFileNamesCaseSensitive())
      filePattern += ";" + filePattern.toUpperCase();
   auto onChosen = [this, clipId](const juce::FileChooser& chooser)
   {
      juce::File file = GetChosenFileForReading(chooser);
      if (!file.existsAsFile())
         return;
      PlaylistClip* target = mGrid.FindClipById(clipId);
      if (target == nullptr || target->type != PlaylistClipType::Audio)
         return;
      target->samplePath = file.getFullPathName().toStdString();
      mMissingAudioPaths.erase(target->samplePath);
      auto existing = mAudioSamples.find(clipId);
      if (existing != mAudioSamples.end())
      {
         delete existing->second;
         mAudioSamples.erase(existing);
      }
      Sample* sample = new Sample();
      if (sample->Read(target->samplePath.c_str()))
         mAudioSamples[clipId] = sample;
      else
      {
         delete sample;
         mMissingAudioPaths.insert(target->samplePath);
      }
   };
   BrowseForFileToOpen("Load sample", juce::File(ofToSamplePath("")), filePattern, onChosen);
}

void Playlist::EnsureAudioLoaded()
{
   for (const auto& clip : mGrid.GetClips())
   {
      if (clip.type != PlaylistClipType::Audio || clip.samplePath.empty())
         continue;
      if (mAudioSamples.find(clip.id) != mAudioSamples.end())
         continue;
      if (mMissingAudioPaths.find(clip.samplePath) != mMissingAudioPaths.end())
         continue;
      Sample* sample = new Sample();
      if (sample->Read(clip.samplePath.c_str()))
         mAudioSamples[clip.id] = sample;
      else
      {
         delete sample;
         mMissingAudioPaths.insert(clip.samplePath);
      }
   }
}

double Playlist::BeatsPerBar() const
{
   return TheTransport->GetTimeSigTop() * 4.0 / std::max(1, TheTransport->GetTimeSigBottom());
}

bool Playlist::IsClipSelected() const
{
   return mGrid.FindClipById(mSelectedClipId) != nullptr;
}

bool Playlist::IsNoteClipSelected() const
{
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   return clip != nullptr && clip->type == PlaylistClipType::Note;
}

bool Playlist::IsAutomationClipSelected() const
{
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   return clip != nullptr && clip->type == PlaylistClipType::Automation;
}

bool Playlist::IsAudioClipSelected() const
{
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   return clip != nullptr && clip->type == PlaylistClipType::Audio;
}

PlaylistClip* Playlist::SelectedClip()
{
   return mGrid.FindClipById(mSelectedClipId);
}

PatchCableSource* Playlist::LaneOutputCable(const PlaylistLane& lane)
{
   if (lane.kind == PlaylistClipType::Note)
   {
      auto it = mLaneNoteCables.find(lane.id);
      return (it == mLaneNoteCables.end()) ? nullptr : it->second->GetPatchCableSource();
   }
   if (lane.kind == PlaylistClipType::Automation)
   {
      auto it = mLaneAutoCables.find(lane.id);
      return (it == mLaneAutoCables.end()) ? nullptr : it->second;
   }
   if (lane.kind == PlaylistClipType::Audio)
   {
      auto it = mLaneAudioCables.find(lane.id);
      return (it == mLaneAudioCables.end()) ? nullptr : it->second;
   }
   return nullptr; //no output for this lane kind
}

void Playlist::FanOutCable(PatchCableSource* source, PlaylistClipType kind)
{
   // Copies one cable's connections to every lane of the given kind.
   // Used when migrating old shared outputs.
   if (source == nullptr)
      return;
   for (const auto& lane : mGrid.GetLanes())
   {
      if (lane.kind != kind)
         continue;
      PatchCableSource* dest = LaneOutputCable(lane);
      if (dest == nullptr || dest == source)
         continue;
      for (auto* cable : source->GetPatchCables())
      {
         IClickable* target = cable->GetTarget();
         if (target == nullptr)
            continue;
         PatchCable* added = dest->AddPatchCable(target);
         if (added != nullptr)
            dest->SetPatchCableTarget(added, target, false);
      }
   }
}

void Playlist::SyncLaneOutputs()
{
   // Each lane owns exactly the output matching its kind; other kinds are
   // never created, so every lane shows a single cable. Removing a lane
   // deletes its cable (and drops its patches), matching the lane's clips
   // being deleted too.
   for (const auto& lane : mGrid.GetLanes())
   {
      if (lane.kind == PlaylistClipType::Note && mLaneNoteCables.find(lane.id) == mLaneNoteCables.end())
      {
         AdditionalNoteCable* cable = new AdditionalNoteCable();
         cable->SetPatchCableSource(new PatchCableSource(this, kConnectionType_Note));
         AddPatchCableSource(cable->GetPatchCableSource());
         mLaneNoteCables[lane.id] = cable;
      }
      if (lane.kind == PlaylistClipType::Automation && mLaneAutoCables.find(lane.id) == mLaneAutoCables.end())
      {
         PatchCableSource* cable = new PatchCableSource(this, kConnectionType_UIControl);
         cable->SetAllowMultipleTargets(true);
         AddPatchCableSource(cable);
         mLaneAutoCables[lane.id] = cable;
      }
      if (lane.kind == PlaylistClipType::Audio && mLaneAudioCables.find(lane.id) == mLaneAudioCables.end())
      {
         PatchCableSource* cable = new PatchCableSource(this, kConnectionType_Audio);
         AddPatchCableSource(cable);
         mLaneAudioCables[lane.id] = cable;
      }
   }
   for (auto it = mLaneNoteCables.begin(); it != mLaneNoteCables.end();)
   {
      const PlaylistLane* lane = mGrid.FindLaneById(it->first);
      if (lane == nullptr || lane->kind != PlaylistClipType::Note)
      {
         RemovePatchCableSource(it->second->GetPatchCableSource());
         delete it->second;
         it = mLaneNoteCables.erase(it);
      }
      else
      {
         ++it;
      }
   }
   for (auto it = mLaneAutoCables.begin(); it != mLaneAutoCables.end();)
   {
      const PlaylistLane* lane = mGrid.FindLaneById(it->first);
      if (lane == nullptr || lane->kind != PlaylistClipType::Automation)
      {
         RemovePatchCableSource(it->second);
         it = mLaneAutoCables.erase(it);
      }
      else
      {
         ++it;
      }
   }
   for (auto it = mLaneAudioCables.begin(); it != mLaneAudioCables.end();)
   {
      const PlaylistLane* lane = mGrid.FindLaneById(it->first);
      if (lane == nullptr || lane->kind != PlaylistClipType::Audio)
      {
         RemovePatchCableSource(it->second);
         it = mLaneAudioCables.erase(it);
      }
      else
      {
         ++it;
      }
   }
}

void Playlist::SetView(View view)
{
   mView = view;
   mDragClipId = -1;
   mDragMode = DragMode::None;
   mEditDragNote = -1;
   mEditMoved = false;
   mEditFreshNote = false;
}

float Playlist::TimelineTop() const
{
   return ControlsBottom() + 8;
}

float Playlist::ControlsBottom() const
{
   if (mView == View::Editor)
   {
      float bottom = 37;
      if (IsAutomationClipSelected())
         bottom += 17;
      if (IsAudioClipSelected())
         bottom += 17;
      if (mLoopEnabled)
         bottom += 34;
      return bottom;
   }
   float bottom = 71; //kind row + lane row + lane name row
   if (mLoopEnabled)
      bottom += 34;
   return bottom;
}

void Playlist::LayoutControls()
{
   // Timeline view: kind row, lane row, lane name row; loop sliders below.
   bool timeline = (mView == View::Timeline);
   mLaneKindButton->SetShowing(timeline);
   mDeleteButton->SetShowing(true);
   mDuplicateButton->SetShowing(timeline);
   mEditButton->SetShowing(timeline);
   mBackButton->SetShowing(!timeline);
   mResetButton->SetShowing(timeline);
   mLaneAddButton->SetShowing(timeline);
   mLaneRemoveButton->SetShowing(timeline);
   mLoopCheckbox->SetShowing(timeline);
   mLaneNameEntry->SetShowing(timeline);
   // Delete stays at its chained position in both views.
   if (timeline)
   {
      mLaneKindButton->SetPosition(3, 20);
      mDeleteButton->PositionTo(mLaneKindButton, kAnchor_Right_Padded);
      mDuplicateButton->PositionTo(mDeleteButton, kAnchor_Right_Padded);
      mEditButton->PositionTo(mDuplicateButton, kAnchor_Right_Padded);
      mResetButton->SetPosition(3, 37);
      mLaneAddButton->PositionTo(mResetButton, kAnchor_Right_Padded);
      mLaneRemoveButton->PositionTo(mLaneAddButton, kAnchor_Right_Padded);
      mLoopCheckbox->PositionTo(mLaneRemoveButton, kAnchor_Right_Padded);
      mLaneNameEntry->SetPosition(3, 54);
   }
   else
   {
      mBackButton->SetPosition(3, 20);
      mDeleteButton->PositionTo(mBackButton, kAnchor_Right_Padded);
      mLinkButton->PositionTo(mDeleteButton, kAnchor_Right_Padded);
      mCaptureCheckbox->PositionTo(mLinkButton, kAnchor_Right_Padded);
      mOctDownButton->PositionTo(mCaptureCheckbox, kAnchor_Right_Padded);
      mOctUpButton->PositionTo(mOctDownButton, kAnchor_Right_Padded);
   }

   // Editor-only controls live in the dynamic stack below.
   float y = (mView == View::Timeline) ? 71 : 37;
   bool showLearn = mView == View::Editor && IsAutomationClipSelected();
   mLearnSlider->SetShowing(showLearn);
   if (showLearn)
   {
      mLearnSlider->SetPosition(3, y);
      y += 17;
   }
   bool showLoad = mView == View::Editor && IsAudioClipSelected();
   mLoadAudioButton->SetShowing(showLoad);
   if (showLoad)
   {
      mLoadAudioButton->SetPosition(3, y);
      y += 17;
   }
   mLinkButton->SetShowing(mView == View::Editor);
   mCaptureCheckbox->SetShowing(mView == View::Editor);
   mOctDownButton->SetShowing(mView == View::Editor && IsNoteClipSelected());
   mOctUpButton->SetShowing(mView == View::Editor && IsNoteClipSelected());
   mLoopStartSlider->SetShowing(mLoopEnabled);
   mLoopEndSlider->SetShowing(mLoopEnabled);
   if (mLoopEnabled)
   {
      mLoopStartSlider->SetPosition(3, y);
      y += 17;
      mLoopEndSlider->SetPosition(3, y);
      y += 17;
   }

   // Each lane's single output nub sits at the right edge of its lane.
   // (With default automatic positioning they would all pile up at the
   // module's bottom edge and overlap.)
   for (size_t order = 0; order < mGrid.GetLanes().size(); ++order)
   {
      float rowTop = TimelineTop() + order * (kLaneHeight + kLaneGap);
      PatchCableSource* cable = nullptr;
      auto noteIt = mLaneNoteCables.find(mGrid.GetLanes()[order].id);
      if (noteIt != mLaneNoteCables.end() && noteIt->second != nullptr)
         cable = noteIt->second->GetPatchCableSource();
      else
      {
         auto autoIt = mLaneAutoCables.find(mGrid.GetLanes()[order].id);
         if (autoIt != mLaneAutoCables.end())
            cable = autoIt->second;
         else
         {
            auto audioIt = mLaneAudioCables.find(mGrid.GetLanes()[order].id);
            if (audioIt != mLaneAudioCables.end())
               cable = audioIt->second;
         }
      }
      if (cable != nullptr)
      {
         cable->SetManualPosition((int)mWidth - 6, (int)(rowTop + kLaneHeight / 2));
         cable->SetOverrideCableDir(ofVec2f(1, 0), PatchCableSource::Side::kRight);
      }
   }
}

float Playlist::TimelineHeight() const
{
   return mGrid.GetNumLanes() * (kLaneHeight + kLaneGap);
}

ofRectangle Playlist::TimelineRect()
{
   float w, h;
   GetModuleDimensions(w, h);
   return ofRectangle(kTimelineMargin, TimelineTop(), w - kTimelineMargin * 2, TimelineHeight());
}

ofRectangle Playlist::ClipRect(const PlaylistClip& clip)
{
   ofRectangle timeline = TimelineRect();
   float pixelsPerBar = timeline.width / mNumBars;
   float x = timeline.x + (float)clip.startBar * pixelsPerBar;
   float width = MAX((float)clip.lengthBars * pixelsPerBar, kResizeZone + 4);
   int order = LaneOrderOf(clip);
   float y = timeline.y + order * (kLaneHeight + kLaneGap);
   return ofRectangle(x, y, width, kLaneHeight);
}

int Playlist::LaneOrderOf(const PlaylistClip& clip) const
{
   return std::max(0, mGrid.LaneOrder(clip.laneId));
}

int Playlist::LaneAt(float y)
{
   ofRectangle timeline = TimelineRect();
   for (int i = 0; i < mGrid.GetNumLanes(); ++i)
   {
      float rowTop = timeline.y + i * (kLaneHeight + kLaneGap);
      if (y >= rowTop && y < rowTop + kLaneHeight)
         return i;
   }
   return -1;
}

double Playlist::BarAt(float x)
{
   ofRectangle timeline = TimelineRect();
   double bar = (x - timeline.x) / timeline.width * mNumBars;
   if (bar < 0)
      bar = 0;
   if (bar > mNumBars)
      bar = mNumBars;
   return bar;
}

const PlaylistClip* Playlist::ClipAt(float x, float y)
{
   for (int i = (int)mGrid.GetClips().size() - 1; i >= 0; --i)
   {
      const PlaylistClip& clip = mGrid.GetClips()[i];
      if (LaneOrderOf(clip) < 0)
         continue;
      if (ClipRect(clip).contains(x, y))
         return &clip;
   }
   return nullptr;
}

bool Playlist::TapHitsControl(float x, float y)
{
   for (auto* control : GetUIControls())
   {
      if (control->TestClick(x, y, false, true))
         return true;
   }
   return false;
}

const char* Playlist::KindName(PlaylistClipType type) const
{
   switch (type)
   {
      case PlaylistClipType::Audio:
         return "audio";
      case PlaylistClipType::Automation:
         return "auto";
      case PlaylistClipType::Note:
      default:
         return "note";
   }
}

void Playlist::CycleLaneKind()
{
   switch (mLaneKind)
   {
      case PlaylistClipType::Note:
         mLaneKind = PlaylistClipType::Automation;
         break;
      case PlaylistClipType::Automation:
         mLaneKind = PlaylistClipType::Audio;
         break;
      case PlaylistClipType::Audio:
      default:
         mLaneKind = PlaylistClipType::Note;
         break;
   }
   mLaneKindButton->SetLabel(("lane:" + std::string(KindName(mLaneKind))).c_str());
}

float Playlist::EditorTop() const
{
   return ControlsBottom() + 8 + TimelineHeight() + 8;
}

ofRectangle Playlist::EditorRect()
{
   if (mView != View::Editor || !IsClipSelected())
      return ofRectangle(0, 0, 0, 0);
   float w, h;
   GetModuleDimensions(w, h);
   return ofRectangle(kTimelineMargin, EditorTop(), w - kTimelineMargin * 2, h - EditorTop() - kTimelineMargin);
}

int Playlist::EditorCols() const
{
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   if (clip == nullptr)
      return 1;
   return std::max(1, (int)std::floor(clip->lengthBars * BeatsPerBar() + 0.5));
}

int Playlist::EditorRowCount() const
{
   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   if (clip != nullptr && clip->type == PlaylistClipType::Note)
      return kPianoRows;
   return kEditorRows;
}

static double SnapBeat(double beat)
{
   return std::floor(beat * 4 + 0.5) / 4;
}

static bool IsBlackKey(int pitch)
{
   switch (pitch % 12)
   {
      case 1:
      case 3:
      case 6:
      case 8:
      case 10:
         return true;
      default:
         return false;
   }
}

int Playlist::EditorRowPitch(int row) const
{
   return (mEditOctave + 1) * 12 + (EditorRowCount() - 1 - row);
}

// Grid geometry shared by drawing and hit-testing. Returns false when the
// editor isn't showing a note grid.
bool Playlist::EditorGridGeometry(float& gridX, float& gridY, float& cellW, int& cols, int& rows) const
{
   if (mView != View::Editor || !IsNoteClipSelected())
      return false;
   ofRectangle editor = const_cast<Playlist*>(this)->EditorRect();
   cols = EditorCols();
   rows = EditorRowCount();
   cellW = (editor.width - kPianoKeysWidth) / cols;
   gridX = editor.x + kPianoKeysWidth;
   gridY = editor.y + 14;
   return cellW > 0;
}

ofRectangle Playlist::EditorNoteRect(const PlaylistNoteEvent& note, float gridX, float gridY, float cellW) const
{
   int row = (EditorRowCount() - 1) - (note.pitch - (mEditOctave + 1) * 12);
   float x = gridX + (float)note.startBeats * cellW;
   float width = cellW * (float)note.lengthBeats;
   return ofRectangle(x, gridY + row * kEditorCellH, width, kEditorCellH);
}

int Playlist::FindEditorNote(float x, float y, bool& outRightEdge) const
{
   outRightEdge = false;
   PlaylistClip* clip = const_cast<Playlist*>(this)->SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Note)
      return -1;
   float gridX = 0, gridY = 0, cellW = 0;
   int cols = 0, rows = 0;
   if (!EditorGridGeometry(gridX, gridY, cellW, cols, rows))
      return -1;
   for (int i = (int)clip->notes.size() - 1; i >= 0; --i)
   {
      ofRectangle rect = EditorNoteRect(clip->notes[i], gridX, gridY, cellW);
      ofRectangle hit = rect.grow(2); //touch-friendly hit area
      if (hit.contains(x, y))
      {
         outRightEdge = (x >= rect.getMaxX() - 6);
         return i;
      }
   }
   return -1;
}

void Playlist::PressEditorNote(float x, float y)
{
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Note)
      return;
   mEditPressX = x;
   mEditPressY = y;
   mEditMoved = false;
   mEditDragNote = -1;

   bool rightEdge = false;
   int index = FindEditorNote(x, y, rightEdge);
   if (index >= 0)
   {
      mEditDragNote = index;
      mEditDragResize = rightEdge;
      mEditFreshNote = false;
      return;
   }

   // Tap on empty space: paint a new 1-beat note and let the drag extend it.
   float gridX = 0, gridY = 0, cellW = 0;
   int cols = 0, rows = 0;
   if (!EditorGridGeometry(gridX, gridY, cellW, cols, rows))
      return;
   double beat = SnapBeat((x - gridX) / cellW);
   int row = (int)std::floor((y - gridY) / kEditorCellH);
   int pitch = EditorRowPitch(row);
   if (beat < 0 || row < 0 || row >= rows || pitch < 0 || pitch > 127)
      return;
   double clipBeats = clip->lengthBars * BeatsPerBar();
   if (beat >= clipBeats)
      return;
   PlaylistNoteEvent note;
   note.pitch = pitch;
   note.startBeats = std::min(beat, clipBeats - 0.25);
   note.lengthBeats = 1.0;
   note.velocity = 100;
   clip->notes.push_back(note);
   mEditDragNote = (int)clip->notes.size() - 1;
   mEditDragResize = true;
   mEditFreshNote = true;
}

void Playlist::DragEditorNote(float x, float y)
{
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Note)
      return;
   if (mEditDragNote < 0 || mEditDragNote >= (int)clip->notes.size())
      return;
   if (std::fabs(x - mEditPressX) > 8 || std::fabs(y - mEditPressY) > 8)
      mEditMoved = true;
   if (!mEditMoved)
      return;

   float gridX = 0, gridY = 0, cellW = 0;
   int cols = 0, rows = 0;
   if (!EditorGridGeometry(gridX, gridY, cellW, cols, rows) || cellW <= 0)
      return;
   double clipBeats = clip->lengthBars * BeatsPerBar();
   PlaylistNoteEvent& note = clip->notes[mEditDragNote];
   if (mEditDragResize)
   {
      double endBeat = SnapBeat((x - gridX) / cellW);
      note.lengthBeats = std::max(0.25, std::min(endBeat, clipBeats) - note.startBeats);
   }
   else
   {
      double beat = SnapBeat((x - gridX) / cellW);
      int row = (int)std::floor((y - gridY) / kEditorCellH);
      int pitch = EditorRowPitch(row);
      if (row >= 0 && row < rows && pitch >= 0 && pitch <= 127)
         note.pitch = pitch;
      note.startBeats = std::max(0.0, std::min(beat, clipBeats - 0.25));
      if (note.startBeats + note.lengthBeats > clipBeats)
         note.lengthBeats = std::max(0.25, clipBeats - note.startBeats);
   }
}

void Playlist::ReleaseEditorNote(float x, float y)
{
   (void)x;
   (void)y;
   PlaylistClip* clip = SelectedClip();
   // A tap (press + release without moving) on an existing note deletes it.
   // Taps on empty space already painted a note on press, so keep it.
   if (!mEditMoved && !mEditFreshNote && mEditDragNote >= 0 && clip != nullptr && clip->type == PlaylistClipType::Note && mEditDragNote < (int)clip->notes.size())
      clip->notes.erase(clip->notes.begin() + mEditDragNote);
   mEditDragNote = -1;
   mEditMoved = false;
   mEditFreshNote = false;
}

void Playlist::ToggleAutomationPoint(int col, int row)
{
   PlaylistClip* clip = SelectedClip();
   if (clip == nullptr || clip->type != PlaylistClipType::Automation)
      return;
   if (col < 0 || row < 0 || row >= kEditorRows)
      return;
   float value = 1.0f - (float)row / (kEditorRows - 1);
   for (size_t i = 0; i < clip->automation.size(); ++i)
   {
      if (std::fabs(clip->automation[i].timeBeats - col) < 1e-6)
      {
         clip->automation.erase(clip->automation.begin() + i);
         return;
      }
   }
   PlaylistAutomationPoint point;
   point.timeBeats = col;
   point.value = value;
   clip->automation.push_back(point);
   PlaylistGrid::SortAutomation(*clip);
}

void Playlist::DrawModule()
{
   if (Minimized())
      return;

   mPlayheadBar = TheTransport->GetMeasureTime(gTime);

   mPositionSlider->SetExtents(0, mNumBars);
   mLoopStartSlider->SetExtents(0, mNumBars);
   mLoopEndSlider->SetExtents(0, mNumBars);

   LayoutControls();

   mPositionSlider->Draw();
   mLaneKindButton->Draw();
   mDeleteButton->Draw();
   mDuplicateButton->Draw();
   mEditButton->Draw();
   mBackButton->Draw();
   mResetButton->Draw();
   mLaneAddButton->Draw();
   mLaneRemoveButton->Draw();
   mLoopCheckbox->Draw();
   mLaneNameEntry->Draw();
   mLinkButton->Draw();
   mCaptureCheckbox->Draw();
   mOctDownButton->Draw();
   mOctUpButton->Draw();
   mLearnSlider->Draw();
   mLoadAudioButton->Draw();
   mLoopStartSlider->Draw();
   mLoopEndSlider->Draw();

   if (mView == View::Timeline)
      DrawTimeline();
   else
      DrawEditor();
}

void Playlist::DrawTimeline()
{
   ofRectangle timeline = TimelineRect();

   // Loop range shading.
   if (mLoopEnabled)
   {
      float pixelsPerBar = timeline.width / mNumBars;
      ofFill();
      ofSetColor(255, 255, 255, 20);
      ofRect(timeline.x, timeline.y, (mLoopEnd - mLoopStart) * pixelsPerBar, timeline.height);
   }

   // Lanes, bar lines, and labels.
   for (int order = 0; order < mGrid.GetNumLanes(); ++order)
   {
      float rowTop = timeline.y + order * (kLaneHeight + kLaneGap);
      ofFill();
      if (mGrid.GetLanes()[order].muted)
         ofSetColor(60, 60, 60, 90);
      else
         ofSetColor(0, 0, 0, 90);
      ofRect(timeline.x, rowTop, timeline.width, kLaneHeight);
      ofNoFill();
      ofSetColor(255, 255, 255, 40);
      ofRect(timeline.x, rowTop, timeline.width, kLaneHeight);

      std::string name = mGrid.GetLanes()[order].name;
      name += " [" + std::string(KindName(mGrid.GetLanes()[order].kind)) + "]";
      if (mGrid.GetLanes()[order].muted)
         name += " (M)";
      DrawTextNormal(name, timeline.x + 4, rowTop + 12);
   }
   ofSetColor(255, 255, 255, 25);
   for (int bar = 0; bar <= mNumBars; bar += 4)
   {
      float x = timeline.x + timeline.width * bar / mNumBars;
      ofLine(x, timeline.y, x, timeline.y + timeline.height);
   }

   double beatsPerBar = BeatsPerBar();

   // Clips (any kind on any lane; overlaps allowed).
   for (const auto& clip : mGrid.GetClips())
   {
      if (mGrid.LaneOrder(clip.laneId) < 0)
         continue;
      ofRectangle rect = ClipRect(clip);
      ofColor color = IDrawableModule::GetColor(ClipTypeCategory(clip.type));
      ofFill();
      color.a = (clip.id == mSelectedClipId) ? 220 : 140;
      ofSetColor(color);
      ofRect(rect);
      ofNoFill();
      ofSetColor(255, 255, 255, (clip.id == mSelectedClipId) ? 255 : 120);
      ofRect(rect);
      // Resize handle marker on the right edge.
      ofFill();
      ofSetColor(255, 255, 255, 90);
      ofRect(rect.getMaxX() - 4, rect.y + 4, 2, rect.height - 8);
      std::string label = KindName(clip.type);
      if (clip.type == PlaylistClipType::Audio)
      {
         if (!clip.samplePath.empty())
         {
            size_t slash = clip.samplePath.find_last_of("/\\");
            label += ">" + clip.samplePath.substr(slash == std::string::npos ? 0 : slash + 1);
         }
         else
         {
            label += ">(no file)";
         }
      }
      else if (!clip.reference.empty())
      {
         label += ">" + clip.reference;
      }
      DrawTextNormal(label, rect.x + 4, rect.y + 12);

      // Embedded note preview dots.
      if (clip.type == PlaylistClipType::Note && clip.lengthBars > 0)
      {
         ofSetColor(255, 255, 255, 200);
         for (const auto& note : clip.notes)
         {
            float nx = rect.x + (float)(note.startBeats / beatsPerBar / clip.lengthBars) * rect.width;
            float ny = rect.y + rect.height - 4 - (ofClamp((note.pitch - 24) / 72.0f, 0.0f, 1.0f) * (rect.height - 10));
            ofRect(nx - 1, ny - 1, 3, 3);
         }
      }

      // Embedded automation preview curve.
      if (clip.type == PlaylistClipType::Automation && clip.lengthBars > 0 && clip.automation.size() >= 2)
      {
         ofSetColor(120, 255, 160, 220);
         for (size_t i = 1; i < clip.automation.size(); ++i)
         {
            float x1 = rect.x + (float)(clip.automation[i - 1].timeBeats / beatsPerBar / clip.lengthBars) * rect.width;
            float y1 = rect.y + rect.height - 3 - clip.automation[i - 1].value * (rect.height - 6);
            float x2 = rect.x + (float)(clip.automation[i].timeBeats / beatsPerBar / clip.lengthBars) * rect.width;
            float y2 = rect.y + rect.height - 3 - clip.automation[i].value * (rect.height - 6);
            ofLine(x1, y1, x2, y2);
         }
      }
   }

   // Playhead.
   double playhead = mPlayheadBar;
   if (mLoopEnabled && playhead >= mLoopStart)
      playhead = mGrid.WrapBarForLoop(playhead);
   if (playhead >= 0 && playhead <= mNumBars)
   {
      float x = timeline.x + timeline.width * (float)playhead / mNumBars;
      ofSetColor(255, 80, 80, 230);
      ofLine(x, timeline.y - 2, x, timeline.y + timeline.height + 2);
   }
}

void Playlist::DrawEditor()
{
   ofRectangle timeline = TimelineRect();

   // Miniature lane overview (context only, not interactive).
   ofSetColor(255, 255, 255, 25);
   for (int bar = 0; bar <= mNumBars; bar += 4)
   {
      float x = timeline.x + timeline.width * bar / mNumBars;
      ofLine(x, timeline.y, x, timeline.y + timeline.height);
   }
   ofFill();
   for (const auto& clip : mGrid.GetClips())
   {
      if (mGrid.LaneOrder(clip.laneId) < 0)
         continue;
      ofRectangle rect = ClipRect(clip);
      ofColor color = IDrawableModule::GetColor(ClipTypeCategory(clip.type));
      color.a = (clip.id == mSelectedClipId) ? 220 : 80;
      ofSetColor(color);
      ofRect(rect.x, rect.y, rect.width, 6);
   }
   // Playhead tick.
   double playhead = mPlayheadBar;
   if (mLoopEnabled && playhead >= mLoopStart)
      playhead = mGrid.WrapBarForLoop(playhead);
   if (playhead >= 0 && playhead <= mNumBars)
   {
      float x = timeline.x + timeline.width * (float)playhead / mNumBars;
      ofSetColor(255, 80, 80, 230);
      ofLine(x, timeline.y - 2, x, timeline.y + timeline.height + 2);
   }

   const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
   if (clip == nullptr)
      return;

   ofRectangle editor = EditorRect();
   ofFill();
   ofSetColor(0, 0, 0, 90);
   ofRect(editor);

   if (clip->type == PlaylistClipType::Note)
      DrawNoteEditor(editor, *clip);
   else if (clip->type == PlaylistClipType::Automation)
      DrawAutomationEditor(editor, *clip);
   else if (clip->type == PlaylistClipType::Audio)
      DrawAudioPanel(editor, *clip);

   if (mCaptureArmed && (clip->type == PlaylistClipType::Note || clip->type == PlaylistClipType::Automation))
   {
      ofSetColor(255, 80, 80);
      DrawTextNormal("recording into selected clip...", editor.x + 4, editor.y + editor.height - 2);
   }
}

void Playlist::DrawNoteEditor(ofRectangle editor, const PlaylistClip& clip)
{
   float gridX = 0, gridY = 0, cellW = 0;
   int cols = 0, rows = 0;
   if (!EditorGridGeometry(gridX, gridY, cellW, cols, rows))
      return;
   // Piano keys on the left: black keys dark, C notes labeled.
   for (int row = 0; row < rows; ++row)
   {
      int pitch = EditorRowPitch(row);
      float ky = gridY + row * kEditorCellH;
      ofFill();
      if (IsBlackKey(pitch))
         ofSetColor(40, 40, 40, 255);
      else
         ofSetColor(210, 210, 210, 255);
      ofRect(editor.x, ky, kPianoKeysWidth, kEditorCellH);
      if (pitch % 12 == 0)
      {
         ofSetColor(30, 30, 30, 255);
         DrawTextNormal("C" + ofToString(pitch / 12 - 1), editor.x + 4, ky + 11);
      }
   }
   // Beat grid.
   for (int row = 0; row < rows; ++row)
   {
      for (int col = 0; col < cols; ++col)
      {
         float cx = gridX + col * cellW;
         float cy = gridY + row * kEditorCellH;
         ofNoFill();
         ofSetColor(255, 255, 255, (col % 4 == 0) ? 60 : 30);
         ofRect(cx, cy, cellW, kEditorCellH);
      }
   }
   // Notes as bars with their true lengths.
   ofFill();
   ofSetColor(120, 220, 255, 220);
   for (const auto& note : clip.notes)
   {
      int row = (rows - 1) - (note.pitch - (mEditOctave + 1) * 12);
      if (row < 0 || row >= rows || note.startBeats >= cols)
         continue;
      float noteWidth = cellW * (float)std::min(note.lengthBeats, (double)(cols)-note.startBeats);
      ofRect(gridX + (float)note.startBeats * cellW + 1, gridY + row * kEditorCellH + 1, noteWidth - 2, kEditorCellH - 2);
   }
   ofSetColor(255, 255, 255, 200);
   DrawTextNormal("octave " + ofToString(mEditOctave) + "  (tap: add/delete, drag: move/resize)", editor.x + 4, editor.y + 12);

   if (!clip.reference.empty() && TheSynth->FindModule(clip.reference) == nullptr)
   {
      ofSetColor(255, 120, 80);
      DrawTextNormal("missing source: " + clip.reference + " (playing captured notes)", editor.x + 4, editor.y + editor.height - 2);
   }
}

void Playlist::DrawAutomationEditor(ofRectangle editor, const PlaylistClip& clip)
{
   int cols = EditorCols();
   float cellW = editor.width / cols;
   for (int row = 0; row < kEditorRows; ++row)
   {
      for (int col = 0; col < cols; ++col)
      {
         float cx = editor.x + col * cellW;
         float cy = editor.y + 14 + row * kEditorCellH;
         ofNoFill();
         ofSetColor(255, 255, 255, 30);
         ofRect(cx, cy, cellW, kEditorCellH);
      }
   }
   ofSetColor(255, 255, 255, 200);
   DrawTextNormal("tap to set 0..1 (rec + learn slider captures live)", editor.x + 4, editor.y + 12);

   ofFill();
   ofSetColor(120, 255, 160, 220);
   if (clip.automation.size() == 1)
   {
      float px = editor.x + (float)clip.automation[0].timeBeats * cellW;
      float py = editor.y + 14 + (1.0f - clip.automation[0].value) * (kEditorRows * kEditorCellH);
      ofRect(px - 2, py - 2, 5, 5);
   }
   else
   {
      for (size_t i = 1; i < clip.automation.size(); ++i)
      {
         float x1 = editor.x + (float)clip.automation[i - 1].timeBeats * cellW;
         float y1 = editor.y + 14 + (1.0f - clip.automation[i - 1].value) * (kEditorRows * kEditorCellH);
         float x2 = editor.x + (float)clip.automation[i].timeBeats * cellW;
         float y2 = editor.y + 14 + (1.0f - clip.automation[i].value) * (kEditorRows * kEditorCellH);
         ofLine(x1, y1, x2, y2);
      }
      for (const auto& point : clip.automation)
      {
         float px = editor.x + (float)point.timeBeats * cellW;
         float py = editor.y + 14 + (1.0f - point.value) * (kEditorRows * kEditorCellH);
         ofRect(px - 2, py - 2, 5, 5);
      }
   }
}

void Playlist::DrawAudioPanel(ofRectangle editor, const PlaylistClip& clip)
{
   ofSetColor(255, 255, 255, 200);
   if (clip.samplePath.empty())
   {
      DrawTextNormal("no file (use load)", editor.x + 4, editor.y + 14);
   }
   else
   {
      DrawTextNormal(clip.samplePath, editor.x + 4, editor.y + 14);
      auto it = mAudioSamples.find(clip.id);
      if (it != mAudioSamples.end() && it->second != nullptr)
         DrawTextNormal(ofToString(it->second->LengthInSamples()) + " samples", editor.x + 4, editor.y + 30);
      else if (mMissingAudioPaths.find(clip.samplePath) != mMissingAudioPaths.end())
      {
         ofSetColor(255, 120, 80);
         DrawTextNormal("missing file (clip is silent)", editor.x + 4, editor.y + 30);
      }
      else
      {
         DrawTextNormal("loading...", editor.x + 4, editor.y + 30);
      }
   }
}

void Playlist::GetModuleDimensions(float& width, float& height)
{
   width = mWidth;
   if (mView == View::Timeline)
   {
      height = TimelineTop() + TimelineHeight() + kTimelineMargin;
   }
   else
   {
      height = EditorTop() + EditorRowCount() * kEditorCellH + 16 + kTimelineMargin;
      if (mCaptureArmed)
         height += 14;
   }
}

void Playlist::OnClicked(float x, float y, bool right)
{
   if (right)
      return;

   // The base implementation dispatches the tap to buttons, checkboxes,
   // and sliders. Without this call none of the controls would work.
   IDrawableModule::OnClicked(x, y, right);

   // If a control consumed the tap, don't run timeline/editor logic.
   if (TapHitsControl(x, y))
      return;

   if (mView == View::Editor)
   {
      if (!EditorRect().contains(x, y))
         return;
      if (IsNoteClipSelected())
      {
         // Taps on the piano keys do nothing; taps/drags on the grid edit.
         float gridX = 0, gridY = 0, cellW = 0;
         int cols = 0, rows = 0;
         if (EditorGridGeometry(gridX, gridY, cellW, cols, rows) && x >= gridX)
            PressEditorNote(x, y);
         mDragClipId = -1;
         mDragMode = DragMode::None;
         return;
      }
      else if (IsAutomationClipSelected())
      {
         ofRectangle editor = EditorRect();
         int cols = EditorCols();
         float cellW = editor.width / cols;
         int col = (int)std::floor((x - editor.x) / cellW);
         int row = (int)std::floor((y - editor.y - 14) / kEditorCellH);
         if (col >= 0 && col < cols && row >= 0 && row < kEditorRows)
            ToggleAutomationPoint(col, row);
         mDragClipId = -1;
         mDragMode = DragMode::None;
         return;
      }
      // Audio editor taps do nothing.
      mDragClipId = -1;
      mDragMode = DragMode::None;
      return;
   }

   mPressX = x;
   mPressY = y;
   mDragClipId = -1;
   mDragMode = DragMode::None;

   const PlaylistClip* hit = ClipAt(x, y);
   if (hit != nullptr)
   {
      mSelectedClipId = hit->id;
      mDragClipId = hit->id;
      mPressStartBar = hit->startBar;
      mPressLengthBars = hit->lengthBars;
      mPressLaneId = hit->laneId;
      ofRectangle rect = ClipRect(*hit);
      if (x >= rect.getMaxX() - kResizeZone)
         mDragMode = DragMode::Resize;
      else
         mDragMode = DragMode::Move;
      return;
   }

   int order = LaneAt(y);
   if (order >= 0 && order < mGrid.GetNumLanes() && TimelineRect().contains(x, y))
   {
      if (x < TimelineRect().x + kLabelWidth)
      {
         // Tap the lane label to mute/unmute: touch-first, no menus needed.
         int laneId = mGrid.GetLanes()[order].id;
         mGrid.SetLaneMuted(laneId, !mGrid.GetLanes()[order].muted);
         return;
      }
      // Tap-to-add uses the lane's own kind: touch-first, no modifier keys needed.
      double bar = PlaylistGrid::SnapBar(BarAt(x), 1.0);
      int id = mGrid.AddClip(mGrid.GetLanes()[order].kind, mGrid.GetLanes()[order].id, bar, 1.0);
      if (id >= 0)
      {
         mSelectedClipId = id;
         mDragClipId = id;
         mPressStartBar = bar;
         mPressLengthBars = 1.0;
         mPressLaneId = mGrid.GetLanes()[order].id;
         mDragMode = DragMode::Move;
      }
      return;
   }

   mSelectedClipId = -1;
}

bool Playlist::MouseMoved(float x, float y)
{
   // The base implementation drives slider drags and hovers.
   IDrawableModule::MouseMoved(x, y);

   if (mEditDragNote >= 0 && mView == View::Editor)
   {
      DragEditorNote(x, y);
      return true;
   }

   if (mDragClipId < 0 || mView != View::Timeline)
      return false;

   PlaylistClip* clip = mGrid.FindClipById(mDragClipId);
   if (clip == nullptr)
   {
      mDragClipId = -1;
      mDragMode = DragMode::None;
      return false;
   }

   ofRectangle timeline = TimelineRect();
   float pixelsPerBar = timeline.width / mNumBars;
   if (pixelsPerBar <= 0)
      return true;
   double barDelta = (x - mPressX) / pixelsPerBar;

   if (mDragMode == DragMode::Move)
   {
      int order = LaneAt(y);
      int laneId = mPressLaneId;
      if (order >= 0 && order < mGrid.GetNumLanes())
         laneId = mGrid.GetLanes()[order].id;
      mGrid.MoveClip(mDragClipId, mPressStartBar + barDelta, laneId);
   }
   else if (mDragMode == DragMode::Resize)
   {
      mGrid.ResizeClip(mDragClipId, mPressLengthBars + barDelta);
   }
   return true;
}

void Playlist::MouseReleased()
{
   // The base implementation releases buttons and sliders.
   IDrawableModule::MouseReleased();

   if (mEditDragNote >= 0)
      ReleaseEditorNote(mEditPressX, mEditPressY);

   mDragClipId = -1;
   mDragMode = DragMode::None;
}

void Playlist::ButtonClicked(ClickButton* button, double time)
{
   if (button == mResetButton)
   {
      TheTransport->Reset();
      return;
   }
   if (button == mLaneKindButton)
   {
      CycleLaneKind();
      return;
   }
   if (button == mDeleteButton)
   {
      if (mSelectedClipId >= 0)
      {
         auto existing = mAudioSamples.find(mSelectedClipId);
         if (existing != mAudioSamples.end())
         {
            delete existing->second;
            mAudioSamples.erase(existing);
         }
         mGrid.RemoveClip(mSelectedClipId);
         mSelectedClipId = -1;
         if (mView == View::Editor)
            SetView(View::Timeline);
      }
      return;
   }
   if (button == mDuplicateButton)
   {
      const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
      if (clip != nullptr)
      {
         int id = mGrid.DuplicateClip(clip->id, clip->startBar + clip->lengthBars);
         if (id >= 0)
            mSelectedClipId = id;
      }
      return;
   }
   if (button == mEditButton)
   {
      if (IsClipSelected())
         SetView(View::Editor);
      return;
   }
   if (button == mBackButton)
   {
      SetView(View::Timeline);
      return;
   }
   if (button == mLaneAddButton)
   {
      mGrid.AddLane(std::string(KindName(mLaneKind)) + " " + ofToString(mGrid.GetNumLanes() + 1), mLaneKind);
      SyncLaneOutputs();
      return;
   }
   if (button == mLaneRemoveButton)
   {
      int laneId = -1;
      const PlaylistClip* clip = mGrid.FindClipById(mSelectedClipId);
      if (clip != nullptr)
         laneId = clip->laneId;
      else if (mGrid.GetNumLanes() > 0)
         laneId = mGrid.GetLanes().back().id;
      if (laneId >= 0 && mGrid.GetNumLanes() > 1)
      {
         // Drop loaded samples for the lane's clips before they are deleted.
         for (const auto* doomed : mGrid.GetClipsOnLane(laneId))
         {
            auto existing = mAudioSamples.find(doomed->id);
            if (existing != mAudioSamples.end())
            {
               delete existing->second;
               mAudioSamples.erase(existing);
            }
         }
         mGrid.RemoveLane(laneId);
         SyncLaneOutputs();
         if (mGrid.FindClipById(mSelectedClipId) == nullptr)
            mSelectedClipId = -1;
      }
      return;
   }
   if (button == mLinkButton)
   {
      PlaylistClip* clip = SelectedClip();
      if (clip == nullptr)
         return;
      if (clip->type == PlaylistClipType::Audio)
      {
         LoadAudioFileForSelectedClip();
         return;
      }
      std::vector<std::string> names;
      if (clip->type == PlaylistClipType::Note)
         names = TheSynth->GetModuleNames<NoteCanvas*>();
      else if (clip->type == PlaylistClipType::Automation)
      {
         std::vector<std::string> recorders = TheSynth->GetModuleNames<ControlRecorder*>();
         std::vector<std::string> lfos = TheSynth->GetModuleNames<LFO*>();
         names.insert(names.end(), recorders.begin(), recorders.end());
         names.insert(names.end(), lfos.begin(), lfos.end());
      }
      else
      {
         return;
      }
      if (names.empty())
      {
         clip->reference.clear();
         return;
      }
      auto it = std::find(names.begin(), names.end(), clip->reference);
      if (it == names.end() || ++it == names.end())
         clip->reference = names.front();
      else
         clip->reference = *it;
      return;
   }
   if (button == mOctDownButton)
   {
      mEditOctave = std::max(0, mEditOctave - 1);
      return;
   }
   if (button == mOctUpButton)
   {
      mEditOctave = std::min(7, mEditOctave + 1);
      return;
   }
   if (button == mLoadAudioButton)
   {
      LoadAudioFileForSelectedClip();
      return;
   }
}

void Playlist::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mLoopCheckbox)
   {
      mGrid.SetLoop(mLoopEnabled, mLoopStart, mLoopEnd);
      SyncLoopToTransport(time);
   }
}

void Playlist::FloatSliderUpdated(FloatSlider* slider, float oldVal, double time)
{
   if (slider == mPositionSlider)
      TheTransport->SetMeasureTime(mPlayheadBar);
}

void Playlist::IntSliderUpdated(IntSlider* slider, int oldVal, double time)
{
   if (slider == mLoopStartSlider || slider == mLoopEndSlider)
   {
      if (slider == mLoopStartSlider)
      {
         mLoopStart = MIN(mLoopStart, mNumBars - 1);
         mLoopEnd = MAX(mLoopEnd, mLoopStart + 1);
      }
      if (slider == mLoopEndSlider)
      {
         mLoopEnd = MAX(mLoopEnd, 1);
         mLoopStart = MIN(mLoopStart, mLoopEnd - 1);
      }
      mGrid.SetLoop(mLoopEnabled, mLoopStart, mLoopEnd);
      if (mLoopEnabled)
         SyncLoopToTransport(time);
   }
}

void Playlist::SyncLoopToTransport(double time)
{
   (void)time;
   if (mLoopEnabled)
      TheTransport->SetLoop(mLoopStart, mLoopEnd);
   else
      TheTransport->ClearLoop();
}

void Playlist::SaveState(FileStreamOut& out)
{
   out << GetModuleSaveStateRev();

   IDrawableModule::SaveState(out);

   out << mLoopEnabled;
   out << mLoopStart;
   out << mLoopEnd;
   out << mNumBars;
   out << mGrid.ToText();

   // Explicit cable persistence (base class saving is suppressed so the
   // dynamic lane cable count stays aligned with the grid).
   // One output per lane (matching its kind), in lane order.
   out << (int)mGrid.GetNumLanes();
   for (const auto& lane : mGrid.GetLanes())
   {
      PatchCableSource* cable = LaneOutputCable(lane);
      if (cable != nullptr)
         cable->SaveState(out);
      else
      {
         PatchCableSource dummy(this, kConnectionType_Special);
         dummy.SaveState(out); //no output for this lane kind; keep the slot aligned
      }
   }
}

void Playlist::LoadState(FileStreamIn& in, int rev)
{
   IDrawableModule::LoadState(in, rev);

   if (ModularSynth::sLoadingFileSaveStateRev < 423)
      in >> rev;
   LoadStateValidate(rev <= GetModuleSaveStateRev());

   in >> mLoopEnabled;
   in >> mLoopStart;
   in >> mLoopEnd;
   in >> mNumBars;
   std::string gridText;
   in >> gridText;
   if (!mGrid.FromText(gridText))
   {
      mGrid = PlaylistGrid();
      mGrid.SetNumBars(mNumBars);
      mGrid.SetLoop(mLoopEnabled, mLoopStart, mLoopEnd);
      mGrid.AddLane("note", PlaylistClipType::Note);
      mGrid.AddLane("auto", PlaylistClipType::Automation);
      mGrid.AddLane("audio", PlaylistClipType::Audio);
   }
   SyncLaneOutputs();

   if (rev >= 7)
   {
      // Current format: one output per lane (matching its kind).
      int numLanes = 0;
      in >> numLanes;
      PatchCableSource* dummy = nullptr;
      for (int i = 0; i < numLanes; ++i)
      {
         PatchCableSource* cable = nullptr;
         if (i < mGrid.GetNumLanes())
            cable = LaneOutputCable(mGrid.GetLanes()[i]);
         if (cable != nullptr)
            cable->LoadState(in);
         else
         {
            if (dummy == nullptr)
               dummy = new PatchCableSource(this, kConnectionType_Special);
            dummy->LoadState(in);
         }
      }
   }
   else if (rev == 6)
   {
      // Three sections in lane order: note, automation, audio outputs.
      // Each section maps to lanes of the matching kind.
      int numLanes = 0;
      in >> numLanes;
      PatchCableSource* dummy = nullptr;
      auto loadKindInto = [&](PlaylistClipType kind)
      {
         for (int i = 0; i < numLanes; ++i)
         {
            const PlaylistLane* lane = (i < mGrid.GetNumLanes()) ? &mGrid.GetLanes()[i] : nullptr;
            PatchCableSource* cable = (lane != nullptr && lane->kind == kind) ? LaneOutputCable(*lane) : nullptr;
            if (cable != nullptr)
               cable->LoadState(in);
            else
            {
               if (dummy == nullptr)
                  dummy = new PatchCableSource(this, kConnectionType_Special);
               dummy->LoadState(in);
            }
         }
      };
      loadKindInto(PlaylistClipType::Note);
      loadKindInto(PlaylistClipType::Automation);
      loadKindInto(PlaylistClipType::Audio);
   }
   else if (rev == 5)
   {
      // Per-lane note + automation outputs (by lane order), one shared
      // audio output. Note/automation sections map to lanes of the
      // matching kind; the shared audio output fans out to every audio
      // lane, preserving playback.
      PatchCableSource* dummy = nullptr;
      for (const auto& lane : mGrid.GetLanes())
      {
         PatchCableSource* cable = (lane.kind == PlaylistClipType::Note) ? LaneOutputCable(lane) : nullptr;
         if (cable != nullptr)
            cable->LoadState(in);
         else
         {
            if (dummy == nullptr)
               dummy = new PatchCableSource(this, kConnectionType_Special);
            dummy->LoadState(in);
         }
      }
      int numOldCables = 0;
      in >> numOldCables;
      for (int i = 0; i < numOldCables; ++i)
      {
         const PlaylistLane* lane = (i < mGrid.GetNumLanes()) ? &mGrid.GetLanes()[i] : nullptr;
         PatchCableSource* cable = (lane != nullptr && lane->kind == PlaylistClipType::Automation) ? LaneOutputCable(*lane) : nullptr;
         if (cable != nullptr)
            cable->LoadState(in);
         else
         {
            if (dummy == nullptr)
               dummy = new PatchCableSource(this, kConnectionType_Special);
            dummy->LoadState(in);
         }
      }
      const PlaylistLane* firstAudio = nullptr;
      for (const auto& lane : mGrid.GetLanes())
      {
         if (lane.kind == PlaylistClipType::Audio)
         {
            firstAudio = &lane;
            break;
         }
      }
      if (firstAudio != nullptr)
      {
         PatchCableSource* dest = LaneOutputCable(*firstAudio);
         if (dest != nullptr)
         {
            dest->LoadState(in);
            FanOutCable(dest, PlaylistClipType::Audio);
         }
         else
         {
            PatchCableSource skipped(this, kConnectionType_Special);
            skipped.LoadState(in);
         }
      }
      else
      {
         // No audio lanes: parse without creating anything.
         bool wasLoadingPreset = PatchCableSource::sIsLoadingModulePreset;
         PatchCableSource::sIsLoadingModulePreset = true;
         PatchCableSource skipped(this, kConnectionType_Special);
         skipped.LoadState(in);
         PatchCableSource::sIsLoadingModulePreset = wasLoadingPreset;
      }
   }
   else if (rev == 4)
   {
      // One shared note output, per-track automation outputs, one shared
      // audio output. The shared outputs fan out to lanes of the matching
      // kind; automation sections map by lane order to automation lanes.
      PatchCableSource* dummy = nullptr;
      auto discard = [&]()
      {
         if (dummy == nullptr)
            dummy = new PatchCableSource(this, kConnectionType_Special);
         dummy->LoadState(in);
      };
      const PlaylistLane* firstNote = nullptr;
      for (const auto& lane : mGrid.GetLanes())
      {
         if (lane.kind == PlaylistClipType::Note)
         {
            firstNote = &lane;
            break;
         }
      }
      if (firstNote != nullptr)
         LaneOutputCable(*firstNote)->LoadState(in);
      else
         discard();
      if (firstNote != nullptr)
         FanOutCable(LaneOutputCable(*firstNote), PlaylistClipType::Note);
      int numOldCables = 0;
      in >> numOldCables;
      for (int i = 0; i < numOldCables; ++i)
      {
         const PlaylistLane* lane = (i < mGrid.GetNumLanes()) ? &mGrid.GetLanes()[i] : nullptr;
         PatchCableSource* cable = (lane != nullptr && lane->kind == PlaylistClipType::Automation) ? LaneOutputCable(*lane) : nullptr;
         if (cable != nullptr)
            cable->LoadState(in);
         else
            discard();
      }
      const PlaylistLane* firstAudio = nullptr;
      for (const auto& lane : mGrid.GetLanes())
      {
         if (lane.kind == PlaylistClipType::Audio)
         {
            firstAudio = &lane;
            break;
         }
      }
      if (firstAudio != nullptr)
      {
         PatchCableSource* dest = LaneOutputCable(*firstAudio);
         dest->LoadState(in);
         FanOutCable(dest, PlaylistClipType::Audio);
      }
      else
         discard();
   }
   else if (rev >= 2)
   {
      // Pre-rebuild format: note, per-track automation outputs, audio.
      // Clips migrate via the grid blob; patches need re-patching, so the
      // old cable sections are parsed without creating anything.
      bool wasLoadingPreset = PatchCableSource::sIsLoadingModulePreset;
      PatchCableSource::sIsLoadingModulePreset = true;
      PatchCableSource dummy(this, kConnectionType_Special);
      dummy.LoadState(in);
      int numOldCables = 0;
      in >> numOldCables;
      for (int i = 0; i < numOldCables; ++i)
         dummy.LoadState(in);
      if (rev >= 3)
         dummy.LoadState(in);
      PatchCableSource::sIsLoadingModulePreset = wasLoadingPreset;
   }
   // rev 0/1 saves predate explicit cables: the base class assigns the old
   // shared note output to the first lane's note cable; others stay unpatched.
   ClearAudioSamples();
   mLaneKind = PlaylistClipType::Note;
   mLaneKindButton->SetLabel("lane:note");
   mSelectedClipId = -1;
   mDragClipId = -1;
   mDragMode = DragMode::None;
   mPendingOffs.clear();
   mCaptureArmed = false;
   mLaneNameSyncId = -2;
   mLaneNameEdit.clear();
   mLastWindowEnd = 0;
   SetView(View::Timeline);
}

void Playlist::LoadLayout(const ofxJSONElement& moduleInfo)
{
   SetUpFromSaveData();
}

void Playlist::SetUpFromSaveData()
{
}

void Playlist::SaveLayout(ofxJSONElement& moduleInfo)
{
}
