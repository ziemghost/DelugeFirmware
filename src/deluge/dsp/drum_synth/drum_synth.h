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

// The drum synth engine: one oscillator type (OscType::DRUM_SYNTH) whose Source picks one voice (Model) of
// one of the drum machines below. Each voice exposes up to four engine parameters, which live on the
// Sound's otherwise unused hybrid params (osc A/B wavetable position, osc A/B pulse width) so that gold
// knobs, automation and recording work on them like on any other param.
//
// Machines:
//  - TR-808: Mutable Instruments Plaits' analog drum models (analog_models.h)
//  - TR-909: circuit models from 9W9 by A Thousand Details - https://github.com/athousanddetails/schwung-9W9
//    (modified, see machine_tr909.cpp)
//  - CR-78: circuit models from CW-78 - https://github.com/charlesvestal/schwung-cw-78 (modified, see
//    machine_cr78.cpp)

#pragma once

#include "dsp/drum_synth/machine_cr78.h"
#include "dsp/drum_synth/machine_tr909.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace deluge::dsp::drum_synth {

enum class Machine : uint8_t { TR808, TR909, CR78 };
constexpr size_t kNumMachines = 3;
const char* machineName(Machine machine);

enum class Model : uint8_t {
	// TR-808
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
	// TR-909, in Tr909 order
	TR909_FIRST,
	TR909_LAST = TR909_FIRST + kNumTr909Voices - 1,
	// CR-78, in Cr78 order
	CR78_FIRST,
	CR78_LAST = CR78_FIRST + kNumCr78Voices - 1,
};
constexpr size_t kNumModels = static_cast<size_t>(Model::CR78_LAST) + 1;
constexpr size_t kNumEngineParams = 4;

Machine machineOf(Model model);

/// Unique short name, used in files: the 808's panel names ("BD", "SD"...), then "909BD"..., "78BD"...
const char* modelName(Model model);
/// Returns kNumModels if the name isn't a model's
size_t modelFromName(const char* name);
/// Name of engine parameter i (0-3) of a model, or nullptr if the model doesn't use it
const char* engineParamName(Model model, size_t i);

/// Whether engine param i is a unipolar (pulse width) param, centred at 2^30 rather than 0
bool engineParamIsUnipolar(size_t i);
/// The patched params the engine parameters are stored on, in order
int32_t engineParamId(size_t i);

/// One row of a machine's kit
struct KitRow {
	const char* name;
	/// The row's voice, or kNumModels for a sample row (the 909's ROM-based hats and cymbals)
	uint8_t model;
	/// For sample rows: the factory sample the factory kit uses
	const char* samplePath;
	/// Hats choke each other, as on the machines
	bool choke;
};
/// A machine's kit, bottom row first, in the order and with the row names of the factory kit for that machine
size_t kitRows(Machine machine, const KitRow** rows);

/// One sounding voice
class Voice {
public:
	void noteOn(Model model, int32_t velocity);
	/// Writes numSamples mono samples (full-scale int32) to out. pitchRatio is the played pitch relative
	/// to middle C (1 = the machine's own tuning). params are the final values of the engine params.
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
	alignas(8) uint8_t state_[std::max({size_t{640}, sizeof(Tr909Voice), sizeof(Cr78Voice)})];
};

/// Pool of voices for VoiceUnisonPartSource, like the DX7 engine's
Voice* acquireVoice();
void releaseVoice(Voice* voice);

} // namespace deluge::dsp::drum_synth
