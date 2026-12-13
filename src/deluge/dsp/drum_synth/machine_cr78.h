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

// Roland CR-78 voices, from the circuit models of CW-78 - https://github.com/charlesvestal/schwung-cw-78
// (GPL-3.0), used in modified form (see machine_cr78.cpp and cw78/THIRD_PARTY.md).

#pragma once

#include <cstddef>
#include <cstdint>

namespace deluge::dsp::drum_synth {

// HO is the hi-hat circuit (the CR-78 has one) with a long decay, for the factory kit's open hat row
enum class Cr78 : uint8_t { BD, SD, RS, HH, HO, CY, MA, CL, HB, LB, LC, CB, TB, GU, MB };
constexpr size_t kNumCr78Voices = 15;

size_t cr78NumKnobs(Cr78 voice);
const char* cr78KnobName(Cr78 voice, size_t knob);

class Cr78Voice {
public:
	/// knobs are 0-1 with 0.5 the CW-78 default. pitchRatio scales the voice's tuning.
	void trigger(Cr78 voice, float velocity, float pitchRatio, const float knobs[3]);
	/// Applies knob and pitch changes to the sounding drum, as turning the knobs on the machine does
	void update(const float knobs[3], float pitchRatio);
	/// Writes n mono samples, about +-1 full scale
	void render(float* out, size_t n);

private:
	Cr78 voice_;
	float knobs_[3];
	float pitchRatio_;
	float gain_;
	alignas(8) uint8_t state_[320];
};

} // namespace deluge::dsp::drum_synth
