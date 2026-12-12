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

class Playlist : public IDrawableModule, public ITimeListener, public IButtonListener, public IFloatSliderListener, public IIntSliderListener
{
public:
   Playlist();
   ~Playlist();
   static IDrawableModule* Create() { return new Playlist(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return false; }

   void CreateUIControls() override;
   void Init() override;

   //ITimeListener
   void OnTimeEvent(double time) override;

   void ButtonClicked(ClickButton* button, double time) override;
   void CheckboxUpdated(Checkbox* checkbox, double time) override;
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override;
   void IntSliderUpdated(IntSlider* slider, int oldVal, double time) override;

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveLayout(ofxJSONElement& moduleInfo) override;

   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   int GetModuleSaveStateRev() const override { return 1; }

   bool IsEnabled() const override { return true; }

protected:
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
   ofRectangle TimelineRect();
   ofRectangle ClipRect(const PlaylistClip& clip);
   int TrackAt(float y);
   double BarAt(float x);
   const PlaylistClip* ClipAt(float x, float y);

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

   int mSelectedClipId{ -1 };
   int mDragClipId{ -1 };
   DragMode mDragMode{ DragMode::None };
   float mPressX{ 0 };
   float mPressY{ 0 };
   double mPressStartBar{ 0 };
   double mPressLengthBars{ 1 };
   int mPressTrack{ 0 };
};
