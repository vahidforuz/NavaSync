#include "navasync/document/format_detection.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string>

namespace navasync {

std::string_view toString(SourceFormat format) noexcept {
  switch (format) {
    case SourceFormat::kPdf: return "pdf";
    case SourceFormat::kPng: return "png";
    case SourceFormat::kJpeg: return "jpeg";
    case SourceFormat::kTiff: return "tiff";
    case SourceFormat::kUnknown: break;
  }
  return "unknown";
}

namespace {
bool startsWith(std::span<const unsigned char> bytes, std::initializer_list<unsigned char> magic) {
  if (bytes.size() < magic.size()) return false;
  return std::equal(magic.begin(), magic.end(), bytes.begin());
}
}  // namespace

SourceFormat detectFormat(std::span<const unsigned char> bytes) noexcept {
  if (startsWith(bytes, {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A})) return SourceFormat::kPng;
  if (startsWith(bytes, {0xFF, 0xD8, 0xFF})) return SourceFormat::kJpeg;
  if (startsWith(bytes, {'I', 'I', 0x2A, 0x00}) || startsWith(bytes, {'M', 'M', 0x00, 0x2A})) {
    return SourceFormat::kTiff;
  }
  // The PDF header may be preceded by up to 1024 bytes of junk (PDF 1.7, 7.5.2
  // implementation note); PDFium tolerates the same.
  const std::size_t window = std::min<std::size_t>(bytes.size(), 1024 + 5);
  static constexpr std::array<unsigned char, 5> kPdf{'%', 'P', 'D', 'F', '-'};
  if (window >= kPdf.size()) {
    auto it = std::search(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(window),
                          kPdf.begin(), kPdf.end());
    if (it != bytes.begin() + static_cast<std::ptrdiff_t>(window)) return SourceFormat::kPdf;
  }
  return SourceFormat::kUnknown;
}

SourceFormat formatFromExtension(const std::filesystem::path& path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (ext == ".pdf") return SourceFormat::kPdf;
  if (ext == ".png") return SourceFormat::kPng;
  if (ext == ".jpg" || ext == ".jpeg" || ext == ".jpe") return SourceFormat::kJpeg;
  if (ext == ".tif" || ext == ".tiff") return SourceFormat::kTiff;
  return SourceFormat::kUnknown;
}

}  // namespace navasync
