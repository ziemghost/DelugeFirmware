#include "CppUTest/TestHarness.h"
#include "model/scale/chord_detect.h"
#include "model/scale/musical_key.h"

#include <cstring>
#include <string>
#include <vector>

using namespace deluge::chord_detect;

namespace {

SpelledNote parseNote(const char* text) {
	const char* letters = "CDEFGAB";
	SpelledNote note{static_cast<uint8_t>(strchr(letters, text[0]) - letters), 0};
	for (const char* p = text + 1; *p; p++) {
		note.alt += (*p == '#') ? 1 : -1;
	}
	return note;
}

// Tonal's Chord.detect(notes).join(",")
std::string detectNames(std::vector<const char*> names) {
	std::vector<SpelledNote> notes;
	for (const char* name : names) {
		notes.push_back(parseNote(name));
	}
	ChordReading readings[kMaxChordResults];
	size_t found = detect(notes.data(), notes.size(), readings, kMaxChordResults);
	std::string out;
	for (size_t i = 0; i < found; i++) {
		if (i) {
			out += ",";
		}
		out += readings[i].name;
	}
	return out;
}

std::string chordOf(std::vector<int32_t> noteCodes, const MusicalKey* key = nullptr) {
	char name[kMaxChordNameLength];
	if (!nameChord(noteCodes.data(), noteCodes.size(), key, name, sizeof(name))) {
		return "";
	}
	return name;
}

MusicalKey keyOf(int16_t root, NoteSet modeNotes) {
	MusicalKey key;
	key.rootNote = root;
	key.modeNotes = modeNotes;
	return key;
}

const NoteSet kMajorScale{0, 2, 4, 5, 7, 9, 11};
const NoteSet kMinorScale{0, 2, 3, 5, 7, 8, 10};

} // namespace

TEST_GROUP(ChordDetectTest){};

// Expected values are Tonal 4.12.0's Chord.detect results
TEST(ChordDetectTest, tonalExamples) {
	CHECK_EQUAL(std::string("D7"), detectNames({"D", "F#", "A", "C"}));
	CHECK_EQUAL(std::string("CM/E,Em#5"), detectNames({"E", "G", "C"}));
	CHECK_EQUAL(std::string("Cm7b9,Eb7add6/C"), detectNames({"C", "Eb", "G", "Bb", "Db"}));
	CHECK_EQUAL(std::string("CmM9#11"), detectNames({"C", "Eb", "G", "B", "D", "F#"}));
	CHECK_EQUAL(std::string("Cmaj7no5"), detectNames({"C", "E", "B"}));
	CHECK_EQUAL(std::string("F7sus4/C,Bbsus24/C,Cquartal"), detectNames({"C", "F", "Bb", "Eb"}));
}

TEST(ChordDetectTest, tensions) {
	CHECK_EQUAL(std::string("C7#11(13)"), detectNames({"C", "E", "G", "Bb", "F#", "A"}));
}

TEST(ChordDetectTest, singleNoteHasNoChord) {
	CHECK_EQUAL(std::string(""), detectNames({"C"}));
	CHECK_EQUAL(std::string(""), chordOf({60, 72}));
}

TEST(ChordDetectTest, nameChordUsesLowestNoteAsBass) {
	CHECK_EQUAL(std::string("C"), chordOf({67, 64, 60}));
	CHECK_EQUAL(std::string("C/E"), chordOf({72, 67, 64}));
	CHECK_EQUAL(std::string("Am7"), chordOf({57, 60, 64, 67}));
	CHECK_EQUAL(std::string("Cmaj7"), chordOf({60, 64, 67, 71}));
	CHECK_EQUAL(std::string("Cmaj7/E"), chordOf({52, 60, 67, 71}));
}

TEST(ChordDetectTest, sharpsWithoutAScale) {
	CHECK_EQUAL(std::string("A#"), chordOf({58, 62, 65}));
}

TEST(ChordDetectTest, spelledInTheKey) {
	MusicalKey fMajor = keyOf(5, kMajorScale);
	CHECK_EQUAL(std::string("Bb"), chordOf({58, 62, 65}, &fMajor));
	CHECK_EQUAL(std::string("C7"), chordOf({60, 64, 67, 70}, &fMajor));

	MusicalKey dbMajor = keyOf(1, kMajorScale);
	CHECK_EQUAL(std::string("Gbmaj7"), chordOf({54, 58, 61, 65}, &dbMajor));

	MusicalKey bMajor = keyOf(11, kMajorScale);
	CHECK_EQUAL(std::string("A#m7b5"), chordOf({58, 61, 64, 68}, &bMajor));

	MusicalKey cMinor = keyOf(0, kMinorScale);
	CHECK_EQUAL(std::string("Ab"), chordOf({56, 60, 63}, &cMinor));
	CHECK_EQUAL(std::string("Eb/G"), chordOf({55, 58, 63}, &cMinor));
}

TEST(ChordDetectTest, spellerUsesOneLetterPerDegree) {
	Speller fSharpMajor(6, kMajorScale.toBits());
	char name[4];
	fSharpMajor.spell(5).name(name); // the seventh degree of F# major is E#, not F
	CHECK_EQUAL(std::string("E#"), std::string(name));
}
