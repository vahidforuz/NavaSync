#pragma once

// Musical conversions for audio pitch detection (step 23).
//
// Conventions are the ones of the OMR pitch model
// (navasync/recognition/pitch/pitch.hpp): MIDI = 12 × (octave + 1) + pitch
// class, so C4 = 60 and A4 = 69. The tuning reference is configurable
// (A4 = 440 Hz by default). Everything here is pure and dependency free.

#include <string>

namespace navasync::audio {

inline constexpr double kDefaultReferenceA4 = 440.0;
inline constexpr int kMidiA4 = 69;

/// Continuous (fractional) MIDI value of a frequency; NaN for f <= 0 or a
/// non-positive reference.
double frequencyToMidi(double frequency_hz, double reference_a4 = kDefaultReferenceA4) noexcept;

/// Frequency of a (possibly fractional) MIDI value.
double midiToFrequency(double midi, double reference_a4 = kDefaultReferenceA4) noexcept;

/// Octave of a MIDI note in scientific pitch notation (C4 = 60 → 4). Uses
/// floor division, so negative MIDI values stay consistent.
int midiOctave(int midi) noexcept;

/// Pitch class 0..11 (C = 0).
int midiPitchClass(int midi) noexcept;

/// Name without octave: "C", "C#" / "Db", ... `prefer_flats` selects the
/// spelling of the five black keys.
std::string pitchClassName(int midi, bool prefer_flats = false);

/// Name with octave: "A4", "C#5", "Bb3".
std::string midiNoteName(int midi, bool prefer_flats = false);

/// Signed deviation in cents of `frequency_hz` from the equal-tempered
/// pitch of `midi`.
double centsFrom(double frequency_hz, int midi, double reference_a4 = kDefaultReferenceA4) noexcept;

/// Nearest note of a frequency with its deviation.
struct NoteEstimate {
  bool valid = false;
  int midi = 0;          ///< nearest MIDI note (may lie outside 0..127)
  int octave = 0;
  int pitch_class = 0;
  double cents = 0.0;    ///< -50 .. +50
  std::string name;      ///< "A4"
};
NoteEstimate nearestNote(double frequency_hz, double reference_a4 = kDefaultReferenceA4,
                         bool prefer_flats = false);

}  // namespace navasync::audio
