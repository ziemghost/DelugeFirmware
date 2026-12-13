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

// Port of @tonaljs/chord-detect 4.12.0 (MIT licence, Copyright (c) 2015 danigb). The
// structure and the comments on the ranking follow Tonal's packages/chord-detect/index.ts.

#include "model/scale/chord_detect.h"
#include "model/scale/musical_key.h"
#include <climits>
#include <cstring>

namespace deluge::chord_detect {

namespace {

struct Interval {
	uint8_t num;  // 1 = unison, 3 = third, 9 = ninth...
	char quality; // 'P', 'M', 'm', 'A', 'd'
};

struct ChordType {
	const char* symbol; // aliases[0] in Tonal
	const char* keys;   // "|alias|alias|full name|": the names Tonal's ChordType.get finds it by
	uint16_t mask;      // bit n: n semitones over the root
	uint8_t numIntervals;
	Interval intervals[7];
};

constexpr ChordType kChordTypes[] = {
#include "model/scale/chord_types_data.inc"
};
constexpr size_t kNumChordTypes = sizeof(kChordTypes) / sizeof(kChordTypes[0]);

constexpr int8_t kNaturalPc[7] = {0, 2, 4, 5, 7, 9, 11};
constexpr char kLetters[] = "CDEFGAB";

// Weights times 1000, as integers so ties sort the same as Tonal's doubles
constexpr int32_t kWeight = 1000;
// A reading without its perfect fifth goes after the inversions that have
// every note, and before the unusual readings
constexpr int32_t kNoFifth = 400;
// A chord type with tensions over the bass: with one tension on a chord of one
// root (Cm7b9) it goes before the inversions, since the bass is the root by
// default; with more tensions (C7sus4#9b13), or on a chord that is usually an
// inversion of another (see isRootless), after the inversions that have
// every note (Fm11/C, C7b9/E), and before the readings without a fifth and the
// unusual ones
constexpr int32_t kComposedOne = 600;
constexpr int32_t kComposedMore = 450;

constexpr uint16_t kAnyThird = (1 << 3) | (1 << 4);
constexpr uint16_t kPerfectFifth = 1 << 7;
constexpr uint16_t kAnySeventh = (1 << 10) | (1 << 11);

int32_t semitones(Interval ivl) {
	constexpr int8_t kMajorSemitones[7] = {0, 2, 4, 5, 7, 9, 11};
	int32_t step = (ivl.num - 1) % 7;
	int32_t octaves = (ivl.num - 1) / 7;
	bool perfectable = step == 0 || step == 3 || step == 4;
	int32_t alt = 0;
	switch (ivl.quality) {
	case 'A':
		alt = 1;
		break;
	case 'm':
		alt = -1;
		break;
	case 'd':
		alt = perfectable ? -1 : -2;
		break;
	default:
		break;
	}
	return kMajorSemitones[step] + alt + 12 * octaves;
}

// The pitch class of an interval: Tonal's interval(name).chroma
int32_t chroma(Interval ivl) {
	return ((semitones(ivl) % 12) + 12) % 12;
}

SpelledNote transpose(SpelledNote note, Interval ivl) {
	int32_t letter = (note.letter + ivl.num - 1) % 7;
	int32_t pc = (note.pc() + semitones(ivl)) % 12;
	int32_t alt = ((pc - kNaturalPc[letter]) % 12 + 12) % 12;
	if (alt > 5) {
		alt -= 12;
	}
	return SpelledNote{static_cast<uint8_t>(letter), static_cast<int8_t>(alt)};
}

// Whether a chord type has an interval within the octave ("13m" counts as "6m")
bool hasSimple(const ChordType& type, uint8_t num, char quality) {
	for (size_t i = 0; i < type.numIntervals; i++) {
		const Interval& ivl = type.intervals[i];
		if (((ivl.num - 1) % 7) + 1 == num && ivl.quality == quality) {
			return true;
		}
	}
	return false;
}

// A chord type that is rarely the name of its notes, adapted from sharp11's
// "reasonable" test:
//
// - No perfect fifth, unless the name states an altered one (a diminished
//   fifth with a minor third or a seventh, an augmented fifth without a minor
//   third) or it's a dominant chord without its fifth (C7no5, C7b13).
//   E G C is C/E, not Em#5; C F Bb Eb is F7sus4/C, not Cquartal.
// - A fifth, a minor third and a minor sixth: E G B C is Cmaj7/E, not Emb6.
// - A sixth with an added fourth and no seventh.
// - A diminished seventh with a major seventh: C Eb Gb A B is B7b9/C, not
//   Co7M7.
bool isUnusual(const ChordType& t) {
	bool third = hasSimple(t, 3, 'M') || hasSimple(t, 3, 'm');
	bool seventh = hasSimple(t, 7, 'M') || hasSimple(t, 7, 'm');
	bool alteredFifth =
	    (hasSimple(t, 5, 'd') && (hasSimple(t, 3, 'm') || seventh)) || (hasSimple(t, 5, 'A') && !hasSimple(t, 3, 'm'));
	bool dominant = hasSimple(t, 3, 'M') && hasSimple(t, 7, 'm');
	return (!hasSimple(t, 5, 'P') && !alteredFifth && !dominant)
	       || ((hasSimple(t, 5, 'P') || hasSimple(t, 5, 'd')) && hasSimple(t, 3, 'm') && hasSimple(t, 6, 'm'))
	       || (third && !seventh && hasSimple(t, 6, 'M') && hasSimple(t, 4, 'P'))
	       || (hasSimple(t, 5, 'd') && hasSimple(t, 6, 'M') && hasSimple(t, 7, 'M'));
}

// Chords that are usually read as another chord's inversion or upper notes:
// the diminished seventh (the 7b9 without its root: E G Bb Db C is C7b9/E),
// sixth chords (C Eb G A is Am7b5/C) and augmented ones (C E G# is also E+/C)
bool isRootless(const ChordType& t) {
	bool seventh = hasSimple(t, 7, 'M') || hasSimple(t, 7, 'm');
	return hasSimple(t, 7, 'd') || hasSimple(t, 5, 'A') || (hasSimple(t, 6, 'M') && !seventh);
}

bool hasThirdFifthAndSeventh(const ChordType& t) {
	return (t.mask & kAnyThird) && (t.mask & kPerfectFifth) && (t.mask & kAnySeventh);
}

// A chord type that can take tensions: a third (or a suspension) and a
// seventh (or a sixth), not an added-tone type (C7add6#11 is C7#11(13)), not
// an unusual reading
bool isComposable(const ChordType& t) {
	// Tonal checks whether any alias contains "add" (a full name with "added" always has one too)
	if (strstr(t.keys, "add") != nullptr) {
		return false;
	}
	bool third = hasSimple(t, 3, 'M') || hasSimple(t, 3, 'm') || hasSimple(t, 4, 'P') || hasSimple(t, 2, 'M');
	bool seventh = hasSimple(t, 7, 'M') || hasSimple(t, 7, 'm') || hasSimple(t, 7, 'd') || hasSimple(t, 6, 'M');
	return third && seventh && !isUnusual(t);
}

// Whether a name is one Tonal's ChordType.get knows
bool isChordTypeName(const char* name, size_t length) {
	char key[kMaxChordNameLength + 2];
	if (length + 3 > sizeof(key)) {
		return false;
	}
	key[0] = '|';
	memcpy(key + 1, name, length);
	key[length + 1] = '|';
	key[length + 2] = 0;
	for (const ChordType& t : kChordTypes) {
		if (strstr(t.keys, key) != nullptr) {
			return true;
		}
	}
	return false;
}

// The tensions a chord type can add, by semitones over the root: altered ones
// are written bare (C7b9), natural ones in parentheses (C7(13))
const char* tensionName(int32_t semitones) {
	switch (semitones) {
	case 1:
		return "b9";
	case 2:
		return "9";
	case 3:
		return "#9";
	case 5:
		return "11";
	case 6:
		return "#11";
	case 8:
		return "b13";
	case 9:
		return "13";
	default:
		return nullptr;
	}
}

// An altered tension is written instead of the natural one of its degree
// (`b9` replaces `9`), so a chord can't name both: the degree of each tension
// and whether it's natural
struct Degree {
	int8_t degree; // 0: none
	bool natural;
};
Degree degreeOf(int32_t semitones) {
	switch (semitones) {
	case 1:
		return {9, false};
	case 2:
		return {9, true};
	case 3:
		return {9, false};
	case 5:
		return {11, true};
	case 6:
		return {11, false};
	case 8:
		return {13, false};
	case 9:
		return {13, true};
	default:
		return {0, false};
	}
}

class NameBuilder {
public:
	explicit NameBuilder(char* buffer) : buffer_(buffer) { buffer_[0] = 0; }
	void add(const char* text) {
		size_t room = kMaxChordNameLength - 1 - length_;
		size_t n = strlen(text);
		if (n > room) {
			n = room;
		}
		memcpy(buffer_ + length_, text, n);
		length_ += n;
		buffer_[length_] = 0;
	}
	void add(SpelledNote note) {
		char name[4];
		note.name(name);
		add(name);
	}
	size_t length() const { return length_; }

private:
	char* buffer_;
	size_t length_ = 0;
};

struct Tensions {
	int8_t semitones[11];
	bool natural[11];
	uint8_t count;
	uint8_t naturalCount;
};

// The notes that aren't in the base, as tensions, or false if one isn't a
// tension or a degree would be both natural and altered
bool tensionsOver(uint16_t notes, const ChordType& base, Tensions& out) {
	out.count = 0;
	out.naturalCount = 0;
	// the degrees of the base's own tensions, and of the ones added
	Degree degrees[20];
	size_t numDegrees = 0;
	for (size_t i = 0; i < base.numIntervals; i++) {
		if (base.intervals[i].num >= 9) {
			Degree d = degreeOf(chroma(base.intervals[i]));
			if (d.degree) {
				degrees[numDegrees++] = d;
			}
		}
	}
	for (int32_t s = 1; s < 12; s++) {
		uint16_t bit = 1 << s;
		if (!(notes & bit) || (base.mask & bit)) {
			continue;
		}
		const char* name = tensionName(s);
		if (name == nullptr) {
			return false;
		}
		Degree d = degreeOf(s);
		degrees[numDegrees++] = d;
		out.semitones[out.count] = static_cast<int8_t>(s);
		out.natural[out.count] = d.natural;
		out.count++;
		if (d.natural) {
			out.naturalCount++;
		}
	}
	for (size_t i = 0; i < numDegrees; i++) {
		if (!degrees[i].natural) {
			continue;
		}
		for (size_t j = 0; j < numDegrees; j++) {
			if (degrees[j].degree == degrees[i].degree && !degrees[j].natural) {
				return false;
			}
		}
	}
	return true;
}

// A chord type and its tensions as Chord.get reads them: altered tensions
// run on (C7b9) and natural ones in parentheses (C7(13)); all in parentheses
// when running them on would start another chord type (C9(b13), since 9b13
// is a chord type without a fifth)
void written(const char* symbol, const Tensions& tensions, NameBuilder& name) {
	char runOn[kMaxChordNameLength];
	NameBuilder runOnBuilder(runOn);
	runOnBuilder.add(symbol);
	size_t symbolLength = runOnBuilder.length();
	for (size_t i = 0; i < tensions.count; i++) {
		if (!tensions.natural[i]) {
			runOnBuilder.add(tensionName(tensions.semitones[i]));
		}
	}
	bool ambiguous = false;
	for (size_t length = symbolLength + 1; length <= runOnBuilder.length() && !ambiguous; length++) {
		ambiguous = isChordTypeName(runOn, length);
	}
	if (ambiguous) {
		name.add(symbol);
		name.add("(");
		for (size_t i = 0; i < tensions.count; i++) {
			if (i) {
				name.add(",");
			}
			name.add(tensionName(tensions.semitones[i]));
		}
		name.add(")");
		return;
	}
	name.add(runOn);
	if (tensions.naturalCount) {
		name.add("(");
		bool first = true;
		for (size_t i = 0; i < tensions.count; i++) {
			if (tensions.natural[i]) {
				if (!first) {
					name.add(",");
				}
				name.add(tensionName(tensions.semitones[i]));
				first = false;
			}
		}
		name.add(")");
	}
}

// The name of a chroma over a root as a chord type plus tensions. The chord
// type with the most notes wins, then the one with fewer tensions in
// parentheses (C9b13, not C7b6(9)), then the first listed
bool composedName(uint16_t mode, char* nameOut, size_t& tensionCount, bool& rootless) {
	const ChordType* best = nullptr;
	Tensions bestTensions{};
	int32_t bestSize = 0;
	for (const ChordType& t : kChordTypes) {
		if (!isComposable(t)) {
			continue;
		}
		if ((t.mask & mode) != t.mask || t.mask == mode) {
			continue;
		}
		Tensions tensions{};
		if (!tensionsOver(mode, t, tensions)) {
			continue;
		}
		int32_t size = __builtin_popcount(t.mask);
		if (best == nullptr || size > bestSize
		    || (size == bestSize && tensions.naturalCount < bestTensions.naturalCount)) {
			best = &t;
			bestTensions = tensions;
			bestSize = size;
		}
	}
	if (best == nullptr) {
		return false;
	}
	NameBuilder name(nameOut);
	written(best->symbol, bestTensions, name);
	tensionCount = bestTensions.count;
	rootless = isRootless(*best);
	return true;
}

class Matcher {
public:
	Matcher(const SpelledNote* notes, size_t count, ChordReading* out, size_t maxOut)
	    : notes_(notes), count_(count), out_(out), maxOut_(maxOut) {}

	size_t run() {
		tonic_ = notes_[0];
		int32_t tonicPc = tonic_.pc();
		uint16_t set = 0;
		for (size_t i = 0; i < count_; i++) {
			int32_t pc = notes_[i].pc();
			if (!(set & (1 << pc))) {
				named_[pc] = notes_[i]; // the first spelling of each pitch class names it
			}
			set |= 1 << pc;
		}

		// every rotation of the set (Tonal's Pcset.modes(notes, false)); only the ones on a
		// note of the set can match, since every chord type has its root
		for (int32_t index = 0; index < 12; index++) {
			if (!(set & (1 << index))) {
				continue;
			}
			uint16_t mode = ((set >> index) | (set << (12 - index))) & 0xfff;

			const ChordType* types[kNumChordTypes];
			size_t numTypes = 0;
			for (const ChordType& t : kChordTypes) {
				if (t.mask == mode) {
					types[numTypes++] = &t;
				}
			}
			add(types, numTypes, index, kWeight, "");

			// A chord with a third and a seventh is often played without its perfect
			// fifth: C E B is Cmaj7no5. Notes with a name of their own keep it
			size_t withoutFifthCount = 0;
			if (numTypes == 0) {
				uint16_t fifth = mode | kPerfectFifth;
				for (const ChordType& t : kChordTypes) {
					if (hasThirdFifthAndSeventh(t) && t.mask == fifth) {
						types[withoutFifthCount++] = &t;
					}
				}
				add(types, withoutFifthCount, index, kNoFifth * kWeight / 1000, "no5");
			}

			// Notes with no chord type over the bass: a chord type plus tensions
			if (index == tonicPc && numTypes == 0 && withoutFifthCount == 0) {
				char composed[kMaxChordNameLength];
				size_t tensions = 0;
				bool rootless = false;
				if (composedName(mode, composed, tensions, rootless)) {
					ChordReading* reading = next();
					if (reading != nullptr) {
						NameBuilder name(reading->name);
						name.add(tonic_);
						name.add(composed);
						reading->weight =
						    ((tensions == 1 && !rootless) ? kComposedOne : kComposedMore) * kWeight / 1000;
						reading->rootPc = static_cast<int8_t>(tonicPc);
						reading->symbol = nullptr;
					}
				}
			}
		}

		// Stable sort, best first, as Tonal's Array.sort
		for (size_t i = 1; i < found_; i++) {
			ChordReading reading = out_[i];
			size_t j = i;
			while (j > 0 && out_[j - 1].weight < reading.weight) {
				out_[j] = out_[j - 1];
				j--;
			}
			out_[j] = reading;
		}
		return found_;
	}

private:
	ChordReading* next() { return found_ < maxOut_ ? &out_[found_++] : nullptr; }

	bool given(SpelledNote note) const {
		for (size_t i = 0; i < count_; i++) {
			if (notes_[i] == note) {
				return true;
			}
		}
		return false;
	}

	void add(const ChordType** types, size_t numTypes, int32_t index, int32_t readingWeight, const char* suffix) {
		if (numTypes == 0) {
			return;
		}
		SpelledNote baseNote = named_[index];

		// Types with the same notes but other spellings: the type that spells
		// more of the given notes goes first (Eb G B D is Ebmaj7#5, not EbM7b6)
		int32_t spelled[kNumChordTypes];
		for (size_t i = 0; i < numTypes; i++) {
			spelled[i] = 0;
			for (size_t k = 0; k < types[i]->numIntervals; k++) {
				spelled[i] += given(transpose(baseNote, types[i]->intervals[k]));
			}
		}
		for (size_t i = 1; i < numTypes; i++) {
			const ChordType* t = types[i];
			int32_t s = spelled[i];
			size_t j = i;
			while (j > 0 && spelled[j - 1] < s) {
				types[j] = types[j - 1];
				spelled[j] = spelled[j - 1];
				j--;
			}
			types[j] = t;
			spelled[j] = s;
		}

		// Unusual readings go after the others, inversions included, unless the
		// same notes over the same root have a usual name too
		bool allUnusual = true;
		for (size_t i = 0; i < numTypes; i++) {
			allUnusual = allUnusual && isUnusual(*types[i]);
		}
		int32_t rarity = allUnusual ? 100 : 1000;

		bool isInversion = index != tonic_.pc();
		for (size_t i = 0; i < numTypes; i++) {
			ChordReading* reading = next();
			if (reading == nullptr) {
				return;
			}
			NameBuilder name(reading->name);
			name.add(baseNote);
			name.add(types[i]->symbol);
			name.add(suffix);
			int32_t weight = rarity * readingWeight / 1000;
			if (isInversion) {
				name.add("/");
				name.add(tonic_);
				weight /= 2;
			}
			reading->weight = weight;
			reading->rootPc = static_cast<int8_t>(index);
			reading->symbol = types[i]->symbol;
		}
	}

	const SpelledNote* notes_;
	size_t count_;
	ChordReading* out_;
	size_t maxOut_;
	size_t found_ = 0;
	SpelledNote tonic_{};
	SpelledNote named_[12]{};
};

} // namespace

int32_t SpelledNote::pc() const {
	return ((kNaturalPc[letter % 7] + alt) % 12 + 12) % 12;
}

void SpelledNote::name(char* buffer) const {
	size_t i = 0;
	buffer[i++] = kLetters[letter % 7];
	int32_t a = alt;
	while (a > 0 && i < 3) {
		buffer[i++] = '#';
		a--;
	}
	while (a < 0 && i < 3) {
		buffer[i++] = 'b';
		a++;
	}
	buffer[i] = 0;
}

size_t detect(const SpelledNote* notes, size_t count, ChordReading* out, size_t maxOut) {
	if (count == 0 || maxOut == 0) {
		return 0;
	}
	return Matcher(notes, count, out, maxOut).run();
}

namespace {

SpelledNote sharpSpelling(int32_t pc) {
	constexpr uint8_t kLetterOf[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
	uint8_t letter = kLetterOf[pc];
	return {letter, static_cast<int8_t>(pc - kNaturalPc[letter])};
}

SpelledNote flatSpelling(int32_t pc) {
	constexpr uint8_t kLetterOf[12] = {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
	uint8_t letter = kLetterOf[pc];
	return {letter, static_cast<int8_t>(pc - kNaturalPc[letter])};
}

int8_t altFor(int32_t pc, int32_t letter) {
	int32_t alt = ((pc - kNaturalPc[letter]) % 12 + 12) % 12;
	return static_cast<int8_t>(alt > 5 ? alt - 12 : alt);
}

} // namespace

Speller::Speller() {
	for (int32_t pc = 0; pc < 12; pc++) {
		spelling[pc] = sharpSpelling(pc);
	}
}

Speller::Speller(int32_t rootPc, uint16_t modeNotes) {
	rootPc = ((rootPc % 12) + 12) % 12;
	modeNotes |= 1;
	int32_t degrees[12];
	int32_t numDegrees = 0;
	for (int32_t s = 0; s < 12; s++) {
		if (modeNotes & (1 << s)) {
			degrees[numDegrees++] = s;
		}
	}

	// Flats or sharps for the notes the scale doesn't spell: from the key signature of the
	// major key (of the relative major for a scale with a minor third)
	int32_t majorPc = (modeNotes & (1 << 3)) && !(modeNotes & (1 << 4)) ? (rootPc + 3) % 12 : rootPc;
	constexpr bool kFlatKey[12] = {false, true, false, true, false, true, false, false, true, false, true, false};
	bool flats = kFlatKey[majorPc];

	for (int32_t pc = 0; pc < 12; pc++) {
		spelling[pc] = flats ? flatSpelling(pc) : sharpSpelling(pc);
	}

	if (numDegrees != 7) {
		return;
	}

	// A seven-note scale gets one letter per degree: try the root on each letter it can be
	// spelled with and keep the spelling with the fewest accidentals (Db major, not C# major)
	int32_t bestCost = INT32_MAX;
	SpelledNote best[7];
	for (int32_t rootLetter = 0; rootLetter < 7; rootLetter++) {
		int8_t rootAlt = altFor(rootPc, rootLetter);
		if (rootAlt < -1 || rootAlt > 1) {
			continue;
		}
		SpelledNote candidate[7];
		int32_t cost = 0;
		for (int32_t d = 0; d < 7; d++) {
			int32_t letter = (rootLetter + d) % 7;
			int8_t alt = altFor((rootPc + degrees[d]) % 12, letter);
			candidate[d] = {static_cast<uint8_t>(letter), alt};
			int32_t a = alt < 0 ? -alt : alt;
			cost += a > 1 ? 10 * a : a; // double sharps and flats only when there's no other way
		}
		// on a tie (F# / Gb major), sharps unless the key signature is a flat one
		if (cost < bestCost || (cost == bestCost && flats && rootAlt < 0)) {
			bestCost = cost;
			memcpy(best, candidate, sizeof(best));
		}
	}
	for (int32_t d = 0; d < 7; d++) {
		spelling[(rootPc + degrees[d]) % 12] = best[d];
	}
}

SpelledNote Speller::spell(int32_t pc) const {
	return spelling[((pc % 12) + 12) % 12];
}

bool nameChord(const int32_t* noteCodes, size_t count, const MusicalKey* key, char* out, size_t outSize) {
	constexpr size_t kMaxNotes = 32;
	if (count == 0 || outSize == 0) {
		return false;
	}
	if (count > kMaxNotes) {
		count = kMaxNotes;
	}

	Speller speller = key != nullptr ? Speller(key->rootNote, key->modeNotes.toBits()) : Speller();

	// bass first
	size_t lowest = 0;
	uint16_t pcs = 0;
	for (size_t i = 0; i < count; i++) {
		if (noteCodes[i] < noteCodes[lowest]) {
			lowest = i;
		}
		pcs |= 1 << (((noteCodes[i] % 12) + 12) % 12);
	}
	if (__builtin_popcount(pcs) < 2) {
		return false;
	}
	SpelledNote notes[kMaxNotes];
	notes[0] = speller.spell(noteCodes[lowest]);
	size_t n = 1;
	for (size_t i = 0; i < count; i++) {
		if (i != lowest) {
			notes[n++] = speller.spell(noteCodes[i]);
		}
	}

	static ChordReading readings[kMaxChordResults];
	size_t found = detect(notes, n, readings, kMaxChordResults);
	if (found == 0) {
		return false;
	}

	const ChordReading* chosen = &readings[0];
	if (key != nullptr) {
		int32_t rootPc = ((key->rootNote % 12) + 12) % 12;
		for (size_t i = 0; i < found && readings[i].weight == readings[0].weight; i++) {
			int32_t interval = ((readings[i].rootPc - rootPc) % 12 + 12) % 12;
			if (key->modeNotes.has(static_cast<int8_t>(interval))) {
				chosen = &readings[i];
				break;
			}
		}
	}

	char name[kMaxChordNameLength];
	strcpy(name, chosen->name);
	if (chosen->symbol != nullptr && strcmp(chosen->symbol, "M") == 0) {
		// drop the "M" after the root's name (letter and accidentals)
		size_t at = 1;
		while (name[at] == '#' || name[at] == 'b') {
			at++;
		}
		memmove(name + at, name + at + 1, strlen(name + at + 1) + 1);
	}
	strncpy(out, name, outSize - 1);
	out[outSize - 1] = 0;
	return true;
}

} // namespace deluge::chord_detect
