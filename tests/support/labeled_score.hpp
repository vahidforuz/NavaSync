#pragma once

// Labelled synthetic score pages for symbol recognition tests (phase 2).
//
// Every drawn symbol is recorded with its class, exact bounding box (of the
// drawn pixels), staff and relationships (notehead ↔ stem, beam → stems,
// flag → stem), so recognisers can be scored with precision / recall /
// classification / association metrics instead of visual inspection.
//
// Glyphs are drawn procedurally (no font files). Three glyph styles vary
// proportions, angles and stroke weights to imitate different engravings.
// The recognisers in core/ never use this code.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "synthetic_score.hpp"

namespace navasync::test {

enum class GtKind { kNotehead, kStem, kBeam, kFlag, kClef, kRest, kAccidental, kOther };

struct GtSymbol {
  int id = -1;
  GtKind kind = GtKind::kOther;
  /// notehead: filled | half | whole; stem: up | down; beam: "beam";
  /// flag: "flag"; clef: treble | bass | alto | tenor | soprano |
  /// french_violin | baritone_f; rest: whole | half | quarter | eighth |
  /// sixteenth | thirty_second; accidental: sharp | flat | natural |
  /// double_sharp | double_flat; other: barline | ledger | time_signature |
  /// text | slur | brace | parenthesis.
  std::string subtype;
  cv::Rect box;
  cv::Point2d center;
  int staff = -1;
  /// notehead → {stem}; stem → {noteheads}; beam → {stems}; flag → {stem};
  /// accidental → {notehead} (empty for key signature accidentals).
  std::vector<int> links;
  /// beam: level counted from the stem tip (1 = outermost); flag: number of flags.
  int level = 0;
  /// clef: step of its reference line; rest: step of the line it relates to.
  int reference_step = 0;
  /// beam: partial beam (hook) attached to a single stem.
  bool hook = false;
  /// stem: head end and free end; beam: left and right end (centre line).
  cv::Point2d p0, p1;
  /// clef: drawn at reduced (cue / clef-change) size.
  bool small = false;
  /// accidental: part of a key signature; enclosed in parentheses.
  bool key_signature = false;
  bool courtesy = false;
  /// typed barline (subtype "barline"): single | double | final |
  /// start_repeat | end_repeat | end_start_repeat, and the last staff it
  /// spans; repeat dot (subtype "repeat_dot"): links = {barline}.
  std::string barline_type;
  int last_staff = -1;
};

/// Glyph proportions in interlines.
struct GlyphStyle {
  int variant = 0;
  double head_a = 0.62, head_b = 0.42, head_angle = -20;  // filled/half notehead semi-axes
  double whole_a = 0.82, whole_b = 0.47;
  double stem_w = 0.11;
  double stem_len = 3.4;
  double beam_t = 0.5, beam_gap = 0.25;
  double flag_t = 0.26;
  double clef_stroke = 0.2;
  double rest_stroke = 0.3;
  double rest_w = 1.2;
};
GlyphStyle glyphStyle(int variant);  // 0, 1, 2

struct LabeledScoreOptions {
  int width = 1600;
  int height = 1200;
  int spacing = 20;
  int thickness = 2;
  int staves = 4;
  int first_staff_top = 200;
  int staff_distance = 0;  // 0 => 11 * spacing
  int margin_left = 100;
  int margin_right = 100;
  bool grand_staff = false;  // extra distance after every second staff
  int style = 0;
  std::uint32_t seed = 1;
};

struct LabeledScore {
  cv::Mat image;        // CV_8UC1, black ink on white
  cv::Mat staff_mask;   // 255 = staff line pixels
  cv::Mat symbol_mask;  // 255 = every other drawn pixel
  std::vector<SyntheticStaff> staves;
  std::vector<GtSymbol> symbols;

  [[nodiscard]] std::vector<const GtSymbol*> of(GtKind kind, std::string_view subtype = {}) const;
  [[nodiscard]] const GtSymbol& at(int id) const { return symbols[static_cast<std::size_t>(id)]; }
};

class LabeledScoreBuilder {
 public:
  explicit LabeledScoreBuilder(const LabeledScoreOptions& options);

  [[nodiscard]] const LabeledScoreOptions& options() const { return o_; }
  [[nodiscard]] const GlyphStyle& style() const { return style_; }
  [[nodiscard]] int staffCount() const { return static_cast<int>(staves_.size()); }
  [[nodiscard]] const SyntheticStaff& staff(int i) const { return staves_[static_cast<std::size_t>(i)]; }
  [[nodiscard]] int d(int staff) const { return staves_[static_cast<std::size_t>(staff)].spacing; }
  /// y of half-interline step `step` (0 = top line centre).
  [[nodiscard]] double stepY(int staff, double step) const;

  /// A chord (or single note) on one stem. head: "filled" | "half" | "whole".
  /// dir: +1 stem up, -1 stem down, 0 no stem. Returns the stem id (or the
  /// notehead id when there is no stem). Seconds are displaced to the other
  /// side of the stem; ledger lines are added automatically.
  int chord(int staff, int x, std::vector<int> steps, const std::string& head, int dir, int flags = 0,
            double stem_len = 0);
  int note(int staff, int x, int step, const std::string& head, int dir, int flags = 0) {
    return chord(staff, x, {step}, head, dir, flags);
  }
  /// Beamed group: one note per x. beams[i] = number of beams of note i
  /// (1 = eighth, 2 = sixteenth, ...). dir 0 = automatic. Returns stem ids.
  std::vector<int> beamGroup(int staff, const std::vector<int>& xs, const std::vector<int>& steps,
                             const std::vector<int>& beams, int dir = 0, double slope = 0.0);
  /// Rest of the given type; `offset` (even) moves it by half-interline steps.
  int rest(int staff, int x, const std::string& type, int offset = 0);
  /// Clef with its conventional reference line; scale < 1 for clef changes.
  int clef(int staff, int x, const std::string& type, double scale = 1.0);

  // Accidentals (GtKind::kAccidental), centred on x at the given step.
  int sharp(int staff, int x, int step);
  int flat(int staff, int x, int step);
  int natural(int staff, int x, int step);
  int doubleSharp(int staff, int x, int step);
  int doubleFlat(int staff, int x, int step);
  /// Any of the five by name ("sharp", ..., "double_flat").
  int accidental(int staff, int x, int step, const std::string& type);
  /// Records that accidental `acc` alters notehead `head` (ground truth).
  void linkAccidental(int acc, int head);
  /// Marks an accidental as part of a key signature.
  void markKeySignature(int acc);
  /// Parentheses around an accidental (courtesy accidental).
  void parenthesize(int acc);
  /// Notehead ids of a chord/note returned by chord() (stem id or head id).
  [[nodiscard]] std::vector<int> headsOf(int chord_or_head) const;

  // Distractors (GtKind::kOther).
  int barline(int staff, int x, int width = 0, int span_staves = 1);
  /// Typed barline (step 12) whose left edge is x, over staves
  /// [staff, staff + span - 1], with repeat dots (subtype "repeat_dot",
  /// linked to it) on the sides its type requires. `interrupted` leaves the
  /// gaps between the staves blank. Line widths in interlines: thin
  /// `thin` (0 = 0.12), heavy 0.5, separation 0.4.
  int typedBarline(int staff, int x, const std::string& type, int span = 1, bool interrupted = false,
                   double thin = 0.0);
  /// Width (pixels) of a typed barline drawn on `staff` (lines only).
  [[nodiscard]] int typedBarlineWidth(int staff, const std::string& type, double thin = 0.0) const;
  /// Dot of an augmented note (a distractor for repeat dots), right of the
  /// notehead at (x, step); staccato dot above/below a notehead.
  int augmentationDot(int staff, int head_x, int step);
  int staccato(int staff, int head_x, int step, bool above);
  int timeSignature(int staff, int x, int top = 4, int bottom = 4);
  /// Common time (a "C" centred on the middle line, left edge x) or cut
  /// time (the C crossed by a vertical stroke).
  int commonTime(int staff, int x, bool cut = false);
  int text(cv::Point origin, const std::string& s, double scale, int thickness);
  int slur(int staff, int x0, int x1, int step, bool above);

  /// Horizontal half-width (interlines × d) of the notehead at its centre row.
  [[nodiscard]] double headHalfWidth(int staff, const std::string& head) const;

  LabeledScore finish();

 private:
  struct Ink;
  int add(GtSymbol s, const Ink& ink);
  void ledgers(int staff, double x0, double x1, const std::vector<int>& steps);
  int drawHead(int staff, double cx, int step, const std::string& head);

  LabeledScoreOptions o_;
  GlyphStyle style_;
  std::vector<SyntheticStaff> staves_;
  cv::Mat symbol_mask_;
  std::vector<GtSymbol> symbols_;
};

struct RandomPageOptions {
  LabeledScoreOptions page;
  bool clefs = true;           // clef + key + time signature at every staff start
  bool c_clefs = false;        // also alto/tenor clefs at staff starts
  bool clef_changes = true;    // occasional small mid-staff clef
  bool distractors = true;     // accidentals, barlines, slurs, text, time signatures
  bool rests = true;
};

/// A page of random but plausible music with complete ground truth.
LabeledScore composeRandomPage(const RandomPageOptions& options);

}  // namespace navasync::test
