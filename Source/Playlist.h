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
//  Lanes are untyped: any clip kind can be freely placed on any lane,
//  and overlapping clips merge at playback.
//

#pragma once

#include "IDrawableModule.h"
#include "PlaylistClips.h"
#include "Transport.h"
#include "Checkbox.h"
#include "ClickButton.h"
#include "Slider.h"
#include "TextEntry.h"
#include "INoteSource.h"
#include "INoteReceiver.h"
#include "IAudioPoller.h"
#include "IAudioSource.h"
#include "PatchCableSource.h"
#include "readerwriterqueue.h"

#include <map>
#include <set>

class Sample;

class Playlist : public IDrawableModule, public INoteSource, public INoteReceiver, public IAudioSource, public ITimeListener, public IAudioPoller, public IButtonListener, public IFloatSliderListener, public IIntSliderListener, public ITextEntryListener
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
   void TextEntryComplete(TextEntry* entry) override;

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveLayout(ofxJSONElement& moduleInfo) override;

   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   int GetModuleSaveStateRev() const override { return 7; }

   bool ShouldSuppressAutomaticOutputCable() override { return true; }
   bool ShouldSavePatchCableSources() const override { return false; }

   bool IsEnabled() const override { return true; }

protected:
   void Poll() override;
   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;
   void MouseReleased() override;

private:
   enum class View
   {
      Timeline,
      Editor
   };

   enum class DragMode
   {
      None,
      Move,
      Resize
   };

   //IDrawableModule
   void DrawModule() override;
   void GetModuleDimensions(float& width, float& height) override;
   void DrawTimeline();
   void DrawEditor();
   void DrawNoteEditor(ofRectangle editor, const PlaylistClip& clip);
   void DrawAutomationEditor(ofRectangle editor, const PlaylistClip& clip);
   void DrawAudioPanel(ofRectangle editor, const PlaylistClip& clip);

   void SyncLoopToTransport(double time);
   bool TapHitsControl(float x, float y);
   void SetView(View view);
   float ControlsBottom() const;
   float TimelineTop() const;
   float TimelineHeight() const;
   ofRectangle TimelineRect();
   ofRectangle ClipRect(const PlaylistClip& clip);
   int LaneAt(float y);
   double BarAt(float x);
   const PlaylistClip* ClipAt(float x, float y);
   int LaneOrderOf(const PlaylistClip& clip) const;
   bool IsClipSelected() const;
   bool IsNoteClipSelected() const;
   bool IsAutomationClipSelected() const;
   bool IsAudioClipSelected() const;
   PlaylistClip* SelectedClip();
   void SyncLaneOutputs();
   PatchCableSource* LaneOutputCable(const PlaylistLane& lane);
   void FanOutCable(PatchCableSource* source, PlaylistClipType kind);
   void LayoutControls();
   float EditorTop() const;
   ofRectangle EditorRect();
   int EditorCols() const;
   int EditorRowCount() const;
   double BeatsPerBar() const;
   const char* KindName(PlaylistClipType type) const;
   void CycleLaneKind();
   void ToggleAutomationPoint(int col, int row);
   int EditorRowPitch(int row) const;
   bool EditorGridGeometry(float& gridX, float& gridY, float& cellW, int& cols, int& rows) const;
   ofRectangle EditorNoteRect(const PlaylistNoteEvent& note, float gridX, float gridY, float cellW) const;
   int FindEditorNote(float x, float y, bool& outRightEdge) const;
   void PressEditorNote(float x, float y);
   void DragEditorNote(float x, float y);
   void ReleaseEditorNote(float x, float y);
   void SyncLaneNameEntry();
   void LoadAudioFileForSelectedClip();
   void EnsureAudioLoaded();
   void ClearAudioSamples();
   void DrainCaptureQueue();
   void RecordCapturedNote(const NoteMessage& note);
   void CaptureAutomation();
   void ScheduleNoteClips(double windowStart, double windowEnd);
   void OutputAutomation(double bar, double time);
   void FlushPendingOffs(double time);

   PlaylistGrid mGrid;
   TransportListenerInfo* mTransportListenerInfo{ nullptr };
   float mPlayheadBar{ 0 };

   bool mLoopEnabled{ false };
   int mLoopStart{ 0 };
   int mLoopEnd{ 8 };
   int mNumBars{ 32 };

   View mView{ View::Timeline };
   PlaylistClipType mLaneKind{ PlaylistClipType::Note };

   FloatSlider* mPositionSlider{ nullptr };
   ClickButton* mResetButton{ nullptr };
   Checkbox* mLoopCheckbox{ nullptr };
   ClickButton* mLaneKindButton{ nullptr };
   ClickButton* mDeleteButton{ nullptr };
   ClickButton* mDuplicateButton{ nullptr };
   ClickButton* mEditButton{ nullptr };
   ClickButton* mBackButton{ nullptr };
   ClickButton* mLaneAddButton{ nullptr };
   ClickButton* mLaneRemoveButton{ nullptr };
   ClickButton* mLinkButton{ nullptr };
   Checkbox* mCaptureCheckbox{ nullptr };
   bool mCaptureArmed{ false };
   ClickButton* mOctDownButton{ nullptr };
   ClickButton* mOctUpButton{ nullptr };
   int mEditOctave{ 4 };
   FloatSlider* mLearnSlider{ nullptr };
   float mLearnValue{ 0 };
   ClickButton* mLoadAudioButton{ nullptr };
   IntSlider* mLoopStartSlider{ nullptr };
   IntSlider* mLoopEndSlider{ nullptr };

   int mSelectedClipId{ -1 };
   int mDragClipId{ -1 };
   DragMode mDragMode{ DragMode::None };
   float mPressX{ 0 };
   float mPressY{ 0 };
   double mPressStartBar{ 0 };
   double mPressLengthBars{ 1 };
   int mPressLaneId{ -1 };
   // Piano-roll editor drag state (indices into the selected clip's notes).
   int mEditDragNote{ -1 };
   bool mEditDragResize{ false };
   bool mEditFreshNote{ false };
   float mEditPressX{ 0 };
   float mEditPressY{ 0 };
   bool mEditMoved{ false };

   bool mAudioPollerAdded{ false };
   std::map<int, AdditionalNoteCable*> mLaneNoteCables; //keyed by lane id
   std::map<int, PatchCableSource*> mLaneAutoCables; //automation outputs, keyed by lane id
   std::map<int, PatchCableSource*> mLaneAudioCables; //audio outputs, keyed by lane id

   moodycamel::ReaderWriterQueue<NoteMessage> mCaptureQueue{ 256 };

   struct PendingNoteOff
   {
      int laneId{ -1 };
      int pitch{ 60 };
      double endBar{ 0 };
   };
   std::vector<PendingNoteOff> mPendingOffs;
   double mLastWindowEnd{ 0 };

   std::map<int, Sample*> mAudioSamples;
   std::set<std::string> mMissingAudioPaths;
   double mLastAudioPreStart{ 0 };
   TextEntry* mLaneNameEntry{ nullptr };
   std::string mLaneNameEdit;
   int mLaneNameSyncId{ -2 };
};
