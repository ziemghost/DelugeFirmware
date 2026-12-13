// The parts of stmlib (https://github.com/pichenettes/stmlib) that the TR-808 voices use.
//
// Copyright 2012 Emilie Gillet.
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
//
// Changes for the Deluge: only what the drum models need is kept; SemitonesToRatio uses exp2f
// instead of stmlib's lookup tables, and the sample rate is the Deluge's 44.1 kHz.

#pragma once

#include <cmath>
#include <cstdint>

namespace deluge::dsp::tr808::mi {

constexpr float kSampleRate = 44100.0f;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kPi3 = kPi * kPi * kPi;
constexpr float kPi5 = kPi3 * kPi * kPi;
constexpr float kPi7 = kPi5 * kPi * kPi;
constexpr float kPi9 = kPi7 * kPi * kPi;
constexpr float kPi11 = kPi9 * kPi * kPi;

inline void onePole(float& out, float in, float coefficient) {
	out += coefficient * (in - out);
}

inline float constrain(float x, float lo, float hi) {
	return x < lo ? lo : (x > hi ? hi : x);
}

inline float semitonesToRatio(float semitones) {
	return exp2f(semitones * (1.0f / 12.0f));
}

inline float softLimit(float x) {
	return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

inline float softClip(float x) {
	if (x < -3.0f) {
		return -1.0f;
	}
	if (x > 3.0f) {
		return 1.0f;
	}
	return softLimit(x);
}

class Random {
public:
	static float getFloat() {
		state_ = state_ * 1664525L + 1013904223L;
		return static_cast<float>(state_) / 4294967296.0f;
	}

private:
	static inline uint32_t state_ = 0x21;
};

enum class Freq { DIRTY, FAST, ACCURATE };
enum class Mode { LOW_PASS, BAND_PASS, HIGH_PASS };

template <Freq approximation>
inline float tanApprox(float f) {
	if constexpr (approximation == Freq::DIRTY) {
		// Optimized for frequencies below 8kHz.
		const float a = 3.736e-01f * kPi3;
		return f * (kPi + a * f * f);
	}
	else if constexpr (approximation == Freq::FAST) {
		const float a = 3.260e-01f * kPi3;
		const float b = 1.823e-01f * kPi5;
		float f2 = f * f;
		return f * (kPi + f2 * (a + b * f2));
	}
	else {
		const float a = 3.333314036e-01f * kPi3;
		const float b = 1.333923995e-01f * kPi5;
		const float c = 5.33740603e-02f * kPi7;
		const float d = 2.900525e-03f * kPi9;
		const float e = 9.5168091e-03f * kPi11;
		float f2 = f * f;
		return f * (kPi + f2 * (a + f2 * (b + f2 * (c + f2 * (d + f2 * e)))));
	}
}

/// stmlib::Svf: state variable filter, f in cycles per sample
class Svf {
public:
	void init() {
		setFQ<Freq::DIRTY>(0.01f, 100.0f);
		reset();
	}
	void reset() { state1_ = state2_ = 0.0f; }

	template <Freq approximation>
	void setFQ(float f, float resonance) {
		g_ = tanApprox<approximation>(f);
		r_ = 1.0f / resonance;
		h_ = 1.0f / (1.0f + r_ * g_ + g_ * g_);
	}

	template <Mode mode>
	float process(float in) {
		float lp, bp, hp;
		step(in, lp, bp, hp);
		return pick<mode>(lp, bp, hp);
	}

	template <Mode mode1, Mode mode2>
	void process(float in, float* out1, float* out2) {
		float lp, bp, hp;
		step(in, lp, bp, hp);
		*out1 = pick<mode1>(lp, bp, hp);
		*out2 = pick<mode2>(lp, bp, hp);
	}

private:
	void step(float in, float& lp, float& bp, float& hp) {
		hp = (in - r_ * state1_ - g_ * state1_ - state2_) * h_;
		bp = g_ * hp + state1_;
		state1_ = g_ * hp + bp;
		lp = g_ * bp + state2_;
		state2_ = g_ * bp + lp;
	}
	template <Mode mode>
	static float pick(float lp, float bp, float hp) {
		if constexpr (mode == Mode::LOW_PASS) {
			return lp;
		}
		else if constexpr (mode == Mode::BAND_PASS) {
			return bp;
		}
		else {
			return hp;
		}
	}

	float g_ = 0.0f;
	float r_ = 0.0f;
	float h_ = 0.0f;
	float state1_ = 0.0f;
	float state2_ = 0.0f;
};

} // namespace deluge::dsp::tr808::mi
