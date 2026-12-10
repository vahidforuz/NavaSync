#include "fixtures.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace navasync::test {

// ---------------------------------------------------------------- files

TempDir::TempDir() {
  static std::atomic<unsigned> counter{0};
  std::random_device rd;
  const auto base = std::filesystem::temp_directory_path();
  for (int attempt = 0; attempt < 100; ++attempt) {
    auto candidate = base / ("navasync-test-" + std::to_string(rd()) + "-" + std::to_string(counter++));
    if (std::filesystem::create_directory(candidate)) {
      path_ = candidate;
      return;
    }
  }
  throw std::runtime_error("cannot create temporary directory");
}

TempDir::~TempDir() {
  std::error_code ec;
  std::filesystem::remove_all(path_, ec);
}

void writeBytes(const std::filesystem::path& path, const std::vector<unsigned char>& bytes) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!out) throw std::runtime_error("cannot write " + path.string());
}

std::vector<unsigned char> readBytes(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// ---------------------------------------------------------------- PDF

PdfBuilder& PdfBuilder::setInfo(std::string title, std::string author) {
  title_ = std::move(title);
  author_ = std::move(author);
  return *this;
}

PdfBuilder& PdfBuilder::addPage(PageSpec page) {
  pages_.push_back(std::move(page));
  return *this;
}

std::string PdfBuilder::barsContent(int count, double width_pt, double height_pt) {
  std::ostringstream s;
  s << "0 g\n";
  for (int i = 0; i < count; ++i) {
    const double top = height_pt - 50.0 - i * 20.0;
    s << 36 << ' ' << (top - 10.0) << ' ' << (width_pt - 72.0) << " 10 re f\n";
  }
  return s.str();
}

std::vector<unsigned char> PdfBuilder::build() const {
  std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
  std::vector<std::size_t> offsets;  // offsets[i] = offset of object i+1

  // Object numbering: 1 catalog, 2 pages, then per page: page, contents,
  // [image]; finally the info dictionary.
  std::vector<int> page_obj, content_obj, image_obj;
  int next = 3;
  for (const auto& p : pages_) {
    page_obj.push_back(next++);
    content_obj.push_back(next++);
    image_obj.push_back(p.gray_image.empty() ? 0 : next++);
  }
  const int info_obj = next++;
  offsets.resize(static_cast<std::size_t>(next - 1));

  auto begin = [&](int num) {
    offsets[static_cast<std::size_t>(num - 1)] = out.size();
    out += std::to_string(num) + " 0 obj\n";
  };
  auto end = [&] { out += "endobj\n"; };

  begin(1);
  out += "<< /Type /Catalog /Pages 2 0 R >>\n";
  end();
  begin(2);
  out += "<< /Type /Pages /Count " + std::to_string(pages_.size()) + " /Kids [";
  for (int n : page_obj) out += std::to_string(n) + " 0 R ";
  out += "] >>\n";
  end();

  for (std::size_t i = 0; i < pages_.size(); ++i) {
    const auto& p = pages_[i];
    std::ostringstream page;
    page << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << p.width_pt << ' ' << p.height_pt << "] /Rotate "
         << p.rotate << " /Contents " << content_obj[i] << " 0 R /Resources << ";
    if (image_obj[i] != 0) page << "/XObject << /Im0 " << image_obj[i] << " 0 R >> ";
    page << ">> >>\n";
    begin(page_obj[i]);
    out += page.str();
    end();

    std::string content = p.content;
    if (image_obj[i] != 0) {
      std::ostringstream c;
      c << "q " << p.width_pt << " 0 0 " << p.height_pt << " 0 0 cm /Im0 Do Q\n";
      content = c.str() + content;
    }
    begin(content_obj[i]);
    out += "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream\n";
    end();

    if (image_obj[i] != 0) {
      cv::Mat img = p.gray_image.isContinuous() ? p.gray_image : p.gray_image.clone();
      const std::size_t len = img.total();
      begin(image_obj[i]);
      out += "<< /Type /XObject /Subtype /Image /Width " + std::to_string(img.cols) + " /Height " +
             std::to_string(img.rows) + " /ColorSpace /DeviceGray /BitsPerComponent 8 /Length " +
             std::to_string(len) + " >>\nstream\n";
      out.append(reinterpret_cast<const char*>(img.data), len);
      out += "\nendstream\n";
      end();
    }
  }

  begin(info_obj);
  out += "<< /Title (" + title_ + ") /Author (" + author_ + ") /Producer (NavaSync test PdfBuilder) >>\n";
  end();

  const std::size_t xref = out.size();
  out += "xref\n0 " + std::to_string(next) + "\n0000000000 65535 f \n";
  char entry[32];
  for (std::size_t off : offsets) {
    std::snprintf(entry, sizeof entry, "%010zu 00000 n \n", off);
    out += entry;
  }
  out += "trailer\n<< /Size " + std::to_string(next) + " /Root 1 0 R /Info " + std::to_string(info_obj) +
         " 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
  return {out.begin(), out.end()};
}

// ---------------------------------------------------------------- TIFF

std::vector<unsigned char> encodeBilevelTiff(const cv::Mat& image, double dpi) {
  CV_Assert(image.type() == CV_8UC1);
  const int w = image.cols, h = image.rows;
  const int row_bytes = (w + 7) / 8;
  std::vector<unsigned char> pixels(static_cast<std::size_t>(row_bytes * h), 0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      // PhotometricInterpretation = 1 (BlackIsZero): bit 1 = white.
      if (image.at<unsigned char>(y, x) >= 128) pixels[static_cast<std::size_t>(y * row_bytes + x / 8)] |= 0x80 >> (x % 8);
    }
  }
  std::vector<unsigned char> out;
  auto u16 = [&](unsigned v) { out.push_back(v & 0xFF); out.push_back((v >> 8) & 0xFF); };
  auto u32 = [&](unsigned v) { for (int i = 0; i < 4; ++i) out.push_back((v >> (8 * i)) & 0xFF); };

  constexpr int kEntries = 11;
  const unsigned ifd_offset = 8;
  const unsigned ifd_size = 2 + kEntries * 12 + 4;
  const unsigned xres_offset = ifd_offset + ifd_size;
  const unsigned yres_offset = xres_offset + 8;
  const unsigned data_offset = yres_offset + 8;
  const unsigned res = static_cast<unsigned>(std::lround(dpi));

  out.insert(out.end(), {'I', 'I', 42, 0});
  u32(ifd_offset);
  u16(kEntries);
  auto entry = [&](unsigned tag, unsigned type, unsigned count, unsigned value) {
    u16(tag); u16(type); u32(count); u32(value);
  };
  entry(256, 4, 1, static_cast<unsigned>(w));                 // ImageWidth
  entry(257, 4, 1, static_cast<unsigned>(h));                 // ImageLength
  entry(258, 3, 1, 1);                                        // BitsPerSample
  entry(259, 3, 1, 1);                                        // Compression: none
  entry(262, 3, 1, 1);                                        // Photometric: BlackIsZero
  entry(273, 4, 1, data_offset);                              // StripOffsets
  entry(277, 3, 1, 1);                                        // SamplesPerPixel
  entry(278, 4, 1, static_cast<unsigned>(h));                 // RowsPerStrip
  entry(279, 4, 1, static_cast<unsigned>(pixels.size()));     // StripByteCounts
  entry(282, 5, 1, xres_offset);                              // XResolution
  entry(283, 5, 1, yres_offset);                              // YResolution
  u32(0);  // next IFD
  u32(res); u32(1);
  u32(res); u32(1);
  out.insert(out.end(), pixels.begin(), pixels.end());
  return out;
}

// ---------------------------------------------------------------- PNG / JPEG

namespace {
std::uint32_t crc32(const unsigned char* data, std::size_t len) {
  static const auto table = [] {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t n = 0; n < 256; ++n) {
      std::uint32_t c = n;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[n] = c;
    }
    return t;
  }();
  std::uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < len; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
void putU32be(std::vector<unsigned char>& v, std::uint32_t x) {
  for (int i = 3; i >= 0; --i) v.push_back(static_cast<unsigned char>((x >> (8 * i)) & 0xFF));
}
}  // namespace

std::vector<unsigned char> encodePngWithDpi(const cv::Mat& image, double dpi) {
  std::vector<unsigned char> png;
  cv::imencode(".png", image, png);
  const auto ppm = static_cast<std::uint32_t>(std::lround(dpi / 0.0254));
  std::vector<unsigned char> chunk;
  putU32be(chunk, 9);
  const std::size_t type_pos = chunk.size();
  chunk.insert(chunk.end(), {'p', 'H', 'Y', 's'});
  putU32be(chunk, ppm);
  putU32be(chunk, ppm);
  chunk.push_back(1);
  putU32be(chunk, crc32(&chunk[type_pos], 4 + 9));
  // Insert right after IHDR (8-byte signature + 25-byte IHDR chunk).
  png.insert(png.begin() + 33, chunk.begin(), chunk.end());
  return png;
}

std::vector<unsigned char> encodeJpegWithDpi(const cv::Mat& image, double dpi, int quality) {
  std::vector<unsigned char> jpg;
  cv::imencode(".jpg", image, jpg, {cv::IMWRITE_JPEG_QUALITY, quality});
  if (jpg.size() > 18 && jpg[2] == 0xFF && jpg[3] == 0xE0 && std::equal(jpg.begin() + 6, jpg.begin() + 11, "JFIF")) {
    const auto d = static_cast<unsigned>(std::lround(dpi));
    jpg[13] = 1;
    jpg[14] = static_cast<unsigned char>(d >> 8); jpg[15] = static_cast<unsigned char>(d & 0xFF);
    jpg[16] = static_cast<unsigned char>(d >> 8); jpg[17] = static_cast<unsigned char>(d & 0xFF);
  }
  return jpg;
}

int countHorizontalBars(const cv::Mat& image) {
  cv::Mat gray;
  if (image.channels() == 3) cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY); else gray = image;
  const int x = gray.cols / 2;
  int bars = 0;
  bool inBar = false;
  for (int y = 0; y < gray.rows; ++y) {
    const bool dark = gray.at<unsigned char>(y, x) < 128;
    if (dark && !inBar) ++bars;
    inBar = dark;
  }
  return bars;
}

}  // namespace navasync::test
