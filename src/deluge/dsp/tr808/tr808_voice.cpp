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

#include "dsp/tr808/tr808_voice.h"
#include "dsp/tr808/tr808_models.h"
#include "modulation/params/param.h"
#include <cstring>
#include <new>

namespace deluge::dsp::tr808 {

namespace {

struct ModelInfo {
	const char* name;
	const char* params[kNumEngineParams];
};

// The knobs each voice has on the 808's panel (level is the Sound's volume). Voices whose only
// panel knob is level get pitch and decay instead.
constexpr ModelInfo kModels[kNumModels] = {
    {"BD", {"Tone", "Decay", nullptr, nullptr}},   {"SD", {"Tone", "Snappy", nullptr, nullptr}},
    {"LT", {"Tuning", nullptr, nullptr, nullptr}}, {"MT", {"Tuning", nullptr, nullptr, nullptr}},
    {"HT", {"Tuning", nullptr, nullptr, nullptr}}, {"RS", {"Pitch", "Decay", nullptr, nullptr}},
    {"CP", {"Tone", "Decay", nullptr, nullptr}},   {"CH", {"Pitch", "Decay", nullptr, nullptr}},
    {"OH", {"Decay", nullptr, nullptr, nullptr}},  {"CY", {"Tone", "Decay", nullptr, nullptr}},
    {"CB", {"Pitch", "Decay", nullptr, nullptr}},  {"MA", {"Tone", "Decay", nullptr, nullptr}},
    {"CL", {"Pitch", "Decay", nullptr, nullptr}},  {"LC", {"Tuning", nullptr, nullptr, nullptr}},
    {"MC", {"Tuning", nullptr, nullptr, nullptr}}, {"HC", {"Tuning", nullptr, nullptr, nullptr}},
};

union ModelState {
	AnalogBassDrum bassDrum;
	AnalogSnareDrum snareDrum;
	HiHat hiHat;
	Resonators resonators;
	Clap clap;
	Cowbell cowbell;
	Maracas maracas;
	ModelState() {}
};

// A hybrid param's final value (about -2^30 to 2^30 at the knob's ends, more with modulation) as 0-1,
// with the knob's centre at 0.5
float unit(int32_t finalValue) {
	return constrain(static_cast<float>(finalValue) * (1.0f / 2147483648.0f) + 0.5f, 0.0f, 1.0f);
}

// A pulse width param's final value (0 to about 2^30 across the knob, centre 2^29, from a stored 2^30) as 0-1
[[maybe_unused]] float unitUnipolar(int32_t finalValue) {
	return constrain(static_cast<float>(finalValue) * (1.0f / 1073741824.0f), 0.0f, 1.0f);
}

constexpr float hz(float frequency) {
	return frequency / kSampleRate;
}

// Brings the voices to similar peak levels (about -4 dBFS at velocity 100, default knobs, before kMasterGain)
constexpr float kOutputGain[kNumModels] = {
    1.5f,  0.77f, 1.8f,  2.0f, 1.75f,       // BD SD LT MT HT
    0.45f, 0.45f, 1.25f, 1.2f, 0.9f,        // RS CP CH OH CY
    0.3f,  0.6f,  0.5f,  1.1f, 1.1f,  1.1f, // CB MA CL LC MC HC
};

// Leaves headroom when a whole kit plays at once (peaks about -7 dBFS per voice)
constexpr float kMasterGain = 0.7f;

constexpr size_t kChunk = 64;
constexpr size_t kPoolSize = 64;

Voice pool[kPoolSize];
bool poolUsed[kPoolSize];

} // namespace

const char* modelName(Model model) {
	return kModels[static_cast<size_t>(model) % kNumModels].name;
}

size_t modelFromName(const char* name) {
	for (size_t m = 0; m < kNumModels; m++) {
		if (strcmp(kModels[m].name, name) == 0) {
			return m;
		}
	}
	return kNumModels;
}

const char* engineParamName(Model model, size_t i) {
	return i < kNumEngineParams ? kModels[static_cast<size_t>(model) % kNumModels].params[i] : nullptr;
}

bool engineParamIsUnipolar(size_t i) {
	return i >= 2;
}

int32_t engineParamId(size_t i) {
	namespace params = deluge::modulation::params;
	// The wave index params are bipolar hybrid params, centred on 0. The pulse width ones (unipolar, see
	// engineParamIsUnipolar) are only used by voices with more than two params
	constexpr int32_t kIds[kNumEngineParams] = {params::LOCAL_OSC_A_WAVE_INDEX, params::LOCAL_OSC_B_WAVE_INDEX,
	                                            params::LOCAL_OSC_A_PHASE_WIDTH, params::LOCAL_OSC_B_PHASE_WIDTH};
	return kIds[i];
}

void Voice::noteOn(Model model, int32_t velocity) {
	static_assert(sizeof(ModelState) <= sizeof(state_), "TR-808 model state too big");
	model_ = model;
	trigger_ = true;
	accent_ = constrain(static_cast<float>(velocity) / 127.0f, 0.0f, 1.0f);
	knobsKnown_ = false;
	samplesRendered_ = 0;
	quietSamples_ = 0;
	ModelState* s = new (state_) ModelState();
	switch (model) {
	case Model::BASS_DRUM:
	case Model::LOW_TOM:
	case Model::MID_TOM:
	case Model::HIGH_TOM:
	case Model::LOW_CONGA:
	case Model::MID_CONGA:
	case Model::HIGH_CONGA:
		s->bassDrum.init();
		break;
	case Model::SNARE_DRUM:
		s->snareDrum.init();
		break;
	case Model::CLOSED_HAT:
	case Model::OPEN_HAT:
	case Model::CYMBAL:
		s->hiHat.init();
		break;
	case Model::RIM_SHOT:
	case Model::CLAVES:
		s->resonators.init();
		break;
	case Model::HAND_CLAP:
		s->clap.init();
		break;
	case Model::COWBELL:
		s->cowbell.init();
		break;
	case Model::MARACAS:
		s->maracas.init();
		break;
	}
}

bool Voice::render(float pitchRatio, const int32_t params[kNumEngineParams], int32_t* out, size_t numSamples) {
	ModelState* s = reinterpret_cast<ModelState*>(state_);
	const size_t totalSamples = numSamples;
	const float r = pitchRatio;

	// The knobs glide from their last block's values across this block, in chunk-sized steps
	const float p0Target = unit(params[0]);
	const float p1Target = unit(params[1]);
	if (!knobsKnown_) {
		lastP0_ = p0Target;
		lastP1_ = p1Target;
		knobsKnown_ = true;
	}
	const float p0Start = lastP0_;
	const float p1Start = lastP1_;
	lastP0_ = p0Target;
	lastP1_ = p1Target;

	float buffer[kChunk];
	float peak = 0.0f;
	while (numSamples) {
		size_t n = numSamples < kChunk ? numSamples : kChunk;
		const float t = static_cast<float>(totalSamples - numSamples + n) / static_cast<float>(totalSamples);
		const float p0 = p0Start + (p0Target - p0Start) * t;
		const float p1 = p1Start + (p1Target - p1Start) * t;
		const float semis12 = semitonesToRatio((p0 - 0.5f) * 12.0f); // +- 6 semitones
		const float semis24 = semitonesToRatio((p0 - 0.5f) * 24.0f); // +- 1 octave
		bool trigger = trigger_;
		trigger_ = false;
		float a = accent_;

		switch (model_) {
		case Model::BASS_DRUM:
			s->bassDrum.render(trigger, a, hz(56.0f) * r, 0.1f + 0.7f * p0, 0.15f + 0.7f * p1, 0.5f, 0.15f, buffer, n);
			break;
		case Model::LOW_TOM:
		case Model::MID_TOM:
		case Model::HIGH_TOM: {
			float base = model_ == Model::LOW_TOM ? 90.0f : (model_ == Model::MID_TOM ? 130.0f : 180.0f);
			s->bassDrum.render(trigger, a, hz(base) * r * semis12, 0.5f, 0.45f, 0.2f, 0.1f, buffer, n);
			break;
		}
		case Model::LOW_CONGA:
		case Model::MID_CONGA:
		case Model::HIGH_CONGA: {
			float base = model_ == Model::LOW_CONGA ? 170.0f : (model_ == Model::MID_CONGA ? 250.0f : 360.0f);
			s->bassDrum.render(trigger, a, hz(base) * r * semis12, 0.7f, 0.35f, 0.0f, 0.0f, buffer, n);
			break;
		}
		case Model::SNARE_DRUM:
			// tone kept within Plaits' 808-style range (the two-mode shell)
			s->snareDrum.render(trigger, a, hz(185.0f) * r, p0 * 0.6666f, 0.4f, p1, buffer, n);
			break;
		case Model::CLOSED_HAT:
			s->hiHat.render(trigger, a, hz(207.0f) * r * semis12, 0.9f, 0.1f + 0.25f * p1, 0.0f, false, buffer, n);
			break;
		case Model::OPEN_HAT:
			s->hiHat.render(trigger, a, hz(207.0f) * r, 0.9f, 0.4f + 0.5f * p0, 0.0f, false, buffer, n);
			break;
		case Model::CYMBAL:
			s->hiHat.render(trigger, a, hz(207.0f) * r, 0.55f + 0.35f * p0, 0.6f + 0.4f * p1, 0.0f, true, buffer, n);
			break;
		case Model::RIM_SHOT: {
			const float f[2] = {hz(455.0f) * r * semis12, hz(1667.0f) * r * semis12};
			const float gain[2] = {1.0f, 0.6f};
			s->resonators.render(trigger, a, f, gain, 0.15f + 0.4f * p1, hz(200.0f), 3.0f, buffer, n);
			break;
		}
		case Model::CLAVES: {
			const float f[2] = {hz(2500.0f) * r * semis12, 0.0f};
			const float gain[2] = {1.0f, 0.0f};
			s->resonators.render(trigger, a, f, gain, 0.3f + 0.4f * p1, hz(300.0f), 2.0f, buffer, n);
			break;
		}
		case Model::HAND_CLAP:
			s->clap.render(trigger, a, hz(1000.0f) * r * semis24, p1, buffer, n);
			break;
		case Model::COWBELL:
			s->cowbell.render(trigger, a, r * semis12, p1, buffer, n);
			break;
		case Model::MARACAS:
			s->maracas.render(trigger, a, hz(5000.0f) * r * semis24, p1, buffer, n);
			break;
		}

		const float gain = kOutputGain[static_cast<size_t>(model_) % kNumModels] * kMasterGain;
		for (size_t i = 0; i < n; i++) {
			float x = constrain(buffer[i] * gain, -1.0f, 1.0f);
			float ax = fabsf(x);
			peak = ax > peak ? ax : peak;
			out[i] = static_cast<int32_t>(x * 2147483000.0f);
		}
		out += n;
		numSamples -= n;
		samplesRendered_ += n;
	}

	// The voice is done once it has been silent for a while (after its attack)
	if (samplesRendered_ > static_cast<uint32_t>(0.03f * kSampleRate) && peak < 1.0e-4f) {
		quietSamples_ += totalSamples;
		if (quietSamples_ > 2048) {
			return false;
		}
	}
	else {
		quietSamples_ = 0;
	}
	return samplesRendered_ < static_cast<uint32_t>(20.0f * kSampleRate);
}

Voice* acquireVoice() {
	for (size_t i = 0; i < kPoolSize; i++) {
		if (!poolUsed[i]) {
			poolUsed[i] = true;
			return &pool[i];
		}
	}
	return nullptr;
}

void releaseVoice(Voice* voice) {
	if (voice >= &pool[0] && voice < &pool[kPoolSize]) {
		poolUsed[voice - &pool[0]] = false;
	}
}

} // namespace deluge::dsp::tr808
