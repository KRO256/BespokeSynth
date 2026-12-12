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
//  Stage 1: spawnable timeline module with transport sync, loop range,
//  and save/restore. Clip editing arrives in later stages.
//

#include "Playlist.h"
#include "ModularSynth.h"
#include "SynthGlobals.h"
#include "ofxJSONElement.h"

Playlist::Playlist()
: IDrawableModule(400, 0)
{
   mGrid.SetNumBars(mNumBars);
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

   mResetButton->PositionTo(mPositionSlider, kAnchor_Right);
   mLoopCheckbox->PositionTo(mResetButton, kAnchor_Right_Padded);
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
   mLoopStartSlider->Draw();
   mLoopEndSlider->Draw();

   DrawTextNormal("playlist (stage 1): " + ofToString(mGrid.GetNumClips()) + " clips", 6, 78);
   DrawTextNormal("bar " + ofToString(mPlayheadBar, 2), 6, 92);
}

void Playlist::GetModuleDimensions(float& width, float& height)
{
   width = mWidth;
   height = mLoopEnabled ? 108 : 74;
}

void Playlist::ButtonClicked(ClickButton* button, double time)
{
   if (button == mResetButton)
      TheTransport->Reset();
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
