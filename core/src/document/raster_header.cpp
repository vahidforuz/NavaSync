#include "raster_header.hpp"

#include <cstdint>
#include <cstring>
#include <optional>
#include <set>

namespace navasync::detail {
namespace {

constexpr double kInchPerMeter = 0.0254;
constexpr double kCmPerInch = 2.54;

class Reader {
 public:
  Reader(std::span<const unsigned char> bytes, bool big_endian) : b_(bytes), be_(big_endian) {}
  [[nodiscard]] bool has(std::size_t off, std::size_t n) const { return off <= b_.size() && n <= b_.size() - off; }
  [[nodiscard]] std::optional<std::uint16_t> u16(std::size_t off) const {
    if (!has(off, 2)) return std::nullopt;
    return be_ ? static_cast<std::uint16_t>(b_[off] << 8 | b_[off + 1])
               : static_cast<std::uint16_t>(b_[off + 1] << 8 | b_[off]);
  }
  [[nodiscard]] std::optional<std::uint32_t> u32(std::size_t off) const {
    if (!has(off, 4)) return std::nullopt;
    const auto* p = &b_[off];
    return be_ ? (std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3])
               : (std::uint32_t{p[3]} << 24 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[1]} << 8 | p[0]);
  }
  [[nodiscard]] std::span<const unsigned char> bytes() const { return b_; }

 private:
  std::span<const unsigned char> b_;
  bool be_;
};

// ---------------------------------------------------------------- PNG
RasterHeaderInfo parsePng(std::span<const unsigned char> bytes) {
  RasterHeaderInfo info;
  Reader r(bytes, true);
  std::size_t off = 8;
  for (int guard = 0; guard < 10000 && r.has(off, 8); ++guard) {
    const auto len = *r.u32(off);
    const char* type = reinterpret_cast<const char*>(&bytes[off + 4]);
    const std::size_t data = off + 8;
    if (!r.has(data, len)) break;
    if (std::memcmp(type, "IHDR", 4) == 0 && len >= 13) {
      info.width = static_cast<int>(*r.u32(data));
      info.height = static_cast<int>(*r.u32(data + 4));
      info.bits_per_sample = bytes[data + 8];
      switch (bytes[data + 9]) {
        case 0: info.channels = 1; break;
        case 2: info.channels = 3; break;
        case 3: info.channels = 3; break;  // palette expands to RGB
        case 4: info.channels = 2; break;
        case 6: info.channels = 4; break;
        default: break;
      }
    } else if (std::memcmp(type, "pHYs", 4) == 0 && len >= 9) {
      const auto ppu_x = *r.u32(data);
      const auto ppu_y = *r.u32(data + 4);
      if (bytes[data + 8] == 1 && ppu_x > 0 && ppu_y > 0) {  // unit: metre
        info.dpi_x = ppu_x * kInchPerMeter;
        info.dpi_y = ppu_y * kInchPerMeter;
        info.dpi_known = true;
      }
    } else if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0) {
      break;  // pHYs must precede IDAT
    }
    off = data + len + 4;  // + CRC
  }
  return info;
}

// ---------------------------------------------------------------- JPEG
RasterHeaderInfo parseJpeg(std::span<const unsigned char> bytes) {
  RasterHeaderInfo info;
  Reader r(bytes, true);
  std::size_t off = 2;  // after SOI
  for (int guard = 0; guard < 10000 && r.has(off, 4); ++guard) {
    if (bytes[off] != 0xFF) break;
    const unsigned char marker = bytes[off + 1];
    if (marker == 0xFF) { ++off; continue; }  // fill byte
    if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) { off += 2; continue; }
    if (marker == 0xD9 || marker == 0xDA) break;  // EOI / start of scan
    const auto len = *r.u16(off + 2);
    const std::size_t data = off + 4;
    if (len < 2 || !r.has(off + 2, len)) break;
    if (marker == 0xE0 && len >= 16 && std::memcmp(&bytes[data], "JFIF\0", 5) == 0) {
      const unsigned char units = bytes[data + 7];
      const double dx = *r.u16(data + 8);
      const double dy = *r.u16(data + 10);
      if (dx > 0 && dy > 0 && (units == 1 || units == 2)) {
        info.dpi_x = units == 1 ? dx : dx * kCmPerInch;
        info.dpi_y = units == 1 ? dy : dy * kCmPerInch;
        info.dpi_known = true;
      }
    } else if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC &&
               len >= 8) {
      info.bits_per_sample = bytes[data];
      info.height = *r.u16(data + 1);
      info.width = *r.u16(data + 3);
      info.channels = bytes[data + 5];
    }
    off += 2 + len;
  }
  return info;
}

// ---------------------------------------------------------------- TIFF
std::optional<double> tiffRational(const Reader& r, std::uint32_t value_offset) {
  const auto num = r.u32(value_offset);
  const auto den = r.u32(value_offset + 4);
  if (!num || !den || *den == 0) return std::nullopt;
  return static_cast<double>(*num) / static_cast<double>(*den);
}

std::vector<RasterHeaderInfo> parseTiff(std::span<const unsigned char> bytes) {
  std::vector<RasterHeaderInfo> pages;
  if (bytes.size() < 8) return pages;
  const Reader r(bytes, bytes[0] == 'M');
  std::uint32_t ifd = *r.u32(4);
  std::set<std::uint32_t> visited;  // protects against IFD loops
  while (ifd != 0 && visited.insert(ifd).second && pages.size() < 100000) {
    const auto count = r.u16(ifd);
    if (!count) break;
    RasterHeaderInfo info;
    std::optional<double> xres, yres;
    int unit = 2;  // default: inch
    for (std::uint16_t i = 0; i < *count; ++i) {
      const std::size_t e = ifd + 2 + std::size_t{i} * 12;
      if (!r.has(e, 12)) break;
      const auto tag = *r.u16(e);
      const auto type = *r.u16(e + 2);
      const auto value_off = static_cast<std::uint32_t>(e + 8);
      auto scalar = [&]() -> std::uint32_t {
        return type == 3 ? *r.u16(value_off) : *r.u32(value_off);  // SHORT or LONG
      };
      switch (tag) {
        case 256: info.width = static_cast<int>(scalar()); break;
        case 257: info.height = static_cast<int>(scalar()); break;
        case 258: info.bits_per_sample = static_cast<int>(*r.u16(value_off)); break;  // first sample
        case 277: info.channels = static_cast<int>(scalar()); break;
        case 282: if (type == 5) xres = tiffRational(r, *r.u32(value_off)); break;
        case 283: if (type == 5) yres = tiffRational(r, *r.u32(value_off)); break;
        case 296: unit = static_cast<int>(scalar()); break;
        default: break;
      }
    }
    if (info.channels == 0) info.channels = 1;  // TIFF default SamplesPerPixel
    if (info.bits_per_sample == 0) info.bits_per_sample = 1;  // TIFF default BitsPerSample
    if (xres && yres && *xres > 0 && *yres > 0 && (unit == 2 || unit == 3)) {
      info.dpi_x = unit == 2 ? *xres : *xres * kCmPerInch;
      info.dpi_y = unit == 2 ? *yres : *yres * kCmPerInch;
      info.dpi_known = true;
    }
    pages.push_back(info);
    const auto next = r.u32(ifd + 2 + std::size_t{*count} * 12);
    ifd = next ? *next : 0;
  }
  return pages;
}

}  // namespace

std::vector<RasterHeaderInfo> parseRasterHeaders(std::span<const unsigned char> bytes, SourceFormat format) {
  switch (format) {
    case SourceFormat::kPng: return {parsePng(bytes)};
    case SourceFormat::kJpeg: return {parseJpeg(bytes)};
    case SourceFormat::kTiff: return parseTiff(bytes);
    default: return {};
  }
}

}  // namespace navasync::detail
