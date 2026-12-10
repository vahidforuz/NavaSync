#pragma once

// Internal drawing helpers shared by the recognition overlays.

#include <string>

#include <opencv2/core.hpp>

#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync::detail {

/// Lightened BGR copy of the overlay background.
Result<cv::Mat> overlayCanvas(const OverlayBackground& background);
/// Font scale for labels at the given interline.
double labelScale(double interline);
/// Text with a white halo for legibility.
void drawLabel(cv::Mat& img, const std::string& text, cv::Point at, const cv::Scalar& color, double scale);
/// "0.93"
std::string confidenceText(double confidence);
/// Colour of a symbol (by type, noteheads by subtype).
cv::Scalar symbolColor(const MusicalSymbol& symbol);
/// Box (+ cross for ambiguous/unresolved) and optional "<subtype> <conf>" label.
void drawSymbolBox(cv::Mat& img, const MusicalSymbol& symbol, double interline, bool label);

}  // namespace navasync::detail
