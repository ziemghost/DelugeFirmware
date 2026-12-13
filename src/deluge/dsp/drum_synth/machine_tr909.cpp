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

// 9W9 by A Thousand Details - https://github.com/athousanddetails/schwung-9W9
//
// MODIFIED: this file replaces 9W9's engine (9w9_engine.c) with one voice per Deluge kit row. The
// voice models in w9/ are 9W9's, changed only to cut CPU without changing the sound (marked "Deluge
// port": exponential ramps run as a recurrence, and 1/tanh(drive) is cached). The changes against
// 9W9's engine are:
//  - each voice has its own noise source instead of one shared by the kit;
//  - only the 909's panel knobs (and 9W9's Tune/Tail on the clap and Tune on the rim) are exposed,
//    each mapped over 9W9's pot range with 9W9's default at the knob's centre;
//  - the played note scales the voice's frequencies (the BD's swept base and sweep height, the other
//    voices' Tune);
//  - knobs and pitch act on a drum that's still ringing, as on the hardware (9W9 reads most at the hit);
//  - velocity drives 9W9's accent at Velocity = full; level, drive, distortion, sends, master stages
//    and the hat/cymbal sampler are left to the Deluge.
// Not the original 9W9, and not made or endorsed by A Thousand Details.

#include "dsp/drum_synth/machine_tr909.h"
#include <algorithm>
#include <cmath>
#include <cstring>

// Compiled as C++; the models are C
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#include "dsp/drum_synth/w9/9w9_circuit.h"
#include "dsp/drum_synth/w9/9w9_perc909.h"
#include "dsp/drum_synth/w9/9w9_tom909.h"
#pragma GCC diagnostic pop

namespace deluge::dsp::drum_synth {

namespace tr909_detail {

constexpr float kSr = 44100.0f;

// 9W9's master volume, which its voice levels are balanced against
constexpr float kMasterVolume = 0.35f;
// 9W9's accent: the gain of a full-velocity hit
constexpr float kAccent = 2.0f;

struct TomState {
	w9_bt_t panel;
	w9_tom_t tom;
};

union State {
	w9_bt_t bt;
	TomState tom;
	w9_rim909_t rim;
	w9_clap909_t clap;
};
static_assert(sizeof(State) <= 1024, "TR-909 voice state too big");

// A knob (0-1) over a pot's range, with the default at its centre. Exponential like 9W9's EXP pots.
float knobExp(float k, float lo, float def, float hi) {
	return k >= 0.5f ? def * powf(hi / def, (k - 0.5f) * 2.0f) : def * powf(lo / def, (0.5f - k) * 2.0f);
}
float knobLin(float k, float lo, float def, float hi) {
	return k >= 0.5f ? def + (hi - def) * (k - 0.5f) * 2.0f : def - (def - lo) * (0.5f - k) * 2.0f;
}

struct VoiceInfo {
	size_t numKnobs;
	const char* knobs[3];
};
constexpr VoiceInfo kInfo[kNumTr909Voices] = {
    {3, {"Tune", "Decay", "Attack"}}, // BD
    {3, {"Tune", "Tone", "Snappy"}},  // SD
    {2, {"Tune", "Decay", nullptr}},  // LT
    {2, {"Tune", "Decay", nullptr}},  // MT
    {2, {"Tune", "Decay", nullptr}},  // HT
    {1, {"Tune", nullptr, nullptr}},  // RS
    {2, {"Tune", "Tail", nullptr}},   // CP
};

// Tom pot ranges and defaults (9w9_pots.h, 9w9_engine.c)
struct TomSetup {
	float tuneLo, tuneDef, tuneHi, decayLo, decayDef, decayHi, sweepTime;
};
constexpr TomSetup kToms[3] = {
    {50.0f, 68.0f, 90.0f, 80.0f, 1700.0f, 2600.0f, 200.0f},
    {80.0f, 102.0f, 125.0f, 70.0f, 1050.0f, 2200.0f, 180.0f},
    {110.0f, 132.0f, 170.0f, 60.0f, 1100.0f, 2000.0f, 160.0f},
};

// An exponential ramp in progress, given a new length: it carries on from where it is, at the new rate
void retimeExp(wa_param_t* p, double newSamples) {
	if (p->type != WA_SEG_EXPONENTIAL || newSamples < 1.0) {
		return;
	}
	const double along = p->t0 / p->t1;
	p->t1 = newSamples;
	p->t0 = along * newSamples;
	p->mul = pow(static_cast<double>(p->v1) / static_cast<double>(p->v0), 1.0 / newSamples);
}

// Samples an exponential ramp still has to run (0 if it isn't running)
double remainingExp(const wa_param_t* p) {
	return p->type == WA_SEG_EXPONENTIAL ? p->t1 - p->t0 : 0.0;
}

// A frequency param (constant or ramping) scaled by k
void scaleParam(wa_param_t* p, float k) {
	p->value *= k;
	p->v0 *= k;
	p->v1 *= k;
	p->cur *= k;
}

} // namespace tr909_detail

size_t tr909NumKnobs(Tr909 voice) {
	using namespace tr909_detail;
	return kInfo[static_cast<size_t>(voice) % kNumTr909Voices].numKnobs;
}

const char* tr909KnobName(Tr909 voice, size_t knob) {
	using namespace tr909_detail;
	return knob < 3 ? kInfo[static_cast<size_t>(voice) % kNumTr909Voices].knobs[knob] : nullptr;
}

void Tr909Voice::trigger(Tr909 voice, float velocity, float pitchRatio, const float knobs[3]) {
	using namespace tr909_detail;
	voice_ = voice;
	knobs_[0] = knobs[0];
	knobs_[1] = knobs[1];
	knobs_[2] = knobs[2];
	pitchRatio_ = pitchRatio;
	State* s = reinterpret_cast<State*>(state_);
	memset(s, 0, sizeof(State));
	noise_ = 0xC0FFEEu;
	const float gain = kAccent * velocity;
	const float r = pitchRatio;

	// Defaults from w9_engine_init and the per-hit pinning in w9_engine_trigger
	switch (voice) {
	case Tr909::BD: {
		w9_bt_t* b = &s->bt;
		b->tune = knobLin(knobs[0], 6.0f, 13.0f, 32.0f); // the sweep's time constant, ms
		b->sweep_depth = 0.0f;
		b->pitch_mod = 1.0f;
		b->decay = knobExp(knobs[1], 100.0f, 1380.0f, 4000.0f);
		b->amp_hold = 40.0f;
		b->attack = knobLin(knobs[2], 0.0f, 0.10f, 1.0f);
		b->click_tone = 2500.0f;
		b->drive = 0.2f;
		b->level = 1.0f;
		w9_bt_init(b, kSr);
		b->bd_sweep = 1;
		w9_bt_trigger(b, gain);
		b->bd_base *= r;
		b->bd_df *= r;
		break;
	}
	case Tr909::SD: {
		w9_bt_t* b = &s->bt;
		b->tune = knobExp(knobs[0], 130.0f, 205.0f, 320.0f) * r;
		b->tune2 = b->tune * 1.585f;
		b->osc2_mix = 0.40f;
		b->sweep_depth = 1.045f;
		b->sweep_time = 30.0f;
		b->decay = 340.0f;
		b->attack = 0.0f;
		b->click_tone = 3000.0f;
		b->snappy = knobLin(knobs[2], 0.0f, 0.5f, 1.0f);
		b->noise_decay = knobExp(knobs[1], 300.0f, 1200.0f, 4000.0f);
		b->noise_hp = 1000.0f;
		b->drive = 1.8f;
		b->level = 0.62f;
		w9_bt_init(b, kSr);
		w9_bt_trigger(b, gain);
		break;
	}
	case Tr909::LT:
	case Tr909::MT:
	case Tr909::HT: {
		const TomSetup& t = kToms[static_cast<size_t>(voice) - static_cast<size_t>(Tr909::LT)];
		w9_bt_t* b = &s->tom.panel;
		b->tune = knobExp(knobs[0], t.tuneLo, t.tuneDef, t.tuneHi) * r;
		b->sweep_depth = 1.12f;
		b->sweep_time = t.sweepTime;
		b->decay = knobExp(knobs[1], t.decayLo, t.decayDef, t.decayHi);
		b->attack = 0.18f;
		b->click_tone = 3000.0f;
		b->drive = 2.0f;
		b->level = 0.55f;
		w9_bt_init(b, kSr);
		w9_tom909_init(&s->tom.tom, kSr);
		w9_tom909_trigger(&s->tom.tom, b, gain);
		break;
	}
	case Tr909::RS: {
		w9_rim909_t* v = &s->rim;
		v->tune = knobExp(knobs[0], 150.0f, 210.0f, 300.0f) * r;
		v->tune2 = v->tune * 2.286f;
		v->res = 10.0f;
		v->decay = 200.0f;
		v->noise_mix = 0.35f;
		v->drive = 1.4f;
		v->level = 1.1f;
		w9_rim909_init(v, kSr);
		w9_rim909_trigger(v, gain);
		break;
	}
	case Tr909::CP: {
		w9_clap909_t* v = &s->clap;
		v->tune = knobExp(knobs[0], 650.0f, 950.0f, 1400.0f) * r;
		v->res = 2.0f;
		v->spread = 12.0f;
		v->burst_decay = 50.0f;
		v->tail_decay = knobExp(knobs[1], 120.0f, 345.0f, 1000.0f);
		v->tail_level = 0.58f;
		v->drive = 1.6f;
		v->level = 1.3f;
		w9_clap909_init(v, kSr);
		w9_clap909_trigger(v, gain);
		break;
	}
	}
}

// The hardware's knobs act on a drum that's still ringing, so the same mappings as in trigger() are
// applied to the running models. (9W9 reads most of them at the hit.)
void Tr909Voice::update(const float knobs[3], float pitchRatio) {
	using namespace tr909_detail;
	if (knobs[0] == knobs_[0] && knobs[1] == knobs_[1] && knobs[2] == knobs_[2] && pitchRatio == pitchRatio_) {
		return;
	}
	const float rk = pitchRatio / pitchRatio_; // the change in played pitch
	knobs_[0] = knobs[0];
	knobs_[1] = knobs[1];
	knobs_[2] = knobs[2];
	pitchRatio_ = pitchRatio;
	const float r = pitchRatio;
	const double ms = 0.001 * kSr;
	State* s = reinterpret_cast<State*>(state_);

	switch (voice_) {
	case Tr909::BD: {
		w9_bt_t* b = &s->bt;
		b->tune = knobLin(knobs[0], 6.0f, 13.0f, 32.0f);
		b->bd_mult = expf(-1.0f / (b->tune * static_cast<float>(ms)));
		b->bd_base *= rk;
		b->bd_df *= rk;
		b->decay = knobExp(knobs[1], 100.0f, 1380.0f, 4000.0f);
		if (b->amp_hold_left <= 0) {
			retimeExp(&b->amp, b->decay * ms);
		}
		b->attack = knobLin(knobs[2], 0.0f, 0.10f, 1.0f);
		const double left = b->amp_hold_left > 0 ? b->amp_hold_left + b->decay * ms : remainingExp(&b->amp);
		b->mute_countdown = left + 20.0 * ms;
		break;
	}
	case Tr909::SD: {
		w9_bt_t* b = &s->bt;
		const float tune = knobExp(knobs[0], 130.0f, 205.0f, 320.0f) * r;
		scaleParam(&b->pitch, tune / b->tune);
		b->tune = tune;
		b->tune2 = tune * 1.585f;
		b->noise_decay = knobExp(knobs[1], 300.0f, 1200.0f, 4000.0f);
		// Live, Snappy stays just above 0: the model only counts the noise's hold down while it's above 0, so a
		// hold frozen at 0 would let the noise burst in late if Snappy came back up mid-hit (-80 dB at 1e-4)
		b->snappy = std::max(knobLin(knobs[2], 0.0f, 0.5f, 1.0f), 1.0e-4f);
		double noiseLeft = 0.0;
		if (b->noise_hold > 0) {
			noiseLeft = b->noise_hold + b->noise_decay * 0.7 * ms;
		}
		else if (!b->noise_gated) {
			retimeExp(&b->noise_env, b->noise_decay * 0.7 * ms);
			noiseLeft = remainingExp(&b->noise_env);
		}
		const double shellLeft = remainingExp(&b->amp);
		b->mute_countdown = (noiseLeft > shellLeft ? noiseLeft : shellLeft) + 20.0 * ms;
		break;
	}
	case Tr909::LT:
	case Tr909::MT:
	case Tr909::HT: {
		const TomSetup& t = kToms[static_cast<size_t>(voice_) - static_cast<size_t>(Tr909::LT)];
		w9_bt_t* b = &s->tom.panel;
		const float tune = knobExp(knobs[0], t.tuneLo, t.tuneDef, t.tuneHi) * r;
		scaleParam(&s->tom.tom.pitch, tune / b->tune);
		b->tune = tune;
		b->decay = knobExp(knobs[1], t.decayLo, t.decayDef, t.decayHi);
		retimeExp(&s->tom.tom.env[0], b->decay * ms);
		s->tom.tom.mute_countdown = remainingExp(&s->tom.tom.env[0]) + 60.0 * ms;
		break;
	}
	case Tr909::RS: {
		w9_rim909_t* v = &s->rim;
		v->tune = knobExp(knobs[0], 150.0f, 210.0f, 300.0f) * r;
		v->tune2 = v->tune * 2.286f;
		w9_rim909_retune(v);
		break;
	}
	case Tr909::CP: {
		w9_clap909_t* v = &s->clap;
		v->tune = knobExp(knobs[0], 650.0f, 950.0f, 1400.0f) * r;
		w9_clap909_retune(v);
		v->tail_decay = knobExp(knobs[1], 120.0f, 345.0f, 1000.0f);
		if (v->pulse_index < 4) {
			// The tail isn't armed yet: it starts with the last pulse and reads tail_decay then
			v->mute_countdown = (v->tail_decay + v->spread * 4.0f + 40.0f) * ms;
		}
		else {
			retimeExp(&v->tail, v->tail_decay * ms);
			const double burstLeft = remainingExp(&v->burst);
			const double tailLeft = remainingExp(&v->tail);
			v->mute_countdown = (tailLeft > burstLeft ? tailLeft : burstLeft) + 40.0 * ms;
		}
		break;
	}
	}
}

void Tr909Voice::render(float* out, size_t n) {
	using namespace tr909_detail;
	State* s = reinterpret_cast<State*>(state_);
	wa_noise_t noise{noise_};
	for (size_t i = 0; i < n; i++) {
		const float nz = wa_noise_tick(&noise);
		float y;
		switch (voice_) {
		case Tr909::LT:
		case Tr909::MT:
		case Tr909::HT:
			y = w9_tom909_render(&s->tom.tom, &s->tom.panel, nz);
			break;
		case Tr909::RS:
			y = w9_rim909_render(&s->rim, nz);
			break;
		case Tr909::CP:
			y = w9_clap909_render(&s->clap, nz);
			break;
		default:
			y = w9_bt_render(&s->bt, nz);
			break;
		}
		out[i] = y * kMasterVolume;
	}
	noise_ = noise.state;
}

} // namespace deluge::dsp::drum_synth
