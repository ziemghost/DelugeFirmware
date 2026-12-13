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

// TR-909 voices, from the circuit models of:
//
//   9W9 by A Thousand Details - https://github.com/athousanddetails/schwung-9W9
//
// used in modified form (see machine_tr909.cpp and w9/NOTICE). Not the original 9W9, and not made or
// endorsed by A Thousand Details. The 909's hats and cymbals were ROM samples, so the 909 kit plays
// those rows from the factory samples instead.

#pragma once

#include <cstddef>
#include <cstdint>

namespace deluge::dsp::drum_synth {

enum class Tr909 : uint8_t { BD, SD, LT, MT, HT, RS, CP };
constexpr size_t kNumTr909Voices = 7;

/// Number of panel knobs a voice has (besides level), at most 3
size_t tr909NumKnobs(Tr909 voice);
const char* tr909KnobName(Tr909 voice, size_t knob);

class Tr909Voice {
public:
	/// knobs are 0-1 with 0.5 the 9W9 default. pitchRatio scales the voice's frequencies.
	void trigger(Tr909 voice, float velocity, float pitchRatio, const float knobs[3]);
	/// Applies knob and pitch changes to the sounding drum, as turning the knobs on the machine does
	void update(const float knobs[3], float pitchRatio);
	/// Writes n mono samples, about +-1 full scale
	void render(float* out, size_t n);

private:
	Tr909 voice_;
	float knobs_[3];
	float pitchRatio_;
	alignas(8) uint8_t state_[1024];
	uint32_t noise_;
};

} // namespace deluge::dsp::drum_synth
