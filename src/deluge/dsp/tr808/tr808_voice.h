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

// The TR-808 drum engine: one oscillator type (OscType::TR808) whose Source picks one of the 808's
// sixteen voices. Each voice exposes up to four engine parameters, which live on the Sound's
// otherwise unused hybrid params (osc A/B pulse width, osc A/B wavetable position) so that gold
// knobs, automation and recording work on them like on any other param.

#pragma once

#include <cstddef>
#include <cstdint>

namespace deluge::dsp::tr808 {

enum class Model : uint8_t {
	BASS_DRUM,
	SNARE_DRUM,
	LOW_TOM,
	MID_TOM,
	HIGH_TOM,
	RIM_SHOT,
	HAND_CLAP,
	CLOSED_HAT,
	OPEN_HAT,
	CYMBAL,
	COWBELL,
	MARACAS,
	CLAVES,
	LOW_CONGA,
	MID_CONGA,
	HIGH_CONGA,
};
constexpr size_t kNumModels = 16;
constexpr size_t kNumEngineParams = 4;

/// Short name, as on the 808 panel ("BD", "SD"...), also used as the drum name and in files
const char* modelName(Model model);
/// Returns kNumModels if the name isn't a model's
size_t modelFromName(const char* name);
/// Name of engine parameter i (0-3) of a model, or nullptr if the model doesn't use it
const char* engineParamName(Model model, size_t i);

/// Whether engine param i is a unipolar (pulse width) param, centred at 2^30 rather than 0
bool engineParamIsUnipolar(size_t i);
/// The patched params the engine parameters are stored on, in order
int32_t engineParamId(size_t i);

/// One sounding 808 voice
class Voice {
public:
	void noteOn(Model model, int32_t velocity);
	/// Writes numSamples mono samples (full-scale int32) to out. pitchRatio is the played pitch relative
	/// to middle C (1 = the 808's own tuning). params are the final values of the engine params.
	/// Returns false once the voice has died away.
	bool render(float pitchRatio, const int32_t params[kNumEngineParams], int32_t* out, size_t numSamples);

private:
	Model model_;
	bool trigger_;
	float accent_;
	uint32_t samplesRendered_;
	uint32_t quietSamples_;
	bool knobsKnown_ = false;
	float lastP0_ = 0.5f;
	float lastP1_ = 0.5f;
	alignas(8) uint8_t state_[640];
};

/// Pool of voices for VoiceUnisonPartSource, like the DX7 engine's
Voice* acquireVoice();
void releaseVoice(Voice* voice);

} // namespace deluge::dsp::tr808
