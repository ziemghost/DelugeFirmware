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

#include "gui/context_menu/drum_engine_selector.h"
#include "dsp/drum_synth/drum_synth.h"
#include "gui/views/instrument_clip_view.h"

namespace deluge::gui::context_menu {

DrumEngineSelector drumEngineSelector{};

std::span<char const*> DrumEngineSelector::getOptions() {
	using namespace deluge::dsp::drum_synth;
	// "Stock" first: a normal new kit, as pressing KIT gives
	static char const* options[kNumMachines + 1] = {"Stock", machineName(Machine::TR808), machineName(Machine::TR909),
	                                                machineName(Machine::CR78)};
	return {options, kNumMachines + 1};
}

bool DrumEngineSelector::acceptCurrentOption() {
	int32_t machine = currentOption - 1; // -1 for "Stock"
	close();
	instrumentClipView.createNewInstrument(OutputType::KIT, false, machine);
	return true;
}

} // namespace deluge::gui::context_menu
