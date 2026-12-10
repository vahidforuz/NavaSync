#include <gtest/gtest.h>

#include "fixtures.hpp"
#include "metrics.hpp"
#include "navasync/document/document.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "synthetic_score.hpp"

using namespace navasync;

namespace {
test::SyntheticScore pageScore() {
  test::SyntheticScoreOptions o;
  o.width = 1200;
  o.height = 900;
  o.staves = 4;
  o.first_staff_top = 150;
  o.seed = 21;
  return test::generateScore(o);
}
}  // namespace

TEST(ImportThenPreprocess, LossyJpegScan) {
  const auto s = pageScore();
  test::TempDir dir;
  const auto path = dir.file("scan.jpg");
  test::writeBytes(path, test::encodeJpegWithDpi(test::reduceContrast(s.image, 50, 225), 300, 80));

  auto pages = DocumentImporter().importAllPages(path);
  ASSERT_TRUE(pages.ok()) << pages.error().describe();
  auto r = Preprocessor().run(pages->front().image);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_GT(test::scoreMask(r->binary, s.staff_mask | s.symbol_mask).f1, 0.97);
  EXPECT_GT(test::coverage(r->binary, s.staff_mask), 0.98);
}

TEST(ImportThenPreprocess, ScannedPdfPage) {
  if (!DocumentImporter::pdfSupported()) GTEST_SKIP() << "built without PDFium";
  const auto s = pageScore();
  test::TempDir dir;
  const auto path = dir.file("scan.pdf");
  const double dpi = 150;
  test::writeBytes(path, test::PdfBuilder()
                             .addPage({s.image.cols * 72.0 / dpi, s.image.rows * 72.0 / dpi, 0, "",
                                       test::reduceContrast(s.image, 30, 240)})
                             .build());
  ImportOptions opt;
  opt.pdf_dpi = dpi;
  auto doc = DocumentImporter(opt).open(path);
  ASSERT_TRUE(doc.ok());
  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok());
  ASSERT_EQ(page->image.size(), s.image.size());
  auto r = Preprocessor().run(page->image);
  ASSERT_TRUE(r.ok());
  EXPECT_GT(test::scoreMask(r->binary, s.staff_mask | s.symbol_mask).f1, 0.97);
}
