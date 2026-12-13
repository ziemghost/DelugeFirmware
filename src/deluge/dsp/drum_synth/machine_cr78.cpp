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

// CW-78 - https://github.com/charlesvestal/schwung-cw-78 (GPL-3.0)
//
// MODIFIED: this file replaces CW-78's engine (cr78_engine.cpp) with one voice per Deluge kit row. The
// voice circuits in cw78/ are CW-78's, unchanged apart from a notice at the top of each file and one
// CPU saving marked "Deluge port" (noted below). The changes against CW-78's engine are:
//  - each voice has its own noise source instead of the shared Q533 bus;
//  - Tune, Decay (and Snappy on the snare, Rate on the guiro) are exposed, mapped over CW-78's pot
//    ranges with CW-78's default at the knob's centre; the open hat (HO) is the hi-hat lane with a
//    longer default decay;
//  - in cw78/cr78_circuit.h, the one-pole filters' set() keeps their state (live Tune would click), and
//    the oscillators' phase wraps even when they run above the sample rate (very high notes);
//  - the played note scales Tune;
//  - knobs and pitch act on a drum that's still ringing, as the trimmers do on the hardware (CW-78 sets
//    them at the hit);
//  - in cw78/cr78_drum_circuit.h, the pitch lift retunes the resonator every 16 samples, not every one;
//  - velocity at CW-78's default Velocity depth; drive, sends, master stages, choke groups and
//    mutes are left to the Deluge. Voice trims and the default level/volume are CW-78's.

#include "dsp/drum_synth/machine_cr78.h"
#include <cmath>
#include <new>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#include "dsp/drum_synth/cw78/cr78_drum_circuit.h"
#include "dsp/drum_synth/cw78/cr78_metal_circuit.h"
#include "dsp/drum_synth/cw78/cr78_noise_circuit.h"
#include "dsp/drum_synth/cw78/cr78_perc_circuit.h"
#include "dsp/drum_synth/cw78/cr78_sd_circuit.h"
#include "dsp/drum_synth/cw78/cr78_tank_circuit.h"
#pragma GCC diagnostic pop

namespace deluge::dsp::drum_synth {

namespace cr78_detail {

constexpr double kSr = 44100.0;

struct State {
	cr78::NoiseSource noise;
	union Lane {
		cr78::DrumVoice drum;
		cr78::TankVoice tank;
		cr78::NoiseVoice noise;
		cr78::SnareVoice snare;
		cr78::MetalBeatVoice metal;
		cr78::CowbellVoice cowbell;
		cr78::GuiroVoice guiro;
		cr78::TambourineVoice tambourine;
		Lane() {}
	} lane;
};
static_assert(sizeof(State) <= 320, "CR-78 voice state too big");

// CW-78's pot defaults are positions 0-127 on these ranges; the knob centre lands on the default
struct VoiceInfo {
	const char* knobs[3];
	bool pitched; // Tune in semitones (+-12) rather than as a ratio (0.5-2)
	float decayLo, decayHi;
	float decayDef; // pot position, or seconds if negative
	float trim;     // CW-78's kVoiceTrim
};

// Indexed by Cr78. HO uses the hi-hat's lane, range and trim.
constexpr VoiceInfo kInfo[kNumCr78Voices] = {
    {{"Tune", "Decay", nullptr}, true, 0.030f, 1.0f, 44, 0.3506f},      // BD
    {{"Tune", "Decay", "Snappy"}, true, 0.020f, 0.6f, 41, 0.2671f},     // SD
    {{"Tune", "Decay", nullptr}, true, 0.002f, 0.08f, 32, 1.3518f},     // RS
    {{"Tune", "Decay", nullptr}, false, 0.010f, 0.6f, 56, 0.8798f},     // HH
    {{"Tune", "Decay", nullptr}, false, 0.010f, 0.6f, -0.45f, 0.8798f}, // HO
    {{"Tune", "Decay", nullptr}, false, 0.050f, 3.0f, 60, 0.6671f},     // CY
    {{"Tune", "Decay", nullptr}, false, 0.005f, 0.6f, 37, 0.6780f},     // MA
    {{"Tune", "Decay", nullptr}, true, 0.005f, 0.2f, 44, 5.5085f},      // CL
    {{"Tune", "Decay", nullptr}, true, 0.010f, 0.4f, 48, 0.1116f},      // HB
    {{"Tune", "Decay", nullptr}, true, 0.010f, 0.4f, 48, 0.1125f},      // LB
    {{"Tune", "Decay", nullptr}, true, 0.030f, 1.2f, 55, 0.1793f},      // LC
    {{"Tune", "Decay", nullptr}, true, 0.020f, 0.8f, 38, 0.7082f},      // CB
    {{"Tune", "Decay", nullptr}, false, 0.013f, 1.5f, 76, 1.5539f},     // TB
    {{"Tune", "Decay", "Rate"}, false, 0.050f, 1.0f, 59, 8.1630f},      // GU
    {{"Tune", "Decay", nullptr}, false, 0.010f, 0.5f, 52, 0.4953f},     // MB
};

// CW-78's default Level (pot 64 of 0-2) and Volume (pot 100 of 0-1)
constexpr float kLevel = 2.0f * 64.0f / 127.0f;
constexpr float kVolume = 100.0f / 127.0f;

float knobExp(float k, float lo, float def, float hi) {
	return k >= 0.5f ? def * powf(hi / def, (k - 0.5f) * 2.0f) : def * powf(lo / def, (0.5f - k) * 2.0f);
}
float knobLin(float k, float lo, float def, float hi) {
	return k >= 0.5f ? def + (hi - def) * (k - 0.5f) * 2.0f : def - (def - lo) * (0.5f - k) * 2.0f;
}

double tuneRatio(const VoiceInfo& info, float knob, float pitchRatio) {
	return (info.pitched ? exp2f(knobLin(knob, -12.0f, 0.0f, 12.0f) / 12.0f) : knobExp(knob, 0.5f, 1.0f, 2.0f))
	       * pitchRatio;
}

double decaySeconds(const VoiceInfo& info, float knob) {
	const float decayDef = info.decayDef < 0.0f
	                           ? -info.decayDef
	                           : info.decayLo * powf(info.decayHi / info.decayLo, info.decayDef / 127.0f);
	return knobExp(knob, info.decayLo, decayDef, info.decayHi);
}

} // namespace cr78_detail

size_t cr78NumKnobs(Cr78 voice) {
	using namespace cr78_detail;
	const VoiceInfo& info = kInfo[static_cast<size_t>(voice) % kNumCr78Voices];
	return info.knobs[2] ? 3 : 2;
}

const char* cr78KnobName(Cr78 voice, size_t knob) {
	using namespace cr78_detail;
	return knob < 3 ? kInfo[static_cast<size_t>(voice) % kNumCr78Voices].knobs[knob] : nullptr;
}

void Cr78Voice::trigger(Cr78 voice, float velocity, float pitchRatio, const float knobs[3]) {
	using namespace cr78_detail;
	voice_ = voice;
	const VoiceInfo& info = kInfo[static_cast<size_t>(voice)];
	State* s = reinterpret_cast<State*>(state_);
	s->noise.init();

	knobs_[0] = knobs[0];
	knobs_[1] = knobs[1];
	knobs_[2] = knobs[2];
	pitchRatio_ = pitchRatio;
	const double ratio = tuneRatio(info, knobs[0], pitchRatio);
	const double decay = decaySeconds(info, knobs[1]);

	// cr78_trigger at Velocity depth 1: the trigger voltage carries velocity, the VCA only below 0.7
	const double vn = velocity;
	gain_ = (velocity < 0.70f ? velocity * (1.0f / 0.70f) : 1.0f) * info.trim * kLevel * kVolume;

	auto start = [&](auto& lane) {
		lane.setTune(ratio);
		lane.setDecay(decay);
		lane.trigger(vn);
	};
	switch (voice) {
	case Cr78::BD:
	case Cr78::HB:
	case Cr78::LB:
	case Cr78::LC: {
		cr78::DrumVoice* v = new (&s->lane.drum) cr78::DrumVoice();
		v->init(voice == Cr78::BD   ? cr78::kDRUM_BD
		        : voice == Cr78::HB ? cr78::kDRUM_HB
		        : voice == Cr78::LB ? cr78::kDRUM_LB
		                            : cr78::kDRUM_LC,
		        kSr);
		start(*v);
		break;
	}
	case Cr78::RS:
	case Cr78::CL: {
		cr78::TankVoice* v = new (&s->lane.tank) cr78::TankVoice();
		v->init(voice == Cr78::RS ? cr78::kTANK_RS : cr78::kTANK_CL, kSr);
		start(*v);
		break;
	}
	case Cr78::HH:
	case Cr78::HO:
	case Cr78::CY:
	case Cr78::MA: {
		cr78::NoiseVoice* v = new (&s->lane.noise) cr78::NoiseVoice();
		if (voice == Cr78::CY) {
			v->init(cr78::kNOISE_CY, kSr, cr78::cymbalTankFreq());
		}
		else {
			v->init(voice == Cr78::MA ? cr78::kNOISE_MA : cr78::kNOISE_HH, kSr);
		}
		start(*v);
		break;
	}
	case Cr78::SD: {
		cr78::SnareVoice* v = new (&s->lane.snare) cr78::SnareVoice();
		v->init(kSr);
		v->setTune(ratio);
		v->setDecay(decay);
		v->setSnappy(knobLin(knobs[2], 0.0f, 64.0f / 127.0f, 1.0f));
		v->trigger(vn);
		break;
	}
	case Cr78::CB: {
		cr78::CowbellVoice* v = new (&s->lane.cowbell) cr78::CowbellVoice();
		v->init(kSr);
		start(*v);
		break;
	}
	case Cr78::MB: {
		cr78::MetalBeatVoice* v = new (&s->lane.metal) cr78::MetalBeatVoice();
		v->init(kSr);
		start(*v);
		break;
	}
	case Cr78::TB: {
		cr78::TambourineVoice* v = new (&s->lane.tambourine) cr78::TambourineVoice();
		v->init(kSr);
		start(*v);
		break;
	}
	case Cr78::GU: {
		cr78::GuiroVoice* v = new (&s->lane.guiro) cr78::GuiroVoice();
		v->init(kSr);
		v->setTune(ratio);
		v->setDecay(decay);
		v->setRate(knobLin(knobs[2], 0.0f, 64.0f / 127.0f, 1.0f));
		v->trigger(vn);
		break;
	}
	}
}

// The hardware's trimmers act on a drum that's still ringing; CW-78's setters only change coefficients,
// so they're applied to the running circuits. (CW-78 itself sets them at the hit.)
void Cr78Voice::update(const float knobs[3], float pitchRatio) {
	using namespace cr78_detail;
	if (knobs[0] == knobs_[0] && knobs[1] == knobs_[1] && knobs[2] == knobs_[2] && pitchRatio == pitchRatio_) {
		return;
	}
	const bool tuneChanged = knobs[0] != knobs_[0] || pitchRatio != pitchRatio_;
	const bool decayChanged = knobs[1] != knobs_[1];
	const bool thirdChanged = knobs[2] != knobs_[2];
	knobs_[0] = knobs[0];
	knobs_[1] = knobs[1];
	knobs_[2] = knobs[2];
	pitchRatio_ = pitchRatio;
	const VoiceInfo& info = kInfo[static_cast<size_t>(voice_)];
	const double ratio = tuneRatio(info, knobs[0], pitchRatio);
	const double decay = decaySeconds(info, knobs[1]);
	State* s = reinterpret_cast<State*>(state_);

	auto apply = [&](auto& lane) {
		if (tuneChanged) {
			lane.setTune(ratio);
		}
		if (decayChanged) {
			lane.setDecay(decay);
		}
	};
	switch (voice_) {
	case Cr78::BD:
	case Cr78::HB:
	case Cr78::LB:
	case Cr78::LC:
		apply(s->lane.drum);
		break;
	case Cr78::RS:
	case Cr78::CL:
		apply(s->lane.tank);
		break;
	case Cr78::HH:
	case Cr78::HO:
	case Cr78::CY:
	case Cr78::MA:
		apply(s->lane.noise);
		break;
	case Cr78::SD:
		apply(s->lane.snare);
		if (thirdChanged) {
			s->lane.snare.setSnappy(knobLin(knobs[2], 0.0f, 64.0f / 127.0f, 1.0f));
		}
		break;
	case Cr78::CB:
		apply(s->lane.cowbell);
		break;
	case Cr78::MB:
		apply(s->lane.metal);
		break;
	case Cr78::TB:
		apply(s->lane.tambourine);
		break;
	case Cr78::GU:
		apply(s->lane.guiro);
		if (thirdChanged) {
			s->lane.guiro.setRate(knobLin(knobs[2], 0.0f, 64.0f / 127.0f, 1.0f));
		}
		break;
	}
}

void Cr78Voice::render(float* out, size_t n) {
	using namespace cr78_detail;
	State* s = reinterpret_cast<State*>(state_);
	const float g = gain_;
	for (size_t i = 0; i < n; i++) {
		const double nz = s->noise.process();
		double y = 0.0;
		switch (voice_) {
		case Cr78::BD:
		case Cr78::HB:
		case Cr78::LB:
		case Cr78::LC:
			y = s->lane.drum.process();
			break;
		case Cr78::RS:
		case Cr78::CL:
			y = s->lane.tank.process();
			break;
		case Cr78::HH:
		case Cr78::HO:
		case Cr78::CY:
		case Cr78::MA:
			y = s->lane.noise.process(nz);
			break;
		case Cr78::SD:
			y = s->lane.snare.process(nz);
			break;
		case Cr78::CB:
			y = s->lane.cowbell.process();
			break;
		case Cr78::MB:
			y = s->lane.metal.process();
			break;
		case Cr78::TB:
			y = s->lane.tambourine.process(nz);
			break;
		case Cr78::GU:
			y = s->lane.guiro.process();
			break;
		}
		const float v = static_cast<float>(y) * g;
		out[i] = (v > -8.0f && v < 8.0f) ? v : 0.0f; // also catches NaN, as cr78_render does
	}
}

} // namespace deluge::dsp::drum_synth
