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
//  Playlist.h
//  Bespoke
//
//  FL-studio-style clip timeline synced to the Transport.
//  Stage 1: spawnable module with transport readout, loop range UI,
//  and save/restore of the underlying PlaylistGrid.
//

#pragma once

#include "IDrawableModule.h"
#include "PlaylistClips.h"
#include "Transport.h"
#include "Checkbox.h"
#include "ClickButton.h"
#include "Slider.h"
#include "INoteSource.h"
#include "INoteReceiver.h"
#include "IAudioPoller.h"
#include "IAudioSource.h"
#include "PatchCableSource.h"
#include "readerwriterqueue.h"

#include <map>
#include <set>

class Sample;

class Playlist : public IDrawableModule, public INoteSource, public INoteReceiver, public IAudioSource, public ITimeListener, public IAudioPoller, public IButtonListener, public IFloatSliderListener, public IIntSliderListener
{
public:
   Playlist();
   ~Playlist();
   static IDrawableModule* Create() { return new Playlist(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return false; }

   void CreateUIControls() override;
   void Init() override;

   //IAudioSource
   void Process(double time) override;
   int GetNumTargets() override { return (int)GetPatchCableSources().size(); }
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //INoteReceiver (reference capture input)
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override
   {
      // intentionally ignored; only notes are captured (NoteCanvas precedent)
   }

   //ITimeListener
   void OnTimeEvent(double time) override;

   //IAudioPoller (note clip scheduling)
   void OnTransportAdvanced(float amount) override;

   void ButtonClicked(ClickButton* button, double time) override;
   void CheckboxUpdated(Checkbox* checkbox, double time) override;
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override;
   void IntSliderUpdated(IntSlider* slider, int oldVal, double time) override;

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveLayout(ofxJSONElement& moduleInfo) override;

   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   int GetModuleSaveStateRev() const override { return 3; }

   bool ShouldSuppressAutomaticOutputCable() override { return true; }
   bool ShouldSavePatchCableSources() const override { return false; }

   bool IsEnabled() const override { return true; }

protected:
   void Poll() override;
   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;
   void MouseReleased() override;

private:
   enum class DragMode
   {
      None,
      Move,
      Resize
   };

   //IDrawableModule
   void DrawModule() override;
   void GetModuleDimensions(float& width, float& height) override;

   void SyncLoopToTransport(double time);
   float TimelineTop() const;
   float TimelineHeight() const;
   ofRectangle TimelineRect();
   ofRectangle ClipRect(const PlaylistClip& clip);
   int TrackAt(float y);
   double BarAt(float x);
   const PlaylistClip* ClipAt(float x, float y);
   bool IsNoteClipSelected() const;
   bool IsSnapshotClipSelected() const;
   bool IsAutomationClipSelected() const;
   bool IsAudioClipSelected() const;
   PlaylistClip* SelectedClip();
   int AudioCableIndex() const { return 1 + (int)mAutomationCables.size(); }
   void SyncAutomationCables();
   int CountAutomationTracks() const;
   int AutomationTrackGridIndex(int automationTrack) const;
   void LayoutControls();
   float ControlsBottom() const;
   float EditorTop() const;
   ofRectangle EditorRect();
   int EditorCols() const;
   double BeatsPerBar() const;
   void ToggleEditorNote(int col, int row);
   void ToggleAutomationPoint(int col, int row);
   void LoadAudioFileForSelectedClip();
   void EnsureAudioLoaded();
   void ClearAudioSamples();
   void DrainCaptureQueue();
   void RecordCapturedNote(const NoteMessage& note);
   void CaptureAutomation();
   void ScheduleNoteClips(double windowStart, double windowEnd);
   void OutputAutomation(double bar, double time);
   void FlushPendingOffs(double time);
   void SyncSnapshotEditor();
   void TriggerSnapshotClips();
   void FireSnapshotClip(const PlaylistClip& clip);

   PlaylistGrid mGrid;
   TransportListenerInfo* mTransportListenerInfo{ nullptr };
   float mPlayheadBar{ 0 };

   bool mLoopEnabled{ false };
   int mLoopStart{ 0 };
   int mLoopEnd{ 8 };
   int mNumBars{ 32 };

   FloatSlider* mPositionSlider{ nullptr };
   Checkbox* mLoopCheckbox{ nullptr };
   IntSlider* mLoopStartSlider{ nullptr };
   IntSlider* mLoopEndSlider{ nullptr };
   ClickButton* mResetButton{ nullptr };
   ClickButton* mDeleteButton{ nullptr };
   ClickButton* mDuplicateButton{ nullptr };
   ClickButton* mLinkButton{ nullptr };
   ClickButton* mOctDownButton{ nullptr };
   ClickButton* mOctUpButton{ nullptr };
   Checkbox* mCaptureCheckbox{ nullptr };
   IntSlider* mSnapshotIndexSlider{ nullptr };
   FloatSlider* mLearnSlider{ nullptr };
   float mLearnValue{ 0 };
   int mSnapshotIndexEdit{ 0 };
   int mSnapshotSyncClipId{ -2 };
   bool mCaptureArmed{ false };
   bool mAudioPollerAdded{ false };
   int mEditOctave{ 4 };

   PatchCableSource* mNoteCable{ nullptr };
   std::vector<PatchCableSource*> mAutomationCables;
   PatchCableSource* mAudioCable{ nullptr };
   std::map<int, Sample*> mAudioSamples;
   std::set<std::string> mMissingAudioPaths;
   double mLastAudioPreStart{ 0 };
   ClickButton* mLoadAudioButton{ nullptr };
   moodycamel::ReaderWriterQueue<NoteMessage> mCaptureQueue{ 256 };

   struct PendingNoteOff
   {
      int pitch{ 60 };
      double endBar{ 0 };
   };
   std::vector<PendingNoteOff> mPendingOffs;
   double mLastWindowEnd{ 0 };
   double mLastPollBar{ 0 };
   bool mFirstPollDone{ false };

   int mSelectedClipId{ -1 };
   int mDragClipId{ -1 };
   DragMode mDragMode{ DragMode::None };
   float mPressX{ 0 };
   float mPressY{ 0 };
   double mPressStartBar{ 0 };
   double mPressLengthBars{ 1 };
   int mPressTrack{ 0 };
};
