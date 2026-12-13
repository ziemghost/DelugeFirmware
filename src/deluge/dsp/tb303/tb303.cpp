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

// Community fork: the TB-303 engine's Deluge side. See tb303.h.
//
// This file is built on its own (not in the dsp library's unity build, see dsp/CMakeLists.txt) because it also
// compiles the vendored Open303 sources, whose macros (PI, INLINE, ...) and helpers must not leak into other files.

#include "dsp/tb303/tb303.h"
#include "definitions.h"
#include "modulation/params/param.h"
#include <cmath>
#include <cstring>
#include <new>

// Open303 by Robin Schmidt, MIT licence (open303/LICENSE.txt), modified for the Deluge: see the "Deluge port"
// comments in these files
#include "dsp/tb303/open303/GlobalFunctions.cpp"
#include "dsp/tb303/open303/rosic_AnalogEnvelope.cpp"
#include "dsp/tb303/open303/rosic_BiquadFilter.cpp"
#include "dsp/tb303/open303/rosic_BlendOscillator.cpp"
#include "dsp/tb303/open303/rosic_Complex.cpp"
#include "dsp/tb303/open303/rosic_DecayEnvelope.cpp"
#include "dsp/tb303/open303/rosic_EllipticQuarterBandFilter.cpp"
#include "dsp/tb303/open303/rosic_FourierTransformerRadix2.cpp"
#include "dsp/tb303/open303/rosic_FunctionTemplates.cpp"
#include "dsp/tb303/open303/rosic_LeakyIntegrator.cpp"
#include "dsp/tb303/open303/rosic_MipMappedWaveTable.cpp"
#include "dsp/tb303/open303/rosic_NumberManipulations.cpp"
#include "dsp/tb303/open303/rosic_OnePoleFilter.cpp"
#include "dsp/tb303/open303/rosic_Open303.cpp"
#include "dsp/tb303/open303/rosic_RealFunctions.cpp"
#include "dsp/tb303/open303/rosic_TeeBeeFilter.cpp"

namespace deluge::dsp::tb303 {

namespace {

constexpr double kSampleRate = 44100.0;
constexpr size_t kPoolSize = 16;

// Open303's plugin ranges (Open303VST.cpp), as 0-1 knob positions
constexpr double kCutoffMin = 314.0;
constexpr double kCutoffMax = 2394.0;
constexpr double kDecayMin = 200.0;
constexpr double kDecayMax = 2000.0;
// Open303's plugin defaults, as 0-1 knob positions
constexpr float kDefaultCutoff = 0.2290f; // 500 Hz
constexpr float kDefaultResonance = 0.5f;
constexpr float kDefaultKnobs[kNumEngineParams] = {
    0.25f,  // Env Mod 25%
    0.301f, // Decay 400 ms
    0.5f,   // Accent 50%
    0.85f,  // Waveform: mostly square, as Open303's default
};
// Open303's plugin default volume, -6 dB, then an output gain that keeps loud settings (full resonance and
// accent: about 2x the default level) near full scale (the most extreme corners clip); defaults peak around -5 dBFS
constexpr double kVolumeDb = -6.0;
constexpr float kOutputGain = 0.45f;

// After the release has ended, the filters and the amp's declicker still ring a little: keep rendering this long
constexpr uint32_t kTailSamples = 2048;
// The shortest note: one released before its first render still plays this long (about 6 ms)
constexpr uint32_t kMinGateSamples = 256;

alignas(8) PLACE_SDRAM_BSS uint8_t sawStorage[sizeof(rosic::MipMappedWaveTable)];
alignas(8) PLACE_SDRAM_BSS uint8_t squareStorage[sizeof(rosic::MipMappedWaveTable)];
rosic::MipMappedWaveTable* sawTable = nullptr;
rosic::MipMappedWaveTable* squareTable = nullptr;
// The last attempt ran out of memory: notes don't retry it (that's some ms of work in the audio routine each time);
// setting up or loading a TB-303 sound does
bool tablesFailed = false;

PLACE_SDRAM_BSS Voice pool[kPoolSize];
bool poolUsed[kPoolSize];

// The params' final values as 0-1 knob positions. Unmodulated, these are exactly the knob positions
float cutoffKnob(int32_t finalValue) {
	// An exp param: the final value is 2x its neutral value (2,000,000) times 2^(octaves), the knob spanning +-5.6
	// octaves
	if (finalValue <= 0) {
		return 0.0f;
	}
	float k = std::log2(static_cast<float>(finalValue) * (1.0f / 4000000.0f)) * (1.0f / 11.2f) + 0.5f;
	return k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
}

float linearKnob(int32_t finalValue) {
	// A linear param with the filter resonance's neutral value: 0 to 2^29 across the knob
	float k = static_cast<float>(finalValue) * (1.0f / 536870912.0f);
	return k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
}

float engineKnob(size_t i, int32_t finalValue) {
	// As the drum synth's: the wave index params are bipolar, the pulse width ones unipolar
	float k = engineParamIsUnipolar(i) ? static_cast<float>(finalValue) * (1.0f / 1073741824.0f)
	                                   : static_cast<float>(finalValue) * (1.0f / 2147483648.0f) + 0.5f;
	return k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
}

int32_t storedFromKnob(float k, bool unipolar) {
	double v = unipolar ? static_cast<double>(k) * 2147483648.0 : (static_cast<double>(k) - 0.5) * 4294967296.0;
	return static_cast<int32_t>(v >= 2147483647.0 ? 2147483647.0 : (v <= -2147483648.0 ? -2147483648.0 : v));
}

rosic::Open303* engineOf(uint8_t* state) {
	return std::launder(reinterpret_cast<rosic::Open303*>(state));
}

} // namespace

int32_t engineParamId(size_t i) {
	namespace params = deluge::modulation::params;
	constexpr int32_t kIds[kNumEngineParams] = {params::LOCAL_OSC_A_WAVE_INDEX, params::LOCAL_OSC_B_WAVE_INDEX,
	                                            params::LOCAL_OSC_A_PHASE_WIDTH, params::LOCAL_OSC_B_PHASE_WIDTH};
	return kIds[i < kNumEngineParams ? i : 0];
}

bool engineParamIsUnipolar(size_t i) {
	return i >= 2;
}

char const* engineParamName(size_t i) {
	constexpr char const* kNames[kNumEngineParams] = {"Env Mod", "Decay", "Accent", "Waveform"};
	return i < kNumEngineParams ? kNames[i] : nullptr;
}

int32_t engineParamDefault(size_t i) {
	return storedFromKnob(kDefaultKnobs[i < kNumEngineParams ? i : 0], engineParamIsUnipolar(i));
}

int32_t defaultCutoffParam() {
	return storedFromKnob(kDefaultCutoff, false);
}

int32_t defaultResonanceParam() {
	return storedFromKnob(kDefaultResonance, false);
}

void ensureTables() {
	if (sawTable != nullptr) {
		return;
	}
	// The tables' FFT helpers allocate their work buffers (about 64 kB each); if memory runs out, the engine stays
	// silent (and this is tried again next time) rather than the exception ending the firmware
	rosic::MipMappedWaveTable* saw = nullptr;
	try {
		saw = new (sawStorage) rosic::MipMappedWaveTable();
		saw->setWaveform(rosic::MipMappedWaveTable::SAW303);
		auto* square = new (squareStorage) rosic::MipMappedWaveTable();
		square->setWaveform(rosic::MipMappedWaveTable::SQUARE303);
		sawTable = saw;
		squareTable = square;
		tablesFailed = false;
	} catch (...) {
		if (saw != nullptr) {
			saw->~MipMappedWaveTable(); // frees its FFT buffers
		}
		sawTable = nullptr;
		squareTable = nullptr;
		tablesFailed = true;
	}
}

void Voice::reset() {
	// A pooled voice may still hold the Open303 of its last note (constructed_); the next trigger reconstructs it.
	// started_ is whether this use's note has started
	pending_ = Pending::NONE;
	accent_ = false;
	started_ = false;
	released_ = false;
	releaseAfterTrigger_ = false;
	releaseCountdown_ = 0;
	tailSamples_ = 0;
}

void Voice::noteOn(int32_t velocity) {
	pending_ = Pending::TRIGGER;
	accent_ = velocity >= 100;
	released_ = false;
	releaseAfterTrigger_ = false;
	releaseCountdown_ = 0;
	tailSamples_ = 0;
}

void Voice::slide(int32_t velocity) {
	if (pending_ == Pending::TRIGGER) {
		// Within the same block as the note-on: it still starts as a new note
		accent_ = velocity >= 100;
		return;
	}
	if (!started_ || released_) {
		noteOn(velocity);
		return;
	}
	pending_ = Pending::SLIDE;
	accent_ = velocity >= 100;
}

void Voice::noteOff() {
	if (released_) {
		return;
	}
	released_ = true;
	if (pending_ == Pending::TRIGGER) {
		// Released before its first render (a very short note): play it, then release it straight away
		releaseAfterTrigger_ = true;
	}
	else if (started_) {
		engineOf(state_)->releaseNote();
	}
}

void Voice::applyParams(const int32_t params[6], bool force) {
	rosic::Open303* e = engineOf(state_);
	float v[6];
	v[0] = cutoffKnob(params[0]);
	v[1] = linearKnob(params[1]);
	for (size_t i = 0; i < kNumEngineParams; i++) {
		v[2 + i] = engineKnob(i, params[2 + i]);
	}
	// Only what changed (the setters do some exp/log work)
	auto changed = [&](size_t i) {
		bool c = force || v[i] != values_[i];
		values_[i] = v[i];
		return c;
	};
	bool cutoff = changed(0);
	if (cutoff) {
		e->setCutoff(rosic::linToExp(v[0], 0.0, 1.0, kCutoffMin, kCutoffMax));
	}
	if (changed(1)) {
		e->setResonance(100.0 * v[1]);
	}
	if (changed(2)) {
		e->setEnvMod(100.0 * v[2]);
	}
	if (changed(3)) {
		e->setDecay(rosic::linToExp(v[3], 0.0, 1.0, kDecayMin, kDecayMax));
	}
	if (changed(4)) {
		e->setAccent(100.0 * v[4]);
	}
	if (changed(5)) {
		e->setWaveform(v[5]);
	}
}

bool Voice::render(float frequency, const int32_t params[6], int32_t* buffer, size_t n) {
	static_assert(sizeof(rosic::Open303) <= kStateSize, "Open303 state too big");
	static_assert(alignof(rosic::Open303) <= 8, "Open303 state misaligned");

	// The Deluge's pitch, limited to what the oscillator plays (it ignores frequencies outside 0-20 kHz)
	double f = frequency;
	if (!(f > 1.0)) {
		f = 1.0;
	}
	else if (f > 19000.0) {
		f = 19000.0;
	}

	if (pending_ == Pending::TRIGGER) {
		if (!tablesFailed) {
			ensureTables(); // normally done already, when the sound was set up
		}
		if (sawTable == nullptr) {
			// Out of memory for the tables: nothing to play
			pending_ = Pending::NONE;
			std::memset(buffer, 0, n * sizeof(int32_t));
			return false;
		}
		rosic::Open303* e;
		if (started_) {
			// Retriggered while it still sounds (a new note on a reused voice, or a note restarted in place): the
			// 303 itself only resets its oscillator and filters when silent, so the sound carries on without a click
			e = engineOf(state_);
			applyParams(params, true);
		}
		else {
			if (constructed_) {
				engineOf(state_)->~Open303();
			}
			e = new (state_) rosic::Open303(sawTable, squareTable);
			constructed_ = true;
			e->setSampleRate(kSampleRate);
			e->setVolume(kVolumeDb);
			applyParams(params, true);
		}
		e->triggerNote(f, accent_);
		started_ = true;
		pending_ = Pending::NONE;
		// A note released before it started still gets a minimal gate (it'd be inaudible otherwise); the release
		// happens below once that has been rendered
		releaseCountdown_ = releaseAfterTrigger_ ? kMinGateSamples : 0;
		releaseAfterTrigger_ = false;
	}
	else if (pending_ == Pending::SLIDE) {
		applyParams(params, false);
		engineOf(state_)->slideToNote(f, accent_);
		pending_ = Pending::NONE;
	}

	if (!started_) {
		std::memset(buffer, 0, n * sizeof(int32_t));
		return !released_;
	}

	rosic::Open303* e = engineOf(state_);
	applyParams(params, false);
	e->setNoteFrequency(f);

	for (size_t i = 0; i < n; i++) {
		double y = e->getSample() * kOutputGain;
		// The filter can't blow up, but -ffast-math and a bug elsewhere could still bring a NaN: don't pass it on
		if (!(y > -1.0)) {
			y = (y < 0.0) ? -1.0 : 0.0;
		}
		else if (y > 1.0) {
			y = 1.0;
		}
		buffer[i] = static_cast<int32_t>(y * 2147483000.0);
	}

	if (releaseCountdown_ > 0) {
		releaseCountdown_ = (releaseCountdown_ > n) ? releaseCountdown_ - static_cast<uint32_t>(n) : 0;
		if (releaseCountdown_ == 0) {
			e->releaseNote();
		}
	}
	else if (released_ && e->releaseHasEnded()) {
		tailSamples_ += n;
		if (tailSamples_ >= kTailSamples) {
			return false;
		}
	}
	return true;
}

Voice* acquireVoice() {
	for (size_t i = 0; i < kPoolSize; i++) {
		if (!poolUsed[i]) {
			poolUsed[i] = true;
			pool[i].reset();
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

} // namespace deluge::dsp::tb303
