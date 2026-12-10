#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "document_source.hpp"
#include "navasync/common/logging.hpp"
#include "raster_header.hpp"
#include "raster_normalize.hpp"

namespace navasync::detail {

namespace {

class ImageSource final : public DocumentSource {
 public:
  explicit ImageSource(std::vector<Page> pages) : pages_(std::move(pages)) {}

  std::size_t pageCount() const override { return pages_.size(); }

  Result<PageMetadata> pageMetadata(std::size_t index) const override { return pages_[index].metadata; }

  Result<Page> loadPage(std::size_t index) const override {
    // Deep copy: callers may modify their page without touching the source.
    return Page{pages_[index].metadata, pages_[index].image.clone()};
  }

 private:
  std::vector<Page> pages_;
};

int depthBits(int depth) {
  switch (depth) {
    case CV_8U: case CV_8S: return 8;
    case CV_16U: case CV_16S: case CV_16F: return 16;
    case CV_32S: case CV_32F: return 32;
    case CV_64F: return 64;
    default: return 0;
  }
}

}  // namespace

Result<SourcePtr> openImageSource(std::vector<unsigned char> bytes, SourceFormat format,
                                  const ImportOptions& options, DocumentMetadata& metadata) {
  std::vector<cv::Mat> decoded;
  try {
    if (format == SourceFormat::kTiff) {
      if (!cv::imdecodemulti(bytes, cv::IMREAD_UNCHANGED, decoded)) decoded.clear();
    } else {
      cv::Mat m = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
      if (!m.empty()) decoded.push_back(std::move(m));
    }
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kCorruptedData, std::string("image decoder failed: ") + e.what());
  }
  if (decoded.empty() || decoded.front().empty()) {
    return makeError(ErrorCode::kCorruptedData,
                     std::string("cannot decode ") + std::string(toString(format)) + " data");
  }

  const auto headers = parseRasterHeaders(bytes, format);
  std::vector<Page> pages;
  pages.reserve(decoded.size());
  for (std::size_t i = 0; i < decoded.size(); ++i) {
    const cv::Mat& src = decoded[i];
    if (src.empty()) {
      return makeError(ErrorCode::kCorruptedData, "page " + std::to_string(i) + " could not be decoded");
    }
    if (static_cast<std::size_t>(src.total()) > options.max_page_pixels) {
      return makeError(ErrorCode::kResourceExhausted,
                       "page " + std::to_string(i) + " has " + std::to_string(src.total()) +
                           " pixels, limit is " + std::to_string(options.max_page_pixels));
    }
    Page page;
    PageMetadata& pm = page.metadata;
    pm.index = i;
    pm.pixel_width = src.cols;
    pm.pixel_height = src.rows;
    pm.source_channels = src.channels();
    pm.source_bit_depth = depthBits(src.depth());
    const RasterHeaderInfo* hdr = i < headers.size() ? &headers[i] : nullptr;
    if (hdr != nullptr) {
      if (hdr->channels > 0) pm.source_channels = hdr->channels;
      if (hdr->bits_per_sample > 0) pm.source_bit_depth = hdr->bits_per_sample;
    }
    if (hdr != nullptr && hdr->dpi_known) {
      pm.dpi_x = hdr->dpi_x;
      pm.dpi_y = hdr->dpi_y;
      pm.dpi_known = true;
    } else {
      pm.dpi_x = pm.dpi_y = options.fallback_image_dpi;
      pm.dpi_known = false;
    }
    pm.width_pt = pm.pixel_width * 72.0 / pm.dpi_x;
    pm.height_pt = pm.pixel_height * 72.0 / pm.dpi_y;

    auto normalized = normalizeRaster(src);
    if (!normalized) return normalized.error();
    page.image = std::move(normalized).value();
    pages.push_back(std::move(page));
  }
  metadata.page_count = pages.size();
  NAVASYNC_LOG(kDebug, "import", "decoded " << pages.size() << " " << toString(format) << " page(s)");
  return SourcePtr(std::make_unique<ImageSource>(std::move(pages)));
}

}  // namespace navasync::detail
