/*
 * Copyright © 2026 Synthstrom Audible Limited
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

#include "gui/context_menu/synth_engine_selector.h"
#include "gui/views/instrument_clip_view.h"
#include "model/clip/instrument_clip_minder.h"

namespace deluge::gui::context_menu {

SynthEngineSelector synthEngineSelector{};

namespace {
enum Option : int32_t { STOCK, TB303, DX7, NUM_OPTIONS };
}

std::span<char const*> SynthEngineSelector::getOptions() {
	static char const* options[NUM_OPTIONS] = {"Stock", "TB-303", "DX7"};
	return {options, NUM_OPTIONS};
}

bool SynthEngineSelector::acceptCurrentOption() {
	const int32_t option = currentOption;
	InstrumentClipMinder* minder = opener;
	close();
	const bool isDx = option == DX7;
	const int32_t engine = option == TB303 ? InstrumentClipMinder::kSynthEngineTb303 : -1;
	// The instrument clip view's version also redraws its own pads
	if (minder == nullptr || minder == &instrumentClipView) {
		instrumentClipView.createNewInstrument(OutputType::SYNTH, isDx, engine);
	}
	else {
		minder->createNewInstrument(OutputType::SYNTH, isDx, engine);
	}
	return true;
}

} // namespace deluge::gui::context_menu
