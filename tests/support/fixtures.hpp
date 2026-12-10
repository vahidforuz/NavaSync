#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

namespace navasync::test {

/// RAII temporary directory, removed recursively on destruction.
class TempDir {
 public:
  TempDir();
  ~TempDir();
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  [[nodiscard]] const std::filesystem::path& path() const { return path_; }
  [[nodiscard]] std::filesystem::path file(const std::string& name) const { return path_ / name; }

 private:
  std::filesystem::path path_;
};

void writeBytes(const std::filesystem::path& path, const std::vector<unsigned char>& bytes);
std::vector<unsigned char> readBytes(const std::filesystem::path& path);

/// Minimal PDF 1.7 writer producing uncompressed, standards-conforming files
/// with vector content and/or an embedded 8-bit grey image per page.
class PdfBuilder {
 public:
  struct PageSpec {
    double width_pt = 612;
    double height_pt = 792;
    int rotate = 0;
    std::string content;   // raw content stream operators
    cv::Mat gray_image;    // optional CV_8UC1 image drawn over the full page
  };

  PdfBuilder& setInfo(std::string title, std::string author);
  PdfBuilder& addPage(PageSpec page);
  [[nodiscard]] std::vector<unsigned char> build() const;

  /// Content stream drawing `count` filled black bars (each 10 pt high,
  /// 20 pt apart starting 50 pt from the top), used to identify pages.
  static std::string barsContent(int count, double width_pt, double height_pt);

 private:
  std::string title_;
  std::string author_;
  std::vector<PageSpec> pages_;
};

/// Uncompressed 1-bit (bilevel, WhiteIsZero=0 / BlackIsZero) TIFF writer
/// with resolution tags. `image` is CV_8UC1; pixels < 128 become black.
std::vector<unsigned char> encodeBilevelTiff(const cv::Mat& image, double dpi);

/// Encode a PNG and insert a pHYs chunk declaring `dpi`.
std::vector<unsigned char> encodePngWithDpi(const cv::Mat& image, double dpi);

/// Encode a JPEG and patch the JFIF density to `dpi` (units = inch).
std::vector<unsigned char> encodeJpegWithDpi(const cv::Mat& image, double dpi, int quality = 95);

/// Count dark horizontal bars crossed by the vertical centre column.
int countHorizontalBars(const cv::Mat& image);

}  // namespace navasync::test
