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

// Chord recognition: a port of Tonal's Chord.detect (https://github.com/tonaljs/tonal,
// @tonaljs/chord-detect 4.12.0, MIT licence, Copyright (c) 2015 danigb) and its chord
// dictionary (@tonaljs/chord-type, generated into chord_types_data.inc). It names a set
// of notes as a chord symbol: extensions and tensions ("Cm7b9", "C7#11(13)"), inversions
// as slash chords ("Cmaj7/E") and chords without their fifth ("Cmaj7no5").
//
// The port keeps Tonal's algorithm and ranking so its results can be checked against
// Tonal's own (see tests/unit/chord_detect_tests.cpp). Note spelling is added on top:
// with a scale set, notes are spelled in that key (Bb in F major, A# in B major).

#pragma once

#include <cstddef>
#include <cstdint>

class MusicalKey;

namespace deluge::chord_detect {

/// A note name: letter 0-6 (C D E F G A B) and alteration in semitones (-1 = flat, 1 = sharp)
struct SpelledNote {
	uint8_t letter;
	int8_t alt;
	bool operator==(const SpelledNote& other) const = default;
	/// Pitch class 0-11
	int32_t pc() const;
	/// Writes the name, e.g. "C#", "Bb", "Fx" is written "F##". buffer needs 4 chars.
	void name(char* buffer) const;
};

constexpr size_t kMaxChordNameLength = 32;
constexpr size_t kMaxChordResults = 64;

struct ChordReading {
	char name[kMaxChordNameLength];
	/// Tonal's weight times 1000 (1000 = a chord over its own root)
	int32_t weight;
	/// Pitch class of the chord's root
	int8_t rootPc;
	/// The chord type's symbol ("M", "m7"...); null for a chord type with tensions
	const char* symbol;
};

/// Tonal's Chord.detect. notes[0] is the bass; duplicates are allowed. Writes the readings,
/// best first (stable, as Tonal sorts them), and returns how many there are (0 if none).
size_t detect(const SpelledNote* notes, size_t count, ChordReading* out, size_t maxOut);

/// Spells pitch classes: in the given key, or with sharps (as the Deluge names notes) without one.
class Speller {
public:
	/// No key: sharps
	Speller();
	/// rootPc 0-11, modeNotes = semitones over the root, bit n for n semitones (bit 0 always set)
	Speller(int32_t rootPc, uint16_t modeNotes);
	SpelledNote spell(int32_t pc) const;

private:
	SpelledNote spelling[12];
};

/// Names the chord of MIDI notes in any order (the lowest is the bass). key may be null
/// (no scale: sharps). The best reading wins; among readings as good as it, the first whose
/// root is in the scale. A plain major triad is written as its root, "C" or "C/E", not Tonal's
/// "CM". Returns false, writing nothing, if fewer than two pitch classes
/// are given or no chord matches.
bool nameChord(const int32_t* noteCodes, size_t count, const MusicalKey* key, char* out, size_t outSize);

} // namespace deluge::chord_detect
