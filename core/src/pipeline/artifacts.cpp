#include <algorithm>
#include <fstream>

#include <opencv2/imgcodecs.hpp>

#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/context/musical_context.hpp"

namespace navasync {

namespace {

/// Encode in memory and write through std::filesystem so that non-ASCII
/// paths work on every platform.
Status writeImage(const std::filesystem::path& path, const cv::Mat& image) {
  std::vector<unsigned char> bytes;
  try {
    if (!cv::imencode(".png", image, bytes)) {
      return makeError(ErrorCode::kIoError, "cannot encode " + path.filename().string());
    }
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kIoError, "cannot encode " + path.filename().string() + ": " + e.what());
  }
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!out) return makeError(ErrorCode::kIoError, "cannot write " + path.string());
  return okStatus();
}

Status writeText(const std::filesystem::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  out << text << '\n';
  if (!out) return makeError(ErrorCode::kIoError, "cannot write " + path.string());
  return okStatus();
}

/// Binary (ink = 255) → black ink on white paper.
cv::Mat printable(const cv::Mat& binary) { return 255 - binary; }

}  // namespace

namespace {

/// Recognition outputs into `dir` (JSON always, overlays on request).
Status writeRecognitionArtifacts(const PageResult& p, const std::filesystem::path& dir, bool overlays,
                                 int firstMeasure, const MusicalContextResolutionResult* documentContext,
                                 bool pitches, bool durations, std::vector<std::filesystem::path>& written) {
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot create " + dir.string() + ": " + ec.message());
  const SymbolRecognitionResult& r = p.recognition;
  const std::vector<std::pair<std::string, std::string>> texts{
      {"recognized_symbols.json", recognizedSymbolsToJson(r)},
      {"symbol_relationships.json", symbolRelationshipsToJson(r)},
      {"recognition_report.json", recognitionReportToJson(r)},
  };
  for (const auto& [name, text] : texts) {
    if (auto st = writeText(dir / name, text); !st) return st;
    written.push_back(dir / name);
  }
  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kClefs) != r.stages_run.end() ||
      r.graph.count(SymbolType::kClef) > 0) {
    if (auto st = writeText(dir / "recognized_clefs.json", recognizedClefsToJson(r)); !st) return st;
    written.push_back(dir / "recognized_clefs.json");
  }
  const bool accidentals =
      std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kAccidentals) != r.stages_run.end() ||
      r.graph.count(SymbolType::kAccidental) > 0;
  if (accidentals) {
    const std::vector<std::pair<std::string, std::string>> acc{
        {"recognized_accidentals.json", recognizedAccidentalsToJson(r)},
        {"accidental_associations.json", accidentalAssociationsToJson(r)},
        {"accidental_recognition_report.json", accidentalReportToJson(r)},
    };
    for (const auto& [name, text] : acc) {
      if (auto st = writeText(dir / name, text); !st) return st;
      written.push_back(dir / name);
    }
  }
  const bool barlines =
      std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kBarlines) != r.stages_run.end() ||
      r.graph.count(SymbolType::kBarline) > 0;
  MeasureStructure measures;
  if (barlines) {
    measures = buildMeasures(r.graph, p.staves, p.deskew.transform, r.page_index, firstMeasure, firstMeasure == 1);
    MusicalContextPage context_page{&p.staves, &measures, &r, &p.deskew.transform};
    auto context = MusicalContextResolver().resolve({context_page});
    if (!context) return context.error();
    // Rebuild from the current graph so exports reflect later corrections.
    const auto& effective = documentContext ? *documentContext : *context;
    const double ms = [&] {
      for (const auto& t : r.timings) {
        if (t.stage == "barlines") return t.elapsed_ms;
      }
      return 0.0;
    }();
    const std::vector<std::pair<std::string, std::string>> bar{
        {"recognized_barlines.json", recognizedBarlinesToJson(r.graph, r.page_index)},
        {"recognized_measures.json", recognizedMeasuresToJson(measures)},
        {"symbol_measure_associations.json", symbolMeasureAssociationsToJson(measures)},
        {"barline_recognition_report.json", barlineReportToJson(r.graph, &r.barlines, measures, ms)},
        {"recognized_key_signatures.json", recognizedKeySignaturesToJson(context_page)},
        {"recognized_time_signatures.json", recognizedTimeSignaturesToJson(context_page)},
        {"musical_context.json", musicalContextToJson(effective)},
        {"signature_recognition_report.json", signatureRecognitionReportToJson(context_page, effective)},
    };
    for (const auto& [name, text] : bar) {
      if (auto st = writeText(dir / name, text); !st) return st;
      written.push_back(dir / name);
    }
  }
  // Step 15: pitch interpretation, derived from the current graph with the
  // document context when given.
  PitchInterpretation pitch;
  DurationInterpretation duration;
  const bool pitched = barlines && pitches;
  const bool timed = pitched && durations;
  // Step 16: augmentation dots (also manual ones).
  const bool dotsRan =
      std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kAugmentationDots) != r.stages_run.end();
  const bool dotted = dotsRan || r.graph.count(SymbolType::kAugmentationDot) > 0;
  if (dotted) {
    const auto path = dir / "recognized_augmentation_dots.json";
    if (auto st = writeText(path, augmentationDotsToJson(r.graph, r.page_index, dotsRan ? &r.augmentation_dots : nullptr));
        !st) {
      return st;
    }
    written.push_back(path);
  }
  if (pitched) {
    PitchInterpretationConfig pc;
    pc.ledger_evidence_expected =
        std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kLedgerLines) != r.stages_run.end();
    auto context = MusicalContextResolver().resolve({MusicalContextPage{&p.staves, &measures, &r, &p.deskew.transform}});
    if (!context) return context.error();
    const MusicalContextResolutionResult* effective = documentContext ? documentContext : &*context;
    auto interpreted = interpretPitches(r.graph, p.staves, p.deskew.transform, r.page_index, measures, effective, pc);
    if (!interpreted) return interpreted.error();
    pitch = std::move(interpreted).value();
    // Step 16 fills the note durations before interpreted_notes.json is written.
    if (durations) {
      auto durationResult = interpretDurations(r.graph, p.staves, r.page_index, measures, effective, pitch);
      if (!durationResult) return durationResult.error();
      duration = std::move(durationResult).value();
      const std::vector<std::pair<std::string, std::string>> dur{
          {"interpreted_rests.json", interpretedRestsToJson(duration)},
          {"duration_candidates.json", durationCandidatesToJson(pitch, duration)},
          {"duration_recognition_report.json", durationReportToJson(pitch, duration)},
          {"measure_rhythm_report.json", measureRhythmReportToJson(duration)},
          {"musical_data.json", musicalDataToJson(p.staves, measures, effective, pitch, duration)},
      };
      for (const auto& [name, text] : dur) {
        if (auto st = writeText(dir / name, text); !st) return st;
        written.push_back(dir / name);
      }
    }
    const std::vector<std::pair<std::string, std::string>> pit{
        {"interpreted_notes.json", interpretedNotesToJson(pitch)},
        {"pitch_candidates.json", pitchCandidatesToJson(pitch)},
        {"pitch_recognition_report.json", pitchReportToJson(pitch)},
        {"interpretation_report.json", interpretationReportToJson(pitch, effective)},
    };
    for (const auto& [name, text] : pit) {
      if (auto st = writeText(dir / name, text); !st) return st;
      written.push_back(dir / name);
    }
  }
  // Step 14: ledger lines and extended staff geometry, derived from the
  // current (corrected) graph.
  const bool ledgers =
      std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kLedgerLines) != r.stages_run.end() ||
      r.graph.count(SymbolType::kLedgerLine) > 0;
  ExtendedStaffGeometry geometry;
  if (ledgers) {
    geometry = buildExtendedStaffGeometry(r.graph, p.staves, p.deskew.transform, r.page_index);
    const bool ran =
        std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kLedgerLines) != r.stages_run.end();
    const std::vector<std::pair<std::string, std::string>> led{
        {"recognized_ledger_lines.json", recognizedLedgerLinesToJson(geometry)},
        {"ledger_line_associations.json", ledgerLineAssociationsToJson(r.graph, geometry)},
        {"extended_staff_geometry.json", extendedStaffGeometryToJson(geometry)},
        {"staff_assignment_report.json", staffAssignmentReportToJson(geometry)},
        {"ledger_line_recognition_report.json", ledgerLineReportToJson(geometry, ran ? &r.ledger_lines : nullptr)},
    };
    for (const auto& [name, text] : led) {
      if (auto st = writeText(dir / name, text); !st) return st;
      written.push_back(dir / name);
    }
  }
  if (!overlays) return okStatus();

  OverlayBackground bg;
  bg.image = p.deskew.gray.empty() ? p.deskew.binary : p.deskew.gray;
  bg.is_binary = p.deskew.gray.empty();
  std::vector<std::pair<std::string, Result<cv::Mat>>> images;
  for (RecognitionStage stage : r.stages_run) {
    switch (stage) {
      case RecognitionStage::kNoteheads: images.emplace_back("06_noteheads.png", drawNoteheadOverlay(bg, r)); break;
      case RecognitionStage::kStems: images.emplace_back("07_stems.png", drawStemOverlay(bg, r)); break;
      case RecognitionStage::kBeamsFlags:
        images.emplace_back("08_beams_flags.png", drawBeamFlagOverlay(bg, r));
        break;
      case RecognitionStage::kClefs: images.emplace_back("09_clefs.png", drawClefOverlay(bg, r)); break;
      case RecognitionStage::kRests: images.emplace_back("10_rests.png", drawRestOverlay(bg, r)); break;
      case RecognitionStage::kAccidentals:
        images.emplace_back("11_accidentals.png", drawAccidentalOverlay(bg, r));
        break;
      case RecognitionStage::kBarlines: break;  // below (also for manual barlines)
      case RecognitionStage::kLedgerLines: break;  // below (also for manual ledger lines)
      case RecognitionStage::kAugmentationDots: break;  // below (also for manual dots)
    }
  }
  if (barlines) {
    images.emplace_back("12_barlines.png", drawBarlineOverlay(bg, r));
    images.emplace_back("12_measures.png", drawMeasureOverlay(bg, r.graph, measures, r.interline));
  }
  if (ledgers) {
    images.emplace_back("14_ledger_lines.png", drawLedgerLineOverlay(bg, r, geometry));
    images.emplace_back("14_extended_staff_geometry.png", drawExtendedStaffGeometryOverlay(bg, p.staves, geometry));
  }
  if (pitched) images.emplace_back("15_pitch_interpretation.png", drawPitchOverlay(bg, pitch, r.interline));
  if (timed) images.emplace_back("16_duration_interpretation.png", drawDurationOverlay(bg, pitch, duration, r.interline));
  if (dotted) {
    images.emplace_back("16_augmentation_dots.png",
                        drawAugmentationDotOverlay(bg, r.graph, dotsRan ? &r.augmentation_dots : nullptr));
  }
  images.emplace_back("all_detected_symbols.png", drawSymbolOverlay(bg, r));
  for (auto& [name, img] : images) {
    if (!img) return img.error();
    if (auto st = writeImage(dir / name, *img); !st) return st;
    written.push_back(dir / name);
  }
  return okStatus();
}

}  // namespace

Result<std::vector<std::filesystem::path>> writePageArtifacts(const PageResult& p, const std::filesystem::path& dir,
                                                              bool debug, bool overlays, int first_measure_index,
                                                              const MusicalContextResolutionResult* context,
                                                              bool pitches, bool durations) {
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot create " + dir.string() + ": " + ec.message());

  std::vector<std::filesystem::path> written;
  auto image = [&](const std::string& name, const cv::Mat& m) -> Status {
    if (m.empty()) return okStatus();
    const auto path = dir / name;
    if (auto st = writeImage(path, m); !st) return st;
    written.push_back(path);
    return okStatus();
  };

  if (auto st = image("processed.png", printable(p.removal.staff_removed)); !st) return st.error();
  {
    const auto path = dir / "staff_geometry.json";
    if (auto st = writeText(path, pageResultToJson(p)); !st) return st.error();
    written.push_back(path);
  }
  if (p.recognition.performed) {
    if (auto st = writeRecognitionArtifacts(p, dir / "recognition", debug || overlays, first_measure_index, context,
                                            pitches, durations, written); !st) {
      return st.error();
    }
  }
  if (!debug) return written;

  auto overlay = drawStaffOverlay(p.deskew.gray.empty() ? p.deskew.binary : p.deskew.gray, p.staves,
                                  p.deskew.gray.empty());
  if (!overlay) return overlay.error();
  auto comparison = drawRemovalComparison(p.deskew.binary, p.removal);
  if (!comparison) return comparison.error();

  const std::vector<std::pair<std::string, cv::Mat>> images{
      {"01_original.png", p.original},
      {"02_grayscale.png", p.preprocessing.gray},
      {"03_normalized.png", p.preprocessing.normalized},
      {"04_binary.png", printable(p.preprocessing.binary)},
      {"05_deskewed.png", p.deskew.color.empty() ? p.deskew.gray : p.deskew.color},
      {"06_deskewed_binary.png", printable(p.deskew.binary)},
      {"07_staff_overlay.png", *overlay},
      {"08_staff_mask.png", printable(p.removal.staff_mask)},
      {"09_staff_removed.png", printable(p.removal.staff_removed)},
      {"10_removal_comparison.png", *comparison},
  };
  for (const auto& [name, m] : images) {
    if (auto st = image(name, m); !st) return st.error();
  }
  return written;
}

}  // namespace navasync
