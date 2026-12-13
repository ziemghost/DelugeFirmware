/*
 * Copyright © 2014-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "definitions_cxx.hpp"
#include "hid/button.h"
#include "hid/display/oled_canvas/canvas.h"
#include "model/clip/clip_minder.h"
#include "model/scale/preset_scales.h"

#include <cstdint>

class InstrumentClip;
class Kit;
class Output;
class ModelStack;

// This class performs operations on an InstrumentClip that are common to both the InstrumentClipView,
// AutomationInstrumentClipView and KeyboardView.

class UI;

class InstrumentClipMinder : public ClipMinder {
public:
	InstrumentClipMinder();
	static void redrawNumericDisplay();
	virtual void displayOrLanguageChanged();
	/// Fills a new kit with a drum machine's kit (community fork): drum synth rows, plus sample rows where the
	/// machine used samples. machine is a deluge::dsp::drum_synth::Machine
	Error addDrumMachineDrums(Kit* kit, int32_t machine);
	/// engine (community fork): for a kit, a deluge::dsp::drum_synth::Machine to fill the new kit with its voices;
	/// for a synth, kSynthEngineTb303 for a TB-303 synth. -1 for a normal new kit or synth
	bool createNewInstrument(OutputType newOutputType, bool is_dx = false, int32_t engine = -1);
	static constexpr int32_t kSynthEngineTb303 = 0;
	/// Community fork: whether a synth plays a non-stock engine (TB-303 or DX7), which the SYNTH button doesn't
	/// swap out unless held (see handleSynthButton)
	static bool synthUsesCustomEngine(Output* output);
	/// Community fork: the SYNTH button in a synth clip: held on its own and released, it opens the synth engine
	/// selector; in a custom engine synth, a short press (or Shift / MOD7 + SYNTH) only shows "CUSTOM ENGINE".
	/// Returns NOT_DEALT_WITH if the press isn't one of those (not a synth clip, or not in UI_MODE_NONE)
	ActionResult handleSynthButton(bool on);
	/// Community fork: another button pressed while SYNTH is held makes it a combo, not a hold
	static void otherButtonPressed() { synthButtonPressPending = false; }
	/// Community fork: SYNTH or KIT has been held for kEngineSelectorHoldMs: opens its engine selector right away,
	/// if the button is still held on its own
	static void engineSelectorHoldTimerEvent();
	static constexpr int32_t kEngineSelectorHoldMs = 500;
	void setLedStates();
	virtual void focusRegained();
	virtual ActionResult buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine);
	void calculateDefaultRootNote();
	void drawActualNoteCode(int16_t noteCode);
	void cycleThroughScales();
	bool setScale(Scale newScale);
	void displayScaleName(Scale scale);
	void displayCurrentScaleName();
	void selectEncoderAction(int32_t offset);
	static void drawMIDIControlNumber(int32_t controlNumber, bool automationExists);
	static bool makeCurrentClipActiveOnInstrumentIfPossible(ModelStack* modelStack);
	bool changeOutputType(OutputType newOutputType);

	void renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas);

	static int16_t defaultRootNote; // Stores the calculated "default" root note between the user pressing the
	                                // scale-mode button and releasing it
	static bool toggleScaleModeOnButtonRelease;
	static uint32_t scaleButtonPressTime;
	static bool flashDefaultRootNoteOn;

	static uint8_t editingMIDICCForWhichModKnob;

	static uint32_t synthButtonPressTime;
	static bool synthButtonPressPending;
	static InstrumentClipMinder* synthButtonPressMinder; // which view the SYNTH hold started in
	static UI* synthButtonPressUI;
};
