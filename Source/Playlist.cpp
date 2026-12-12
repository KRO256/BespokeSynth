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
//  Stage 2: timeline display, transport sync, and touch-friendly clip
//  add/move/resize/delete/duplicate. All edits snap to a one-bar grid.
//  No right-click, hover, or keyboard shortcuts are required.
//

#include "Playlist.h"
#include "ModularSynth.h"
#include "SynthGlobals.h"
#include "ofxJSONElement.h"

static const float kTimelineMargin = 6;
static const float kTrackHeight = 30;
static const float kTrackGap = 4;
static const float kResizeZone = 10; //touch-friendly edge handle width
static const int kDefaultNumTracks = 4;

static PlaylistClipType DefaultTrackKind(int trackIndex)
{
   switch (trackIndex % kDefaultNumTracks)
   {
      case 1:
         return PlaylistClipType::Automation;
      case 2:
         return PlaylistClipType::Snapshot;
      case 3:
         return PlaylistClipType::Audio;
      case 0:
      default:
         return PlaylistClipType::Note;
   }
}

static const char* ClipTypeName(PlaylistClipType type)
{
   switch (type)
   {
      case PlaylistClipType::Snapshot:
         return "snapshot";
      case PlaylistClipType::Audio:
         return "audio";
      case PlaylistClipType::Automation:
         return "auto";
      case PlaylistClipType::Note:
      default:
         return "note";
   }
}

static ModuleCategory ClipTypeCategory(PlaylistClipType type)
{
   switch (type)
   {
      case PlaylistClipType::Audio:
         return kModuleCategory_Audio;
      case PlaylistClipType::Automation:
         return kModuleCategory_Modulator;
      case PlaylistClipType::Snapshot:
         return kModuleCategory_Other;
      case PlaylistClipType::Note:
      default:
         return kModuleCategory_Note;
   }
}

Playlist::Playlist()
: IDrawableModule(400, 0)
{
   mGrid.SetNumBars(mNumBars);
   // Fresh modules start with one track per clip kind. Saved modules
   // overwrite the grid from their blob in LoadState.
   for (int i = 0; i < kDefaultNumTracks; ++i)
      mGrid.AddTrack(DefaultTrackKind(i), ClipTypeName(DefaultTrackKind(i)));
}

Playlist::~Playlist()
{
   if (mTransportListenerInfo != nullptr)
      TheTransport->RemoveListener(this);
}

void Playlist::CreateUIControls()
{
   IDrawableModule::CreateUIControls();
   mPositionSlider = new FloatSlider(this, "position", 3, 3, mWidth - 6, 15, &mPlayheadBar, 0, mNumBars);
   mResetButton = new ClickButton(this, "reset", -1, -1);
   mLoopCheckbox = new Checkbox(this, "loop", -1, -1, &mLoopEnabled);
   mLoopStartSlider = new IntSlider(this, "loop start", -1, -1, mWidth - 6, 15, &mLoopStart, 0, mNumBars);
   mLoopEndSlider = new IntSlider(this, "loop end", -1, -1, mWidth - 6, 15, &mLoopEnd, 0, mNumBars);
   mDeleteButton = new ClickButton(this, "delete clip", -1, -1);
   mDuplicateButton = new ClickButton(this, "duplicate", -1, -1);

   mResetButton->PositionTo(mPositionSlider, kAnchor_Right);
   mLoopCheckbox->PositionTo(mResetButton, kAnchor_Right_Padded);
   mDeleteButton->PositionTo(mLoopCheckbox, kAnchor_Right_Padded);
   mDuplicateButton->PositionTo(mDeleteButton, kAnchor_Right_Padded);
   mLoopStartSlider->PositionTo(mPositionSlider, kAnchor_Below);
   mLoopEndSlider->PositionTo(mLoopStartSlider, kAnchor_Below);

   mLoopStartSlider->SetShowing(mLoopEnabled);
   mLoopEndSlider->SetShowing(mLoopEnabled);
}

void Playlist::Init()
{
   IDrawableModule::Init();
   mTransportListenerInfo = TheTransport->AddListener(this, kInterval_4n, OffsetInfo(0, true), false);
}

void Playlist::OnTimeEvent(double time)
{
   // Audio-thread-adjacent callback: store values only, no allocation.
   mPlayheadBar = TheTransport->GetMeasureTime(time);
}

float Playlist::TimelineTop() const
{
   return (mLoopEnabled ? 74 : 40) + 8;
}

ofRectangle Playlist::TimelineRect()
{
   float w, h;
   GetModuleDimensions(w, h);
   return ofRectangle(kTimelineMargin, TimelineTop(), w - kTimelineMargin * 2, h - TimelineTop() - kTimelineMargin);
}

ofRectangle Playlist::ClipRect(const PlaylistClip& clip)
{
   ofRectangle timeline = TimelineRect();
   float pixelsPerBar = timeline.width / mNumBars;
   float x = timeline.x + (float)clip.startBar * pixelsPerBar;
   float width = MAX((float)clip.lengthBars * pixelsPerBar, kResizeZone + 4);
   float y = timeline.y + clip.trackIndex * (kTrackHeight + kTrackGap);
   return ofRectangle(x, y, width, kTrackHeight);
}

int Playlist::TrackAt(float y)
{
   ofRectangle timeline = TimelineRect();
   for (int i = 0; i < mGrid.GetNumTracks(); ++i)
   {
      float rowTop = timeline.y + i * (kTrackHeight + kTrackGap);
      if (y >= rowTop && y < rowTop + kTrackHeight)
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
      if (ClipRect(clip).contains(x, y))
         return &clip;
   }
   return nullptr;
}

void Playlist::DrawModule()
{
   if (Minimized())
      return;

   mPlayheadBar = TheTransport->GetMeasureTime(gTime);

   mPositionSlider->SetExtents(0, mNumBars);
   mLoopStartSlider->SetExtents(0, mNumBars);
   mLoopEndSlider->SetExtents(0, mNumBars);

   mPositionSlider->Draw();
   mResetButton->Draw();
   mLoopCheckbox->Draw();
   mDeleteButton->Draw();
   mDuplicateButton->Draw();
   mLoopStartSlider->Draw();
   mLoopEndSlider->Draw();

   ofRectangle timeline = TimelineRect();

   // Loop range shading.
   if (mLoopEnabled)
   {
      float pixelsPerBar = timeline.width / mNumBars;
      ofFill();
      ofSetColor(255, 255, 255, 20);
      ofRect(timeline.x + mLoopStart * pixelsPerBar, timeline.y, (mLoopEnd - mLoopStart) * pixelsPerBar, timeline.height);
   }

   // Track rows, bar lines, and labels.
   for (int track = 0; track < mGrid.GetNumTracks(); ++track)
   {
      float rowTop = timeline.y + track * (kTrackHeight + kTrackGap);
      ofFill();
      ofSetColor(0, 0, 0, 90);
      ofRect(timeline.x, rowTop, timeline.width, kTrackHeight);
      ofNoFill();
      ofSetColor(255, 255, 255, 40);
      ofRect(timeline.x, rowTop, timeline.width, kTrackHeight);

      if (track < (int)mGrid.GetTracks().size())
         DrawTextNormal(mGrid.GetTracks()[track].name, timeline.x + 4, rowTop + 12);
   }
   ofSetColor(255, 255, 255, 25);
   for (int bar = 0; bar <= mNumBars; bar += 4)
   {
      float x = timeline.x + timeline.width * bar / mNumBars;
      ofLine(x, timeline.y, x, timeline.y + timeline.height);
   }

   // Clips.
   for (const auto& clip : mGrid.GetClips())
   {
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
      DrawTextNormal(ClipTypeName(clip.type), rect.x + 4, rect.y + 12);
   }

   // Playhead.
   double playhead = mPlayheadBar;
   if (mLoopEnabled)
      playhead = mGrid.WrapBarForLoop(playhead);
   if (playhead >= 0 && playhead <= mNumBars)
   {
      float x = timeline.x + timeline.width * (float)playhead / mNumBars;
      ofSetColor(255, 80, 80, 230);
      ofLine(x, timeline.y - 2, x, timeline.y + timeline.height + 2);
   }
}

void Playlist::GetModuleDimensions(float& width, float& height)
{
   width = mWidth;
   height = TimelineTop() + mGrid.GetNumTracks() * (kTrackHeight + kTrackGap) + kTimelineMargin;
}

void Playlist::OnClicked(float x, float y, bool right)
{
   if (right)
      return;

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
      mPressTrack = hit->trackIndex;
      ofRectangle rect = ClipRect(*hit);
      if (x >= rect.getMaxX() - kResizeZone)
         mDragMode = DragMode::Resize;
      else
         mDragMode = DragMode::Move;
      return;
   }

   int track = TrackAt(y);
   if (track >= 0 && TimelineRect().contains(x, y))
   {
      // Tap-to-add: touch-first, no modifier keys needed.
      PlaylistClipType kind = PlaylistClipType::Note;
      if (track < (int)mGrid.GetTracks().size())
         kind = mGrid.GetTracks()[track].kind;
      double bar = PlaylistGrid::SnapBar(BarAt(x), 1.0);
      int id = mGrid.AddClip(kind, track, bar, 1.0);
      if (id >= 0)
      {
         mSelectedClipId = id;
         mDragClipId = id;
         mPressStartBar = bar;
         mPressLengthBars = 1.0;
         mPressTrack = track;
         mDragMode = DragMode::Move;
      }
   }
   else
   {
      mSelectedClipId = -1;
   }
}

bool Playlist::MouseMoved(float x, float y)
{
   if (mDragClipId < 0)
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
      int track = TrackAt(y);
      mGrid.MoveClip(mDragClipId, mPressStartBar + barDelta, track >= 0 ? track : mPressTrack);
   }
   else if (mDragMode == DragMode::Resize)
   {
      mGrid.ResizeClip(mDragClipId, mPressLengthBars + barDelta);
   }
   return true;
}

void Playlist::MouseReleased()
{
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
   if (button == mDeleteButton)
   {
      if (mSelectedClipId >= 0)
      {
         mGrid.RemoveClip(mSelectedClipId);
         mSelectedClipId = -1;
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
}

void Playlist::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mLoopCheckbox)
   {
      mGrid.SetLoop(mLoopEnabled, mLoopStart, mLoopEnd);
      mLoopStartSlider->SetShowing(mLoopEnabled);
      mLoopEndSlider->SetShowing(mLoopEnabled);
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
}

void Playlist::LoadState(FileStreamIn& in, int rev)
{
   IDrawableModule::LoadState(in, rev);

   if (ModularSynth::sLoadingFileSaveStateRev < 423)
      in >> rev;
   LoadStateValidate(rev <= GetModuleSaveStateRev());

   if (rev < 1)
   {
      // Rev 0 had no timeline selection or drag state; nothing extra to read.
   }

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
   }
   mSelectedClipId = -1;
   mDragClipId = -1;
   mDragMode = DragMode::None;
   mLoopStartSlider->SetShowing(mLoopEnabled);
   mLoopEndSlider->SetShowing(mLoopEnabled);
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
