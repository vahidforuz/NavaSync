#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

namespace navasync::test {

/// Ground truth of one generated staff.
struct SyntheticStaff {
  std::array<int, 5> line_top{};  // first pixel row of each line (top to bottom)
  int thickness = 0;
  int spacing = 0;  // distance between consecutive line tops
  int left = 0;
  int right = 0;    // inclusive
  [[nodiscard]] double lineCenter(int i) const { return line_top[static_cast<std::size_t>(i)] + (thickness - 1) / 2.0; }
  [[nodiscard]] int top() const { return line_top[0]; }
  [[nodiscard]] int bottom() const { return line_top[4] + thickness - 1; }
};

struct SyntheticScoreOptions {
  int width = 1700;
  int height = 2200;
  int spacing = 20;        // interline distance (line top to line top)
  int thickness = 2;       // staff line thickness
  int staves = 6;
  int first_staff_top = 260;
  int staff_distance = 0;  // top of staff to top of next staff; 0 => 10 * spacing
  int margin_left = 120;
  int margin_right = 120;
  bool grand_staff = false;      // pair staves with a brace and system barlines
  bool with_symbols = true;      // notes, rests, accidentals, barlines, ...
  bool with_clefs = true;        // clef + key + time signature at each staff start
  bool with_time_signature = true;  // with_clefs: also draw the 4/4 (off: continuation page)
  bool with_title = true;
  int gaps_per_line = 0;         // interruptions per staff line
  int gap_length = 0;            // length of each interruption in pixels
  double waviness = 0.0;         // amplitude (px) of a sinusoidal line deformation
  std::uint32_t seed = 1;
  /// Optional per-staff spacing (different staff sizes on one page).
  std::vector<int> per_staff_spacing;
};

/// A generated page with separate ground-truth layers. All masks are CV_8UC1
/// with 255 = ink. `image` is CV_8UC1 with black ink on white paper.
struct SyntheticScore {
  cv::Mat image;
  cv::Mat staff_mask;    // pixels drawn by staff lines
  cv::Mat symbol_mask;   // pixels drawn by every other symbol (incl. ledger lines)
  std::vector<SyntheticStaff> staves;
  std::vector<cv::Rect> noteheads;
  std::vector<cv::Rect> hollow_noteheads;
  std::vector<cv::Rect> stems;
  std::vector<cv::Rect> beams;
  std::vector<cv::Rect> ledger_lines;
  std::vector<cv::Rect> barlines;
  std::vector<cv::Rect> rests;
  std::vector<cv::Rect> accidentals;
  std::vector<cv::Rect> flags;
};

SyntheticScore generateScore(const SyntheticScoreOptions& options);

/// Deterministic, platform independent PRNG (std distributions differ
/// between standard libraries).
class TestRng {
 public:
  explicit TestRng(std::uint32_t seed) : state_(seed * 2654435761u + 0x9E3779B9u) {}
  std::uint32_t next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }
  int uniform(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<std::uint32_t>(hi - lo + 1)); }
  double unit() { return (next() & 0xFFFFFF) / static_cast<double>(0x1000000); }

 private:
  std::uint32_t state_;
};

// --- degradations (all deterministic) ---------------------------------------

/// Flip `fraction` of the pixels to black or white at random.
cv::Mat addSaltPepper(const cv::Mat& gray, double fraction, std::uint32_t seed);
/// Additive Gaussian-like noise (sum of uniforms) with given sigma.
cv::Mat addGaussianNoise(const cv::Mat& gray, double sigma, std::uint32_t seed);
/// Map black→ink, white→paper (linear), e.g. ink 110 / paper 170.
cv::Mat reduceContrast(const cv::Mat& gray, int ink, int paper);
/// Add a smooth horizontal illumination gradient (paper from `left` to `right`).
cv::Mat addIlluminationGradient(const cv::Mat& gray, int left_paper, int right_paper);
/// Rotate around the centre by `degrees` (counter-clockwise as displayed),
/// expanding the canvas so nothing is clipped. `nearest` keeps binary masks binary.
cv::Mat rotateExpand(const cv::Mat& img, double degrees, bool nearest = false, cv::Scalar border = cv::Scalar(255));

}  // namespace navasync::test
