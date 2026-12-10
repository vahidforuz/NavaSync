#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

#include "navasync/models/document.hpp"

namespace navasync {

/// Identify the container format from leading magic bytes.
[[nodiscard]] SourceFormat detectFormat(std::span<const unsigned char> bytes) noexcept;

/// Format suggested by the file extension (case-insensitive); kUnknown if
/// the extension is not one of .pdf/.png/.jpg/.jpeg/.tif/.tiff.
[[nodiscard]] SourceFormat formatFromExtension(const std::filesystem::path& path);

}  // namespace navasync
