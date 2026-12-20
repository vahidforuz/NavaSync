#include "navasync/audio/music_math.hpp"

#include <array>
#include <cmath>
#include <limits>

namespace navasync::audio {

namespace {
constexpr std::array<const char*, 12> kSharpNames{"C", "C#", "D", "D#", "E", "F",
                                                  "F#", "G", "G#", "A", "A#", "B"};
constexpr std::array<const char*, 12> kFlatNames{"C", "Db", "D", "Eb", "E", "F",
                                                 "Gb", "G", "Ab", "A", "Bb", "B"};

int floorDiv(int a, int b) noexcept {
  int q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
  return q;
}
}  // namespace

double frequencyToMidi(double frequency_hz, double reference_a4) noexcept {
  if (!(frequency_hz > 0.0) || !(reference_a4 > 0.0) || !std::isfinite(frequency_hz)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  return kMidiA4 + 12.0 * std::log2(frequency_hz / reference_a4);
}

double midiToFrequency(double midi, double reference_a4) noexcept {
  return reference_a4 * std::exp2((midi - kMidiA4) / 12.0);
}

int midiOctave(int midi) noexcept { return floorDiv(midi, 12) - 1; }

int midiPitchClass(int midi) noexcept { return midi - 12 * floorDiv(midi, 12); }

std::string pitchClassName(int midi, bool prefer_flats) {
  const int pc = midiPitchClass(midi);
  return prefer_flats ? kFlatNames[static_cast<size_t>(pc)] : kSharpNames[static_cast<size_t>(pc)];
}

std::string midiNoteName(int midi, bool prefer_flats) {
  return pitchClassName(midi, prefer_flats) + std::to_string(midiOctave(midi));
}

double centsFrom(double frequency_hz, int midi, double reference_a4) noexcept {
  const double m = frequencyToMidi(frequency_hz, reference_a4);
  return std::isnan(m) ? m : 100.0 * (m - midi);
}

NoteEstimate nearestNote(double frequency_hz, double reference_a4, bool prefer_flats) {
  NoteEstimate out;
  const double m = frequencyToMidi(frequency_hz, reference_a4);
  if (std::isnan(m) || std::fabs(m) > 1000.0) return out;
  out.valid = true;
  out.midi = static_cast<int>(std::lround(m));
  out.cents = 100.0 * (m - out.midi);
  out.octave = midiOctave(out.midi);
  out.pitch_class = midiPitchClass(out.midi);
  out.name = midiNoteName(out.midi, prefer_flats);
  return out;
}

}  // namespace navasync::audio
