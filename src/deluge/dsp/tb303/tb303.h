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

#pragma once

// Community fork: the TB-303 engine, one oscillator type (OscType::TB303) that plays Open303 by Robin Schmidt
// (MIT licence, https://github.com/RobinSchmidt/Open303, modified for the Deluge - see open303/ and tb303.cpp).
//
// Each Deluge voice (each unison part) gets its own Open303 voice: oscillator, filter, envelopes and accent.
// Slides are the Deluge's legato: a note that overlaps the previous one slides to its pitch, as the 303 does
// when a step has slide on. Velocity 100 and up is an accented note.
//
// The controls are Sound params, so they can be automated and modulated:
//  - Cutoff and Resonance are the low-pass filter's frequency and resonance params (the Deluge's own low-pass
//    filter doesn't run on a TB-303 sound),
//  - Env Mod, Decay, Accent and Waveform are engine params 0-3 (on the same param slots as the drum synth's).

#include <cstddef>
#include <cstdint>

namespace deluge::dsp::tb303 {

constexpr size_t kNumEngineParams = 4;

/// Which Sound param carries engine param i (0 Env Mod, 1 Decay, 2 Accent, 3 Waveform)
int32_t engineParamId(size_t i);
/// Whether engine param i is a unipolar param (the pulse width ones)
bool engineParamIsUnipolar(size_t i);
char const* engineParamName(size_t i);
/// The engine params' default knob settings, as the params' stored values
int32_t engineParamDefault(size_t i);
/// The low-pass filter params' default stored values for a new TB-303 sound
int32_t defaultCutoffParam();
int32_t defaultResonanceParam();

/// Renders the wavetables shared by all voices (about 430 kB in SDRAM, some ms of work the first time).
/// Called when a TB-303 sound is set up or loaded, so the first note doesn't do it
void ensureTables();

/// One playing Open303
class Voice {
public:
	/// Clears the voice for a new use (acquireVoice does this)
	void reset();
	/// Starts a note at the next render. Velocity 100 and up is accented
	void noteOn(int32_t velocity);
	/// The next render slides to its pitch instead of retriggering (the Deluge's legato)
	void slide(int32_t velocity);
	void noteOff();

	/// Renders n samples to buffer (overwriting it). frequency is the note's pitch in Hz, including bends and
	/// pitch modulation. The params are the final values of: LPF frequency, LPF resonance, then engine params
	/// 0-3. Returns false once the voice has ended (released and faded out); the buffer is still valid then
	bool render(float frequency, const int32_t params[6], int32_t* buffer, size_t n);

	static constexpr size_t kStateSize = 2048;

private:
	void applyParams(const int32_t params[6], bool force);

	alignas(8) uint8_t state_[kStateSize];
	float values_[6];
	enum class Pending : uint8_t { NONE, TRIGGER, SLIDE } pending_ = Pending::NONE;
	bool accent_ = false;
	bool constructed_ = false;
	bool started_ = false;
	bool released_ = false;
	bool releaseAfterTrigger_ = false;
	uint32_t releaseCountdown_ = 0;
	uint32_t tailSamples_ = 0;
};

/// A Voice from the pool, or nullptr if all are playing
Voice* acquireVoice();
void releaseVoice(Voice* voice);

} // namespace deluge::dsp::tb303
