// Assisted manual addition of ledger lines (step 14).

#include <algorithm>
#include <cmath>

#include "navasync/correction/manual_symbols.hpp"
#include "navasync/recognition/ledger/ledger_lines.hpp"

namespace navasync {

namespace {

int nearestLedgerPosition(double continuous) {
  const int even = 2 * static_cast<int>(std::lround(continuous / 2.0));
  return continuous > 4.0 ? std::max(10, even) : std::min(-2, even);
}

bool ink(const cv::Mat& m, int x, int y) {
  return x >= 0 && y >= 0 && x < m.cols && y < m.rows && m.at<unsigned char>(y, x) != 0;
}

}  // namespace

Result<SymbolProposal> proposeLedgerLine(const RecognitionInput& input, const SymbolGraph& current, Point a, Point b,
                                         std::optional<int> staff) {
  if (auto st = input.validate(); !st) return st.error();
  const cv::Rect page(0, 0, input.binary.cols, input.binary.rows);
  for (const Point& p : {a, b}) {
    if (!page.contains(cv::Point(static_cast<int>(p.x), static_cast<int>(p.y)))) {
      return makeError(ErrorCode::kInvalidArgument, "the point lies outside the page");
    }
  }
  if (input.staves.staves.empty()) return makeError(ErrorCode::kInvalidArgument, "the page has no staff");
  if (b.x < a.x) std::swap(a, b);
  const Point mid((a.x + b.x) / 2.0, (a.y + b.y) / 2.0);
  SymbolProposal out;
  out.staff = associateStaff(input.staves, mid, 12.0);
  if (staff) {
    if (*staff < 0 || *staff >= static_cast<int>(input.staves.staves.size())) {
      return makeError(ErrorCode::kInvalidArgument, "staff " + std::to_string(*staff) + " does not exist");
    }
    out.staff.staff_index = *staff;
  }
  if (out.staff.staff_index < 0) return makeError(ErrorCode::kInvalidArgument, "no staff near the point");
  const int si = out.staff.staff_index;
  const Staff& st = input.staves.staves[static_cast<std::size_t>(si)];
  const double il = std::max(4.0, st.interlineAt(mid.x));
  const double lt = std::max(1.0, st.geometry.line_thickness);
  const int position = nearestLedgerPosition(staffPosition(st, mid));
  double y = yForPosition(st, position, mid.x);

  // Extent: the drawn line, else the notehead that needs this ledger line.
  double x0 = a.x, x1 = b.x;
  const MusicalSymbol* head = nullptr;
  if (b.x - a.x < 0.5 * il) {
    double best = 1.5 * il;
    for (const auto* h : current.ofType(SymbolType::kNotehead)) {
      const auto req = requiredLedgerPositions(quantizePosition(staffPosition(st, h->center)));
      if (std::find(req.begin(), req.end(), position) == req.end()) continue;
      const double d = std::abs(h->center.x - mid.x);
      if (d < best) {
        best = d;
        head = h;
      }
    }
    if (head) {
      x0 = head->bounds.x - 0.35 * il;
      x1 = head->bounds.br().x - 1 + 0.35 * il;
    } else {
      x0 = mid.x - 0.9 * il;
      x1 = mid.x + 0.9 * il;
    }
  }

  // Snap to a thin horizontal ink run near the expected height.
  const cv::Mat& img = input.staff_removed;
  const int ix0 = std::max(0, static_cast<int>(std::lround(x0))), ix1 = std::min(img.cols - 1, static_cast<int>(std::lround(x1)));
  const int width = std::max(1, ix1 - ix0 + 1);
  const int reach = std::max(2, static_cast<int>(0.35 * il));
  std::vector<int> counts;
  int bestCount = 0;
  for (int dy = -reach; dy <= reach; ++dy) {
    const int yy = static_cast<int>(std::lround(y)) + dy;
    int c = 0;
    for (int x = ix0; x <= ix1; ++x) c += ink(img, x, yy) ? 1 : 0;
    counts.push_back(c);
    bestCount = std::max(bestCount, c);
  }
  double thickness = lt;
  out.method = "none";
  if (bestCount >= 0.6 * width) {
    double sum = 0, n = 0;
    int rows = 0;
    for (int k = 0; k < static_cast<int>(counts.size()); ++k) {
      if (counts[static_cast<std::size_t>(k)] < 0.8 * bestCount) continue;
      sum += (static_cast<int>(std::lround(y)) - reach + k) * static_cast<double>(counts[static_cast<std::size_t>(k)]);
      n += counts[static_cast<std::size_t>(k)];
      ++rows;
    }
    if (rows <= std::max(2.0, 0.45 * il)) {  // a line, not a notehead or beam
      y = sum / n;
      thickness = rows;
      out.method = "ink";
      if (b.x - a.x < 0.5 * il) {
        // Follow the ink to the line's ends (bounded).
        const int yi = static_cast<int>(std::lround(y));
        auto inkRow = [&](int x) { return ink(img, x, yi) || ink(img, x, yi - 1) || ink(img, x, yi + 1); };
        int l = ix0, r = ix1;
        while (l > 0 && inkRow(l - 1) && (ix1 - l) < 4.5 * il) --l;
        while (r + 1 < img.cols && inkRow(r + 1) && (r - ix0) < 4.5 * il) ++r;
        x0 = l;
        x1 = r;
      }
    }
  }
  const int t = std::max(1, static_cast<int>(std::lround(thickness)));
  const BoundingBox box(static_cast<int>(std::lround(x0)), static_cast<int>(std::lround(y - (t - 1) / 2.0)),
                        std::max(1, static_cast<int>(std::lround(x1 - x0)) + 1), t);
  MusicalSymbol s;
  s.type = SymbolType::kLedgerLine;
  s.page_index = input.page_index;
  s.origin = SymbolOrigin::kManual;
  s.staff_index = si;
  placeSymbol(s, box, CoordinateSpace::kProcessed, input.transform);
  s.attributes = {{"left_x", static_cast<double>(box.x)},
                  {"left_y", y},
                  {"right_x", static_cast<double>(box.x + box.width - 1)},
                  {"right_y", y},
                  {"thickness_px", thickness}};
  deriveLedgerLineAttributes(s, input.staves);
  out.symbol = s;
  out.duplicates = findDuplicates(current, SymbolType::kLedgerLine, s.bounds);
  out.message = out.method == "ink" ? "a thin line was found at position " + std::to_string(position)
                                    : "no ledger line ink at position " + std::to_string(position) +
                                          ": placed where the staff geometry expects it (forced addition)";
  // Noteheads it supports.
  for (const auto* h : current.ofType(SymbolType::kNotehead)) {
    const auto cands = staffCandidates(current, input.staves, *h);
    const int hs = h->user_edited || h->verified || cands.empty() ? h->staff_index : cands.front().staff_index;
    if (hs != si) continue;
    const auto req = requiredLedgerPositions(quantizePosition(staffPosition(st, h->center)));
    if (std::find(req.begin(), req.end(), position) == req.end()) continue;
    const double hx0 = h->bounds.x, hx1 = h->bounds.br().x - 1;
    const double ov = std::min(hx1, x1) - std::max(hx0, x0) + 1;
    if (ov < 0.5 * std::max(1.0, hx1 - hx0 + 1)) continue;
    ProposedLink link;
    link.other = h->id;
    link.kind = RelationshipKind::kLedgerLineNotehead;
    link.new_is_from = true;
    link.reason = "the notehead at position " + std::to_string(quantizePosition(staffPosition(st, h->center))) +
                  " needs a ledger line at " + std::to_string(position);
    link.distance = std::abs(h->center.x - (x0 + x1) / 2.0) / il;
    out.links.push_back(link);
  }
  std::sort(out.links.begin(), out.links.end(),
            [](const ProposedLink& p, const ProposedLink& q) { return p.distance < q.distance; });
  return out;
}

}  // namespace navasync
