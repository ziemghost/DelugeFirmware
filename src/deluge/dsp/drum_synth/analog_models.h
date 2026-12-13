// TR-808 drum models.
//
// AnalogBassDrum, AnalogSnareDrum and HiHat (with SquareNoise and SwingVCA) are ported from
// Mutable Instruments Plaits (https://github.com/pichenettes/eurorack, plaits/dsp/drums),
// Copyright 2016 Emilie Gillet, MIT licence (below). The "sustain" (free-running) mode of
// the originals is left out. The rimshot/claves, clap, cowbell and maracas models are new,
// built from the same parts the way the 808 circuit builds those voices.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

#pragma once

#include "dsp/drum_synth/mi_dsp.h"
#include <algorithm>
#include <cstddef>

namespace deluge::dsp::tr808 {

using namespace mi;

// Plaits AnalogBassDrum: the 808 bass drum (and, retuned, its toms and congas)
class AnalogBassDrum {
public:
	void init() {
		pulseRemainingSamples_ = 0;
		fmPulseRemainingSamples_ = 0;
		pulse_ = 0.0f;
		pulseHeight_ = 0.0f;
		pulseLp_ = 0.0f;
		fmPulseLp_ = 0.0f;
		retrigPulse_ = 0.0f;
		lpOut_ = 0.0f;
		toneLp_ = 0.0f;
		resonator_.init();
	}

	static float diode(float x) {
		if (x >= 0.0f) {
			return x;
		}
		x *= 2.0f;
		return 0.7f * x / (1.0f + fabsf(x));
	}

	void render(bool trigger, float accent, float f0, float tone, float decay, float attackFmAmount, float selfFmAmount,
	            float* out, size_t size) {
		const int kTriggerPulseDuration = 1.0e-3f * kSampleRate;
		const int kFMPulseDuration = 6.0e-3f * kSampleRate;
		const float kPulseDecayTime = 0.2e-3f * kSampleRate;
		const float kPulseFilterTime = 0.1e-3f * kSampleRate;
		const float kRetrigPulseDuration = 0.05f * kSampleRate;

		const float scale = 0.001f / f0;
		const float q = 1500.0f * semitonesToRatio(decay * 80.0f);
		const float toneF = std::min(4.0f * f0 * semitonesToRatio(tone * 108.0f), 1.0f);
		const float exciterLeak = 0.08f * (tone + 0.25f);

		if (trigger) {
			pulseRemainingSamples_ = kTriggerPulseDuration;
			fmPulseRemainingSamples_ = kFMPulseDuration;
			pulseHeight_ = 3.0f + 7.0f * accent;
			lpOut_ = 0.0f;
		}

		while (size--) {
			// Q39 / Q40
			float pulse = 0.0f;
			if (pulseRemainingSamples_) {
				--pulseRemainingSamples_;
				pulse = pulseRemainingSamples_ ? pulseHeight_ : pulseHeight_ - 1.0f;
				pulse_ = pulse;
			}
			else {
				pulse_ *= 1.0f - 1.0f / kPulseDecayTime;
				pulse = pulse_;
			}

			// C40 / R163 / R162 / D83
			onePole(pulseLp_, pulse, 1.0f / kPulseFilterTime);
			pulse = diode((pulse - pulseLp_) + pulse * 0.044f);

			// Q41 / Q42
			float fmPulse = 0.0f;
			if (fmPulseRemainingSamples_) {
				--fmPulseRemainingSamples_;
				fmPulse = 1.0f;
				// C39 / C52
				retrigPulse_ = fmPulseRemainingSamples_ ? 0.0f : -0.8f;
			}
			else {
				// C39 / R161
				retrigPulse_ *= 1.0f - 1.0f / kRetrigPulseDuration;
			}
			onePole(fmPulseLp_, fmPulse, 1.0f / kPulseFilterTime);

			// Q43 and R170 leakage
			float punch = 0.7f + diode(10.0f * lpOut_ - 1.0f);

			// Q43 / R165
			float attackFm = fmPulseLp_ * 1.7f * attackFmAmount;
			float selfFm = punch * 0.08f * selfFmAmount;
			float f = f0 * (1.0f + attackFm + selfFm);
			f = constrain(f, 0.0f, 0.4f);

			float resonatorOut;
			resonator_.setFQ<Freq::DIRTY>(f, 1.0f + q * f);
			resonator_.process<Mode::BAND_PASS, Mode::LOW_PASS>((pulse - retrigPulse_ * 0.2f) * scale, &resonatorOut,
			                                                    &lpOut_);

			onePole(toneLp_, pulse * exciterLeak + resonatorOut, toneF);

			*out++ = toneLp_;
		}
	}

private:
	int pulseRemainingSamples_;
	int fmPulseRemainingSamples_;
	float pulse_;
	float pulseHeight_;
	float pulseLp_;
	float fmPulseLp_;
	float retrigPulse_;
	float lpOut_;
	float toneLp_;
	Svf resonator_;
};

// Plaits AnalogSnareDrum: the 808 snare
class AnalogSnareDrum {
public:
	static constexpr int kNumModes = 5;

	void init() {
		pulseRemainingSamples_ = 0;
		pulse_ = 0.0f;
		pulseHeight_ = 0.0f;
		pulseLp_ = 0.0f;
		noiseEnvelope_ = 0.0f;
		for (Svf& r : resonator_) {
			r.init();
		}
		noiseFilter_.init();
	}

	void render(bool trigger, float accent, float f0, float tone, float decay, float snappy, float* out, size_t size) {
		const float decayXt = decay * (1.0f + decay * (decay - 1.0f));
		const int kTriggerPulseDuration = 1.0e-3f * kSampleRate;
		const float kPulseDecayTime = 0.1e-3f * kSampleRate;
		const float q = 2000.0f * semitonesToRatio(decayXt * 84.0f);
		const float noiseEnvelopeDecay = 1.0f - 0.0017f * semitonesToRatio(-decay * (50.0f + snappy * 10.0f));
		const float exciterLeak = snappy * (2.0f - snappy) * 0.1f;

		snappy = constrain(snappy * 1.1f - 0.05f, 0.0f, 1.0f);

		if (trigger) {
			pulseRemainingSamples_ = kTriggerPulseDuration;
			pulseHeight_ = 3.0f + 7.0f * accent;
			noiseEnvelope_ = 2.0f;
		}

		static constexpr float kModeFrequencies[kNumModes] = {1.00f, 2.00f, 3.18f, 4.16f, 5.62f};

		float f[kNumModes];
		float gain[kNumModes];

		for (int i = 0; i < kNumModes; ++i) {
			f[i] = std::min(f0 * kModeFrequencies[i], 0.499f);
			resonator_[i].setFQ<Freq::FAST>(f[i], 1.0f + f[i] * (i == 0 ? q : q * 0.25f));
		}

		if (tone < 0.666667f) {
			// 808-style (2 modes)
			tone *= 1.5f;
			gain[0] = 1.5f + (1.0f - tone) * (1.0f - tone) * 4.5f;
			gain[1] = 2.0f * tone + 0.15f;
			std::fill(&gain[2], &gain[kNumModes], 0.0f);
		}
		else {
			// What the 808 could have been if there were extra modes!
			tone = (tone - 0.666667f) * 3.0f;
			gain[0] = 1.5f - tone * 0.5f;
			gain[1] = 2.15f - tone * 0.7f;
			for (int i = 2; i < kNumModes; ++i) {
				gain[i] = tone;
				tone *= tone;
			}
		}

		float fNoise = constrain(f0 * 16.0f, 0.0f, 0.499f);
		noiseFilter_.setFQ<Freq::FAST>(fNoise, 1.0f + fNoise * 1.5f);

		while (size--) {
			// Q45 / Q46
			float pulse = 0.0f;
			if (pulseRemainingSamples_) {
				--pulseRemainingSamples_;
				pulse = pulseRemainingSamples_ ? pulseHeight_ : pulseHeight_ - 1.0f;
				pulse_ = pulse;
			}
			else {
				pulse_ *= 1.0f - 1.0f / kPulseDecayTime;
				pulse = pulse_;
			}

			// R189 / C57 / R190 + C58 / C59 / R197 / R196 / IC14
			onePole(pulseLp_, pulse, 0.75f);

			float shell = 0.0f;
			for (int i = 0; i < kNumModes; ++i) {
				float excitation = i == 0 ? (pulse - pulseLp_) + 0.006f * pulse : 0.026f * pulse;
				shell += gain[i] * (resonator_[i].process<Mode::BAND_PASS>(excitation) + excitation * exciterLeak);
			}
			shell = softClip(shell);

			// C56 / R194 / Q48 / C54 / R188 / D54
			float noise = 2.0f * Random::getFloat() - 1.0f;
			if (noise < 0.0f) {
				noise = 0.0f;
			}
			noiseEnvelope_ *= noiseEnvelopeDecay;
			noise *= noiseEnvelope_ * snappy * 2.0f;

			// C66 / R201 / C67 / R202 / R203 / Q49
			noise = noiseFilter_.process<Mode::BAND_PASS>(noise);

			// IC13
			*out++ = noise + shell * (1.0f - snappy);
		}
	}

private:
	int pulseRemainingSamples_;
	float pulse_;
	float pulseHeight_;
	float pulseLp_;
	float noiseEnvelope_;
	Svf resonator_[kNumModes];
	Svf noiseFilter_;
};

// Plaits HiHat<SquareNoise, SwingVCA, true, twoStageEnvelope>: 808 metallic noise from 6 square
// oscillators, band-passed, through the 808's swing VCA
class HiHat {
public:
	void init() {
		envelope_ = 0.0f;
		noiseClock_ = 0.0f;
		noiseSample_ = 0.0f;
		std::fill(&phase_[0], &phase_[6], 0);
		noiseColorationSvf_.init();
		hpf_.init();
	}

	void render(bool trigger, float accent, float f0, float tone, float decay, float noisiness, bool twoStageEnvelope,
	            float* out, size_t size) {
		const float envelopeDecay = 1.0f - 0.003f * semitonesToRatio(-decay * 84.0f);
		const float cutDecay = 1.0f - 0.0025f * semitonesToRatio(-decay * 36.0f);

		if (trigger) {
			envelope_ = (1.5f + 0.5f * (1.0f - decay)) * (0.3f + 0.7f * accent);
		}

		// Render the metallic noise.
		renderSquareNoise(2.0f * f0, out, size);

		// Apply BPF on the metallic noise.
		float cutoff = 150.0f / kSampleRate * semitonesToRatio(tone * 72.0f);
		cutoff = constrain(cutoff, 0.0f, 16000.0f / kSampleRate);
		noiseColorationSvf_.setFQ<Freq::ACCURATE>(cutoff, 3.0f + 3.0f * tone);
		for (size_t i = 0; i < size; ++i) {
			out[i] = noiseColorationSvf_.process<Mode::BAND_PASS>(out[i]);
		}

		// Not part of the 808 circuit: a variable amount of clocked noise.
		noisiness *= noisiness;
		float noiseF = constrain(f0 * (16.0f + 16.0f * (1.0f - noisiness)), 0.0f, 0.5f);
		for (size_t i = 0; i < size; ++i) {
			noiseClock_ += noiseF;
			if (noiseClock_ >= 1.0f) {
				noiseClock_ -= 1.0f;
				noiseSample_ = Random::getFloat() - 0.5f;
			}
			out[i] += noisiness * (noiseSample_ - out[i]);
		}

		// Apply VCA (SwingVCA).
		for (size_t i = 0; i < size; ++i) {
			envelope_ *= envelope_ > 0.5f || !twoStageEnvelope ? envelopeDecay : cutDecay;
			float s = out[i];
			s *= s > 0.0f ? 4.0f : 0.1f;
			s = s / (1.0f + fabsf(s));
			out[i] = (s + 0.1f) * envelope_;
		}

		hpf_.setFQ<Freq::ACCURATE>(cutoff, 0.5f);
		for (size_t i = 0; i < size; ++i) {
			out[i] = hpf_.process<Mode::HIGH_PASS>(out[i]);
		}
	}

private:
	// Plaits SquareNoise
	void renderSquareNoise(float f0, float* out, size_t size) {
		const float ratios[6] = {// Nominal f0: 414 Hz
		                         1.0f, 1.304f, 1.466f, 1.787f, 1.932f, 2.536f};
		uint32_t increment[6];
		for (int i = 0; i < 6; ++i) {
			float f = f0 * ratios[i];
			if (f >= 0.499f) {
				f = 0.499f;
			}
			increment[i] = static_cast<uint32_t>(f * 4294967296.0f);
		}
		while (size--) {
			uint32_t noise = 0;
			for (int i = 0; i < 6; ++i) {
				phase_[i] += increment[i];
				noise += phase_[i] >> 31;
			}
			*out++ = 0.33f * static_cast<float>(noise) - 1.0f;
		}
	}

	float envelope_;
	float noiseClock_;
	float noiseSample_;
	uint32_t phase_[6];
	Svf noiseColorationSvf_;
	Svf hpf_;
};

// 808 rimshot and claves: bridged-T resonators pinged by a short pulse
class Resonators {
public:
	void init() {
		for (Svf& r : resonator_) {
			r.init();
		}
		hpf_.init();
		pulseRemainingSamples_ = 0;
	}

	/// f in cycles per sample; f[1] <= 0 for a single resonator
	void render(bool trigger, float accent, const float f[2], const float gain[2], float decay, float hpfF, float drive,
	            float* out, size_t size) {
		const float q = 8.0f * semitonesToRatio(decay * 48.0f);
		for (int i = 0; i < 2; ++i) {
			resonator_[i].setFQ<Freq::FAST>(std::min(f[i], 0.45f), q);
		}
		hpf_.setFQ<Freq::FAST>(hpfF, 0.7f);
		if (trigger) {
			pulseRemainingSamples_ = static_cast<int>(0.2e-3f * kSampleRate);
			pulseHeight_ = 0.5f + 0.5f * accent;
		}
		while (size--) {
			float pulse = 0.0f;
			if (pulseRemainingSamples_) {
				--pulseRemainingSamples_;
				pulse = pulseHeight_;
			}
			float s = 0.0f;
			for (int i = 0; i < 2; ++i) {
				if (f[i] > 0.0f) {
					s += gain[i] * resonator_[i].process<Mode::BAND_PASS>(pulse);
				}
			}
			s = softClip(s * drive);
			*out++ = hpf_.process<Mode::HIGH_PASS>(s);
		}
	}

private:
	Svf resonator_[2];
	Svf hpf_;
	int pulseRemainingSamples_;
	float pulseHeight_ = 0.0f;
};

// 808 hand clap: band-passed noise through a sawtooth envelope that fires three times, then
// a longer "reverb" tail
class Clap {
public:
	void init() {
		bp_.init();
		samples_ = 0x7fffffff;
		burst_ = 0.0f;
		tail_ = 0.0f;
	}

	void render(bool trigger, float accent, float f, float decay, float* out, size_t size) {
		const int kBurstSpacing = static_cast<int>(10.0e-3f * kSampleRate);
		const float burstDecay = 1.0f - 1.0f / (2.0e-3f * kSampleRate);
		const float tailDecay = 1.0f - 1.0f / ((0.04f + 0.4f * decay * decay) * kSampleRate);
		bp_.setFQ<Freq::FAST>(std::min(f, 0.45f), 3.0f);
		if (trigger) {
			samples_ = 0;
			gain_ = 0.4f + 0.6f * accent;
			tail_ = 0.0f;
		}
		while (size--) {
			if (samples_ < 4 * kBurstSpacing) {
				if (samples_ % kBurstSpacing == 0) {
					if (samples_ < 3 * kBurstSpacing) {
						burst_ = 1.0f;
					}
					else {
						tail_ = 0.7f;
					}
				}
				samples_++;
			}
			burst_ *= burstDecay;
			tail_ *= tailDecay;
			float noise = 2.0f * Random::getFloat() - 1.0f;
			*out++ = 3.0f * gain_ * bp_.process<Mode::BAND_PASS>(noise) * (burst_ + tail_);
		}
	}

private:
	Svf bp_;
	int samples_;
	float burst_;
	float tail_;
	float gain_ = 1.0f;
};

// 808 cowbell: two square oscillators (540 Hz and 800 Hz) through a band-pass, with a fast
// first decay into a slower one
class Cowbell {
public:
	void init() {
		bp_.init();
		phase_[0] = phase_[1] = 0.0f;
		envelope_ = 0.0f;
	}

	void render(bool trigger, float accent, float ratio, float decay, float* out, size_t size) {
		const float f1 = 540.0f / kSampleRate * ratio;
		const float f2 = 800.0f / kSampleRate * ratio;
		const float fastDecay = 1.0f - 1.0f / (0.01f * kSampleRate);
		const float slowDecay = 1.0f - 1.0f / ((0.05f + 0.5f * decay * decay) * kSampleRate);
		bp_.setFQ<Freq::FAST>(std::min(f2 * 1.1f, 0.45f), 2.5f);
		if (trigger) {
			envelope_ = 0.6f + 0.4f * accent;
		}
		while (size--) {
			phase_[0] += f1;
			if (phase_[0] >= 1.0f) {
				phase_[0] -= static_cast<float>(static_cast<int32_t>(phase_[0]));
			}
			phase_[1] += f2;
			if (phase_[1] >= 1.0f) {
				phase_[1] -= static_cast<float>(static_cast<int32_t>(phase_[1]));
			}
			float s = (phase_[0] < 0.5f ? 0.5f : -0.5f) + (phase_[1] < 0.5f ? 0.5f : -0.5f);
			envelope_ *= envelope_ > 0.3f ? fastDecay : slowDecay;
			*out++ = 1.5f * bp_.process<Mode::BAND_PASS>(s) * envelope_;
		}
	}

private:
	Svf bp_;
	float phase_[2];
	float envelope_;
};

// 808 maracas: high-passed noise with a short envelope
class Maracas {
public:
	void init() {
		hpf_.init();
		envelope_ = 0.0f;
		attack_ = 0.0f;
	}

	void render(bool trigger, float accent, float f, float decay, float* out, size_t size) {
		const float release = 1.0f - 1.0f / ((0.01f + 0.08f * decay) * kSampleRate);
		const float attack = 1.0f / (2.0e-3f * kSampleRate);
		hpf_.setFQ<Freq::FAST>(std::min(f, 0.45f), 0.7f);
		if (trigger) {
			attack_ = 0.0f;
			envelope_ = 0.5f + 0.5f * accent;
		}
		while (size--) {
			if (attack_ < 1.0f) {
				attack_ += attack;
			}
			envelope_ *= release;
			float noise = 2.0f * Random::getFloat() - 1.0f;
			*out++ = hpf_.process<Mode::HIGH_PASS>(noise) * envelope_ * std::min(attack_, 1.0f);
		}
	}

private:
	Svf hpf_;
	float envelope_;
	float attack_;
};

} // namespace deluge::dsp::tr808
