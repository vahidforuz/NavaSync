// Step 16.6: pure helpers of musical editing (pitch arithmetic, staff
// positions under clefs, contextual accidentals, insertion order).

#include <gtest/gtest.h>

#include "navasync/correction/music_edit.hpp"

namespace navasync {
namespace {

constexpr int C = 0, D = 1, E = 2, F = 3, G = 4, A = 5, B = 6;

TEST(MusicEdit, DiatonicShiftCarriesOctaves) {
  auto p = shiftDiatonic(B, 4, 1);
  EXPECT_EQ(p.step, C);
  EXPECT_EQ(p.octave, 5);
  p = shiftDiatonic(C, 4, -1);
  EXPECT_EQ(p.step, B);
  EXPECT_EQ(p.octave, 3);
  p = shiftDiatonic(E, 4, 7);
  EXPECT_EQ(p.step, E);
  EXPECT_EQ(p.octave, 5);
  p = shiftDiatonic(D, 2, -9);
  EXPECT_EQ(p.step, B);
  EXPECT_EQ(p.octave, 0);
}

TEST(MusicEdit, ChromaticShiftPrefersNaturalsThenKeyThenDirection) {
  EXPECT_EQ(shiftChromatic(E, 4, 0, 1, std::nullopt), (SpelledPitch{F, 4, 0}));
  EXPECT_EQ(shiftChromatic(B, 4, 0, 1, std::nullopt), (SpelledPitch{C, 5, 0}));
  EXPECT_EQ(shiftChromatic(C, 4, 0, 1, std::nullopt), (SpelledPitch{C, 4, 1}));   // up: sharp
  EXPECT_EQ(shiftChromatic(D, 4, 0, -1, std::nullopt), (SpelledPitch{D, 4, -1}));  // C#4 / Db4: down → flat
  EXPECT_EQ(shiftChromatic(D, 4, 0, -1, 2), (SpelledPitch{C, 4, 1}));              // sharp key → C#4
  EXPECT_EQ(shiftChromatic(C, 4, 0, 1, -3), (SpelledPitch{D, 4, -1}));  // flat key
  EXPECT_EQ(shiftChromatic(C, 4, 0, 12, std::nullopt), (SpelledPitch{C, 5, 0}));
  EXPECT_EQ(shiftChromatic(F, 4, 1, 1, std::nullopt), (SpelledPitch{G, 4, 0}));
  EXPECT_FALSE(shiftChromatic(G, 9, 0, 1, std::nullopt));    // above MIDI 127
  EXPECT_FALSE(shiftChromatic(C, -1, 0, -1, std::nullopt));  // below MIDI 0
}

TEST(MusicEdit, StaffPositionsUnderEachClef) {
  EXPECT_EQ(positionOfPitch("treble", E, 4), 0);
  EXPECT_EQ(positionOfPitch("treble", F, 5), 8);
  EXPECT_EQ(positionOfPitch("treble", A, 5), 10);  // first ledger line above
  EXPECT_EQ(positionOfPitch("treble", C, 4), -2);  // first ledger line below
  EXPECT_EQ(positionOfPitch("bass", G, 2), 0);
  EXPECT_EQ(positionOfPitch("bass", C, 4), 10);
  EXPECT_EQ(positionOfPitch("alto", C, 4), 4);
  EXPECT_EQ(positionOfPitch("tenor", C, 4), 6);
  EXPECT_FALSE(positionOfPitch("percussion", C, 4));
  for (const char* clef : {"treble", "bass", "alto", "tenor"}) {
    for (int pos = -8; pos <= 16; ++pos) {
      const auto p = pitchOfPosition(clef, pos);
      ASSERT_TRUE(p);
      EXPECT_EQ(positionOfPitch(clef, p->step, p->octave), pos) << clef << " " << pos;
    }
  }
  EXPECT_FALSE(pitchOfPosition("", 0));
}

TEST(MusicEdit, SupportedPitches) {
  EXPECT_TRUE(pitchSupported(C, 4, 0));
  EXPECT_TRUE(pitchSupported(B, 3, 2));
  EXPECT_FALSE(pitchSupported(C, 4, 3));
  EXPECT_FALSE(pitchSupported(7, 4, 0));
  EXPECT_FALSE(pitchSupported(C, -2, 0));
  EXPECT_FALSE(pitchSupported(A, 9, 0));
}

TEST(MusicEdit, ContextualAlterationUsesEarlierNotesThenKey) {
  PitchInterpretation notes;
  InterpretedNote sharpF;
  sharpF.notehead = SymbolId{SymbolType::kNotehead, 1};
  sharpF.staff_index = 0;
  sharpF.measure_id = "M1";
  sharpF.center = {100, 0};
  sharpF.step = F;
  sharpF.octave = 4;
  sharpF.alter = 1;
  notes.notes.push_back(sharpF);
  EXPECT_EQ(contextualAlteration(notes, 0, "M1", 150, F, 4, 0, SymbolId{}), 1);   // earlier F#4
  EXPECT_EQ(contextualAlteration(notes, 0, "M1", 50, F, 4, 0, SymbolId{}), 0);    // before it: key
  EXPECT_EQ(contextualAlteration(notes, 0, "M1", 150, F, 5, 0, SymbolId{}), 0);   // other octave
  EXPECT_EQ(contextualAlteration(notes, 0, "M2", 150, F, 4, 0, SymbolId{}), 0);   // other measure
  EXPECT_EQ(contextualAlteration(notes, 0, "M1", 150, F, 4, -1, sharpF.notehead), 0);  // itself excluded
  EXPECT_EQ(contextualAlteration(notes, 0, "M2", 150, B, 4, -1, SymbolId{}), -1);  // F major: Bb
  EXPECT_FALSE(contextualAlteration(notes, 0, "M2", 150, F, 4, std::nullopt, SymbolId{}));  // unknown key
}

TEST(MusicEdit, InsertionOrderBetweenEvents) {
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {}, std::nullopt, false), 50);
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {20, 60}, std::nullopt, false), 80);  // at the end
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {60, 20}, 20.0, false), 40);           // after 20
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {20, 60}, 60.0, false), 80);           // after the last
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {20, 60}, 20.0, true), 10);            // before the first
  EXPECT_DOUBLE_EQ(insertionX(0, 100, {20, 60}, 60.0, true), 40);
  // Repeated insertions after the same event stay strictly ordered.
  std::vector<double> xs{20, 60};
  double prev = 60;
  for (int i = 0; i < 10; ++i) {
    const double x = insertionX(0, 100, xs, 20.0, false);
    EXPECT_GT(x, 20);
    EXPECT_LT(x, prev);
    prev = x;
    xs.push_back(x);
  }
}

}  // namespace
}  // namespace navasync
